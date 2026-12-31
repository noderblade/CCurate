#include "job.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Historical evidence, outside both the sources and destination. The writer
 * never uses this record to decide which paths require work. */
enum field {
    checked_at,
    phase,
    planned,
    planned_bytes,
    copied,
    copied_bytes,
    reused,
    reused_bytes,
    folders,
    field_count
};
struct record {
    char magic[8], archive[36], revision[36];
    uint8_t values[field_count][8], check[32];
};

static bool private_directory(int dir)
{
    struct stat s;
    return !fstat(dir, &s) && s.st_uid == geteuid() && !(s.st_mode & 0022);
}

static bool overlaps(const struct cc_local_job *cache, const char *path)
{
    const struct cc_project *p = cache->project;
    if (cc_under(cache->target->root, path) || cc_under(path, cache->target->root)) {
        return true;
    }
    for (size_t i = 0; i < p->count; i++) {
        const struct cc_source *s = p->sources + i;
        if (cc_under(s->binding, path) || cc_under(path, s->binding) ||
            (s->info && (cc_under(s->info->root, path) || cc_under(path, s->info->root)))) {
            return true;
        }
    }
    return false;
}

static int open_directory(const char *file, char name[65], const struct cc_local_job *writer)
{
    uint8_t digest[32];
    if (cc_sha256(file, strlen(file), digest)) {
        return -1;
    }
    cc_hex(digest, 32, name);
    const char *xdg = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    char *path = NULL;
    if (xdg && *xdg) {
        path = cc_join(xdg, "ccurate/jobs");
    } else if (home && *home) {
        path = cc_join(home, ".local/state/ccurate/jobs");
    }
    if (!path || *path != '/' || !cc_valid_path(path + 1) || (writer && overlaps(writer, path))) {
        free(path);
        return -1;
    }
    int flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
    int directory = open("/", flags);
    char *save = NULL;
    for (char *part = strtok_r(path, "/", &save); directory >= 0 && part;
         part = strtok_r(NULL, "/", &save)) {
        int sub = openat(directory, part, flags);
        if (sub < 0 && errno == ENOENT && writer &&
            (!mkdirat(directory, part, 0700) || errno == EEXIST)) {
            sub = openat(directory, part, flags);
        }
        close(directory);
        directory = sub;
    }
    free(path);
    if (directory >= 0 && !private_directory(directory)) {
        close(directory);
        directory = -1;
    }
    return directory;
}

static bool local_file(const struct stat *s)
{
    return S_ISREG(s->st_mode) && s->st_uid == geteuid() && s->st_nlink == 1 &&
           !(s->st_mode & 0077) && s->st_size == sizeof(struct record);
}

static int write_record(const struct cc_local_job *cache, const struct cc_checkpoint *counts)
{
    const struct cc_project *p = cache->project;
    struct record r = {.magic = "CCJOB001"};
    memcpy(r.archive, p->archive, 36);
    memcpy(r.revision, p->revision, 36);
    uint64_t values[field_count] = {time(NULL),       counts->phase,        p->n,
                                    p->planned_bytes, counts->copied,       counts->copied_bytes,
                                    counts->reused,   counts->reused_bytes, counts->folders};
    for (size_t i = 0; i < field_count; i++) {
        for (size_t j = 0; j < 8; j++) {
            r.values[i][j] = (uint8_t)(values[i] >> (8 * j));
        }
    }
    char temporary[37];
    struct cc_error problem = {0};
    int dir = cache->directory;
    struct stat old;
    if (cc_sha256(&r, offsetof(struct record, check), r.check) || cc_uuid(temporary, &problem) ||
        (fstatat(dir, cache->name, &old, AT_SYMLINK_NOFOLLOW) ? errno != ENOENT
                                                              : !local_file(&old))) {
        return -1;
    }
    int fd = openat(dir, temporary, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        return -1;
    }
    bool ok = write(fd, &r, sizeof(r)) == sizeof(r) && !fsync(fd);
    if (close(fd) || !ok || renameat(dir, temporary, dir, cache->name)) {
        unlinkat(dir, temporary, 0);
        return -1;
    }
    return fsync(dir);
}

void cc_save_checkpoint(struct cc_local_job *cache, const struct cc_checkpoint *counts)
{
    if (cache->disabled) {
        return;
    }
    if (cache->directory < 0) {
        cache->directory = open_directory(cache->target->file, cache->name, cache);
    }
    if (cache->directory < 0 || write_record(cache, counts)) {
        cache->disabled = true;
        cc_progress("Local job history unavailable. Recheck the archive ledger.\n");
    }
}

int cc_job_history(const char *file, const struct cc_project *p, struct cc_error *err)
{
    char name[65];
    int dir = open_directory(file, name, NULL);
    if (dir < 0) {
        return cc_fail(err, "No local job evidence here. Inspect the connected archive");
    }
    int fd = openat(dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    close(dir);
    if (fd < 0) {
        return cc_fail(err, "No local job evidence here. Inspect the connected archive");
    }
    struct stat s;
    struct record r;
    uint8_t digest[32];
    bool ok = !fstat(fd, &s) && local_file(&s) && read(fd, &r, sizeof(r)) == sizeof(r) &&
              !memcmp(r.magic, "CCJOB001", 8) &&
              !cc_sha256(&r, offsetof(struct record, check), digest) &&
              !memcmp(digest, r.check, 32) && *p->archive && !memcmp(r.archive, p->archive, 36);
    close(fd);
    if (!ok) {
        return cc_fail(err, "Invalid local evidence or different archive. Inspect the archive");
    }
    uint64_t v[field_count] = {0};
    for (size_t i = 0; i < field_count; i++) {
        for (size_t j = 0; j < 8; j++) {
            v[i] |= (uint64_t)r.values[i][j] << (8 * j);
        }
    }
    static const char *const states[] = {"copying", "waiting", "paused", "attention", "recorded"};
    if (v[phase] > CC_RECORDED || v[copied] > v[planned] || v[reused] > v[planned] - v[copied] ||
        v[folders] > v[planned] - v[copied] - v[reused] || v[copied_bytes] > v[planned_bytes] ||
        v[reused_bytes] > v[planned_bytes] - v[copied_bytes]) {
        return cc_fail(err, "Inconsistent local counts. Inspect the archive");
    }
    bool same = p->approved && !memcmp(r.revision, p->revision, 36);
    fprintf(cc_output(), "history\t%s\t%" PRIu64 "\t%s\t%s", p->archive, v[checked_at],
            same ? "same-revision" : "older-revision", states[v[phase]]);
    for (size_t i = planned; i < field_count; i++) {
        fprintf(cc_output(), "\t%" PRIu64, v[i]);
    }
    fputc('\n', cc_output());
    return 0;
}
