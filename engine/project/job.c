#include "job.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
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
           !(s->st_mode & 0077);
}

static enum cc_record_state row_state(const uint8_t *map, size_t i)
{
    return (enum cc_record_state)((map[i / 4] >> (2 * (i % 4))) & 3);
}

static void encode(uint8_t dst[8], uint64_t value)
{
    for (size_t j = 0; j < 8; j++)
        dst[j] = (uint8_t)(value >> (8 * j));
}

static uint64_t decode(const uint8_t src[8])
{
    uint64_t value = 0;
    for (size_t j = 0; j < 8; j++)
        value |= (uint64_t)src[j] << (8 * j);
    return value;
}

/* A callback advances one outstanding placement. Chain the small append to
 * its predecessor (initially the snapshot checksum) to detect lost, reordered
 * or foreign updates. Never rewrite a multi-megabyte map for a single row. */
enum change { new_copy, new_reuse, new_folder, deferred };
struct delta {
    uint8_t row[8], change[8], bytes[8], stamp[8], check[32];
};

static int checksum(const uint8_t previous[32], const struct delta *d, uint8_t out[32])
{
    uint8_t input[32 + offsetof(struct delta, check)];
    memcpy(input, previous, 32);
    memcpy(input + 32, d, offsetof(struct delta, check));
    return cc_sha256(input, sizeof(input), out);
}

static uint64_t tail_limit(uint64_t bytes)
{
    return bytes > 65536 ? bytes : 65536;
}

static int write_record(struct cc_local_job *cache, const struct cc_checkpoint *counts)
{
    const struct cc_project *p = cache->project;
    struct record r = {.magic = "CCJOB004"};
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
    for (size_t i = 0; i < field_count; i++)
        encode(r.values[i], values[i]);
    char temporary[37];
    struct cc_error problem = {0};
    int dir = cache->directory;
    struct stat old;
    if (cc_sha256(&r, offsetof(struct record, check), r.check) || cc_uuid(temporary, &problem) ||
        (fstatat(dir, cache->name, &old, AT_SYMLINK_NOFOLLOW) ? errno != ENOENT
                                                              : !local_file(&old))) {
        return -1;
    }
    bool live = counts->phase == CC_COPYING;
    int flags = O_CREAT | O_EXCL | O_WRONLY | O_APPEND | O_CLOEXEC | O_NOFOLLOW;
    int fd = openat(dir, temporary, flags, 0600);
    if (fd < 0)
        return -1;
    bool ok = (!live || !flock(fd, LOCK_EX | LOCK_NB)) && write(fd, &r, sizeof(r)) == sizeof(r) &&
              write(fd, counts->map, bytes) == (ssize_t)bytes && !fsync(fd);
    if (!live && close(fd))
        ok = false;
    bool published = ok && !renameat(dir, temporary, dir, cache->name);
    if (!published || fsync(dir)) {
        if (live)
            close(fd);
        if (!published)
            unlinkat(dir, temporary, 0);
        return -1;
    }
    if (live) {
        cache->journal = fd;
        cache->tail = 0;
        memcpy(cache->previous, r.check, 32);
    }
    return 0;
}

static int append_row(struct cc_local_job *cache, const struct cc_checkpoint *counts, size_t bytes,
                      bool flush)
{
    int fd = cache->journal;
    struct stat opened, named;
    if (cache->tail + sizeof(struct delta) > tail_limit(bytes) || fstat(fd, &opened) ||
        !local_file(&opened) ||
        (uint64_t)opened.st_size != sizeof(struct record) + bytes + cache->tail ||
        fstatat(cache->directory, cache->name, &named, AT_SYMLINK_NOFOLLOW) ||
        opened.st_dev != named.st_dev || opened.st_ino != named.st_ino)
        return -1;

    size_t row = counts->row;
    const struct cc_selection *item = cache->project->items + row;
    enum cc_record_state state = row_state(counts->map, row);
    if (state != CC_NEED_SOURCE && state != CC_FINISHED)
        return -1;
    bool folder = item->kind == CC_DIR;
    struct delta d;
    encode(d.row, row);
    encode(d.change, state == CC_NEED_SOURCE ? deferred
                     : folder                ? new_folder
                     : counts->supplied      ? new_copy
                                             : new_reuse);
    encode(d.bytes, folder ? 0 : item->key.size);
    encode(d.stamp, time(NULL));
    if (checksum(cache->previous, &d, d.check) || write(fd, &d, sizeof(d)) != sizeof(d) ||
        (flush && fsync(fd)))
        return -1;
    memcpy(cache->previous, d.check, 32);
    cache->tail += sizeof(d);
    return 0;
}

