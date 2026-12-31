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
    issue,
    field_count
};
struct record {
    char magic[8], archive[36], revision[36];
    uint8_t values[field_count][8], map_check[32], check[32];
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
        int reason = errno;
        close(directory);
        directory = sub;
        if (directory < 0)
            errno = reason;
    }
    free(path);
    if (directory >= 0 && !private_directory(directory)) {
        close(directory);
        directory = -1;
        errno = EACCES;
    }
    return directory;
}

static bool local_file(const struct stat *s)
{
    return S_ISREG(s->st_mode) && s->st_uid == geteuid() && s->st_nlink == 1 &&
           !(s->st_mode & 0077) && s->st_size > (off_t)sizeof(struct record);
}

static int write_record(const struct cc_local_job *cache, const struct cc_checkpoint *counts)
{
    const struct cc_project *p = cache->project;
    struct record r = {.magic = "CCJOB003"};
    size_t bytes = p->n / 4 + !!(p->n % 4);
    if (!counts->map || cc_sha256(counts->map, bytes, r.map_check)) {
        return -1;
    }
    memcpy(r.archive, p->archive, 36);
    memcpy(r.revision, p->revision, 36);
    uint64_t values[field_count] = {time(NULL),       counts->phase,        p->n,
                                    p->planned_bytes, counts->copied,       counts->copied_bytes,
                                    counts->reused,   counts->reused_bytes, counts->folders,
                                    counts->issue};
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
    bool ok = write(fd, &r, sizeof(r)) == sizeof(r) &&
              write(fd, counts->map, bytes) == (ssize_t)bytes && !fsync(fd);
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
    /* Coalesce intermediate snapshots for large plans. Waiting, pause,
     * failure and completion always publish the final observed set. */
    if (counts->phase == CC_COPYING && cache->project->n > 4096) {
        struct timespec now;
        if (!clock_gettime(CLOCK_MONOTONIC, &now)) {
            if (cache->directory >= 0 && cache->last_flush == now.tv_sec) {
                return;
            }
            cache->last_flush = now.tv_sec;
        }
    }
    if (cache->directory < 0) {
        cache->directory = open_directory(cache->target->file, cache->name, cache);
    }
    if (cache->directory < 0 || write_record(cache, counts)) {
        cache->disabled = true;
        cc_progress("Local job history unavailable. Recheck the archive ledger.\n");
    }
}

static enum cc_record_state row_state(const uint8_t *map, size_t i)
{
    return (enum cc_record_state)((map[i / 4] >> (2 * (i % 4))) & 3);
}

static const char *reason_for(enum cc_copy_issue cause, bool folder)
{
    switch (cause) {
    case CC_COPY_STAGE:
        return "Staging incomplete. Check free space and destination access";
    case CC_COPY_BYTES:
        return "Payload verification failed. Check source and target";
    case CC_COPY_METADATA:
        return folder ? "Directory metadata incomplete. Check space and permissions"
                      : "Bytes checked. Metadata incomplete. Check permissions and attributes";
    case CC_COPY_PUBLISH:
        return "Publication incomplete. Inspect the archive before retrying";
    default:
        return "Interrupted or failed. Check target";
    }
}

static int unfinished(const struct cc_project *p, const uint8_t *map, uint64_t offset,
                      uint64_t limit, enum cc_copy_issue cause, struct cc_error *err)
{
    size_t *seen = calloc(p->count ? p->count : 1, sizeof(*seen));
    if (!seen) {
        return cc_fail(err, "Cannot list the original sources");
    }
    FILE *out = cc_output();
    for (size_t i = 0; i < p->n && limit && !cc_cancelled; ++i) {
        enum cc_record_state state = row_state(map, i);
        if (state == CC_FINISHED) {
            continue;
        }
        if (offset) {
            --offset;
            continue;
        }
        --limit;
        const struct cc_selection *item = p->items + i;
        bool folder = item->kind == CC_DIR;
        const char *reason = "Awaiting verification";
        if (state == CC_NEED_SOURCE) {
            reason = folder ? "Waiting for child files" : "Waiting for a verified source";
        } else if (state == CC_UNSETTLED) {
            reason = reason_for(cause, folder);
        }
        fputs("unfinished\t", out);
        for (const char *c = item->dest; *c; ++c) {
            unsigned char byte = (unsigned char)*c;
            if (byte < 32 || byte >= 127 || byte == '%') {
                fprintf(out, "%%%02X", byte);
            } else {
                fputc(byte, out);
            }
        }
        fprintf(out, "\t%" PRIu64 "\t%s\t", folder ? UINT64_C(0) : item->key.size, reason);
        bool first = true;
        for (uint32_t j = 0; !folder && j < item->n_facts && !cc_cancelled; ++j) {
            const struct cc_fact *fact = item->facts + j;
            uint32_t source = p->stamps[fact->stamp].source;
            if (seen[source] == i + 1 ||
                cc_rejected(p, source, j ? fact->alias : item->path)) {
                continue;
            }
            seen[source] = i + 1;
            fprintf(out, "%s%s", first ? "" : ",", p->sources[source].uuid);
            first = false;
        }
        fputc('\n', out);
    }
    free(seen);
    return cc_cancelled || ferror(out) ? cc_fail(err, "Unfinished listing interrupted") : 0;
}