void cc_save_checkpoint(struct cc_local_job *cache, const struct cc_checkpoint *counts)
{
    bool live = counts->phase == CC_COPYING;
    struct timespec now = {0};
    bool flush = clock_gettime(CLOCK_MONOTONIC, &now) || cache->last_flush != now.tv_sec;
    if (cache->failed && live && !flush)
        return;
    cache->last_flush = now.tv_sec;
    if (cache->directory >= 0) {
        size_t n = cache->project->n;
        if (live && counts->map && counts->row < n &&
            !append_row(cache, counts, n / 4 + !!(n % 4), flush))
            return;
        /* A short write, failed flush or compaction boundary requires a new
         * complete image. Never append beyond an unconfirmed record. */
        close(cache->journal);
        cache->journal = -1;
    } else {
        cache->directory = open_directory(cache->target->file, cache->name, cache);
    }
    bool failed = cache->directory < 0 || write_record(cache, counts);
    if ((failed || !live) && cache->directory >= 0) {
        close(cache->directory);
        cache->directory = -1;
    }
    if (failed && !cache->failed)
        cc_progress("Local job history unavailable. Recheck the archive ledger.\n");
    if (cc_active_job)
        cc_active_job->history_unavailable = failed;
    cache->failed = failed;
}

/* Only complete, validated appends advance the count. A process killed during
 * the final append may leave a short suffix. Finished snapshots have no tail. */
static bool replay(int fd, uint64_t tail, uint64_t v[field_count], uint8_t *map,
                   uint8_t previous[32], const struct cc_project *same)
{
    if (!tail)
        return true;
    if (v[phase] != CC_COPYING || (tail - 1) / sizeof(struct delta) >= v[planned])
        return false;
    uint64_t left = tail / sizeof(struct delta);
    while (left) {
        struct delta batch[64];
        size_t count = left > 64 ? 64 : (size_t)left;
        size_t bytes = count * sizeof(*batch);
        if (cc_cancelled || read(fd, batch, bytes) != (ssize_t)bytes)
            return false;
        left -= count;
        for (size_t i = 0; i < count; ++i) {
            struct delta *d = batch + i;
            uint8_t digest[32];
            uint64_t row = decode(d->row), kind = decode(d->change), size = decode(d->bytes);
            if (checksum(previous, d, digest) || memcmp(digest, d->check, 32) ||
                row >= v[planned] || kind > deferred || row_state(map, row) != CC_OUTSTANDING ||
                (kind == new_folder && size))
                return false;
            if (same) {
                const struct cc_selection *item = same->items + row;
                bool folder = item->kind == CC_DIR;
                if ((kind != deferred && (kind == new_folder) != folder) ||
                    size != (folder ? 0 : item->key.size))
                    return false;
            }
            memcpy(previous, digest, 32);
            v[checked_at] = decode(d->stamp);
            unsigned state = kind == deferred ? CC_NEED_SOURCE : CC_FINISHED;
            map[row / 4] |= (uint8_t)(state << (2 * (row % 4)));
            if (kind == new_copy || kind == new_reuse) {
                enum field files = kind == new_copy ? copied : reused;
                enum field amount = kind == new_copy ? copied_bytes : reused_bytes;
                if (v[files] >= v[planned] || size > UINT64_MAX - v[amount])
                    return false;
                ++v[files];
                v[amount] += size;
            } else if (kind == new_folder) {
                if (v[folders] >= v[planned])
                    return false;
                ++v[folders];
            }
        }
    }
    return true;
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
            if (seen[source] == i + 1 || cc_rejected(p, source, j ? fact->alias : item->path)) {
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
              !memcmp(r.magic, "CCJOB004", 8) &&
              !cc_sha256(&r, offsetof(struct record, check), digest) &&
              !memcmp(digest, r.check, 32) && *p->archive && !memcmp(r.archive, p->archive, 36);
    uint64_t v[field_count] = {0};
    for (size_t i = 0; i < field_count; i++)
        v[i] = decode(r.values[i]);
    bool same = p->approved && !memcmp(r.revision, p->revision, 36);
    uint64_t bytes = v[planned] / 4 + !!(v[planned] % 4);
    ok = ok && bytes && v[planned] <= SIZE_MAX && (uint64_t)s.st_size >= sizeof(r) + bytes &&
         (uint64_t)s.st_size - sizeof(r) - bytes <= tail_limit(bytes) &&
         (!same || (v[planned] == p->n && v[planned_bytes] == p->planned_bytes));
    uint8_t *map = ok ? malloc((size_t)bytes) : NULL;
    ok = map && read(fd, map, (size_t)bytes) == (ssize_t)bytes &&
         !cc_sha256(map, (size_t)bytes, digest) && !memcmp(digest, r.map_check, 32) &&
         replay(fd, (uint64_t)s.st_size - sizeof(r) - bytes, v, map, r.check, same ? p : NULL);
    bool running =
        ok && v[phase] == CC_COPYING && flock(fd, LOCK_SH | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    if (!ok) {
        free(map);
        return cc_fail(err, "Invalid local evidence or different archive. Inspect the archive");
    }
    static const char *const states[] = {"incomplete", "waiting",  "paused",
                                         "attention",  "recorded", "cancelled"};
    if (v[phase] > CC_CANCELLED || v[issue] >= CC_COPY_ISSUES || v[copied] > v[planned] ||
        v[reused] > v[planned] - v[copied] || v[folders] > v[planned] - v[copied] - v[reused] ||
        v[copied_bytes] > v[planned_bytes] ||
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
            same ? "same-revision" : "older-revision", running ? "copying" : states[v[phase]]);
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