int cc_job_details(const char *file, const struct cc_project *p, uint64_t offset, uint64_t limit,
                   unsigned options, struct cc_error *err)
{
    bool optional = options & CC_JOB_IF_PRESENT;
    if (optional && !*p->archive)
        return 0;
    char name[65];
    errno = 0;
    int dir = open_directory(file, name, NULL);
    int fd = dir < 0 ? -1 : openat(dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    int reason = errno;
    if (dir >= 0)
        close(dir);
    if (fd < 0) {
        if (optional && reason == ENOENT)
            return 0;
        return cc_fail(err, "No local job evidence here. Inspect the connected archive");
    }
    struct stat s;
    struct record r = {0};
    uint8_t digest[32];
    bool ok = !fstat(fd, &s) && local_file(&s) && read(fd, &r, sizeof(r)) == sizeof(r) &&
              !memcmp(r.magic, "CCJOB003", 8) &&
              !cc_sha256(&r, offsetof(struct record, check), digest) &&
              !memcmp(digest, r.check, 32) && *p->archive && !memcmp(r.archive, p->archive, 36);
    uint64_t v[field_count] = {0};
    for (size_t i = 0; i < field_count; i++) {
        for (size_t j = 0; j < 8; j++) {
            v[i] |= (uint64_t)r.values[i][j] << (8 * j);
        }
    }
    bool same = p->approved && !memcmp(r.revision, p->revision, 36);
    uint64_t bytes = v[planned] / 4 + !!(v[planned] % 4);
    ok = ok && bytes && bytes <= SIZE_MAX && (uint64_t)s.st_size == sizeof(r) + bytes &&
         (!same || (v[planned] == p->n && v[planned_bytes] == p->planned_bytes));
    uint8_t *map = ok ? malloc((size_t)bytes) : NULL;
    ok = map && read(fd, map, (size_t)bytes) == (ssize_t)bytes &&
         !cc_sha256(map, (size_t)bytes, digest) && !memcmp(digest, r.map_check, 32);
    close(fd);
    if (!ok) {
        free(map);
        return cc_fail(err, "Invalid local evidence or different archive. Inspect the archive");
    }
    static const char *const states[] = {"copying", "waiting", "paused", "attention", "recorded"};
    if (v[phase] > CC_RECORDED || v[issue] >= CC_COPY_ISSUES ||
        v[copied] > v[planned] || v[reused] > v[planned] - v[copied] ||
        v[folders] > v[planned] - v[copied] - v[reused] || v[copied_bytes] > v[planned_bytes] ||
        v[reused_bytes] > v[planned_bytes] - v[copied_bytes]) {
        free(map);
        return cc_fail(err, "Inconsistent local counts. Inspect the archive");
    }
    uint64_t entries[CC_UNSETTLED + 1] = {0}, sizes[CC_UNSETTLED + 1] = {0};
    if (same) {
        for (size_t i = 0; i < p->n && !cc_cancelled; ++i) {
            enum cc_record_state state = row_state(map, i);
            ++entries[state];
            sizes[state] += p->items[i].kind == CC_FILE ? p->items[i].key.size : 0;
        }
        if (cc_cancelled || entries[CC_FINISHED] != v[copied] + v[reused] + v[folders] ||
            sizes[CC_FINISHED] != v[copied_bytes] + v[reused_bytes]) {
            free(map);
            return cc_fail(err, "Interrupted or inconsistent local evidence");
        }
    }
    fprintf(cc_output(), "history\t%s\t%" PRIu64 "\t%s\t%s", p->archive, v[checked_at],
            same ? "same-revision" : "older-revision", states[v[phase]]);
    for (size_t i = planned; i <= folders; i++) {
        fprintf(cc_output(), "\t%" PRIu64, v[i]);
    }
    fputc('\n', cc_output());
    if (same && (options & CC_JOB_TOTALS)) {
        const enum cc_record_state order[] = {CC_FINISHED, CC_NEED_SOURCE, CC_OUTSTANDING,
                                              CC_UNSETTLED};
        fputs("states", cc_output());
        for (size_t i = 0; i < sizeof(order) / sizeof(*order); ++i) {
            fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64, entries[order[i]], sizes[order[i]]);
        }
        fputc('\n', cc_output());
    }
    int rc = same && limit ? unfinished(p, map, offset, limit, v[issue], err) : 0;
    free(map);
    return rc;
}

int cc_job_history(const char *file, const struct cc_project *p, uint64_t offset, uint64_t limit,
                   struct cc_error *err)
{
    return cc_job_details(file, p, offset, limit, 0, err);
}
