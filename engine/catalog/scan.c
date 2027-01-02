#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ccurate/root.h"
#include "ccurate/scratch.h"
#include "ccurate/report_text.h"
#include "private.h"
#include "checkpoint.h"
#include "fields.h"
#include "discovery.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__) || defined(__APPLE__)
#include <sys/xattr.h>
#endif

#ifdef __APPLE__
#define CC_MTIME(s) (s)->st_mtimespec
#define CC_CTIME(s) (s)->st_ctimespec
#define CC_ATIME(s) (s)->st_atimespec
#else
#define CC_MTIME(s) (s)->st_mtim
#define CC_CTIME(s) (s)->st_ctim
#define CC_ATIME(s) (s)->st_atim
#endif

struct directory {
    struct directory *next;
    char *rel;
    uint32_t row;
    struct stat expected;
};

struct scan {
    int root;
    struct directory *head, *tail;
    struct cc_builder *builder;
    struct cc_catalog *old;
    struct cc_folder_check *check;
    bool force, trusted_root, evidence;
    uint64_t retained, previous, end;
    uint32_t reuse_row;
    uint64_t prior_files, kept_files, kept_bytes, kept_unverified, kept_rows;
    int64_t started, last_progress, last_listing;
    uint64_t hashed, reused, metadata_partial, retries;
    bool unstable;
    struct cc_discovery discovery;
    int64_t last_sample, traversal;
    double read_seconds;
    uint64_t read;
    bool watching, counted, reused_file;
};

static int64_t ns(struct timespec t)
{
    if (t.tv_sec > INT64_MAX / 1000000000 ||
        (t.tv_sec == INT64_MAX / 1000000000 && t.tv_nsec > INT64_MAX % 1000000000)) {
        return INT64_MAX;
    }
    if (t.tv_sec < INT64_MIN / 1000000000) {
        return INT64_MIN;
    }
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

/* Transient file handles and object numbers detect replacement during a
 * single read. None are saved or compared across publications. */
bool cc_stat_unchanged(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_mode == b->st_mode &&
           a->st_size == b->st_size && ns(CC_MTIME(a)) == ns(CC_MTIME(b)) &&
           ns(CC_CTIME(a)) == ns(CC_CTIME(b));
}

bool cc_stat_matches(const struct stat *st, const struct cc_entry *entry)
{
    return st->st_size >= 0 && (uint64_t)st->st_size == entry->key.size &&
           ns(CC_MTIME(st)) == entry->mtime_ns && ns(CC_CTIME(st)) == entry->ctime_ns;
}

static uint8_t attribute_failure(uint8_t cause)
{
    return errno == EACCES || errno == EPERM ? CC_ATTR_DENIED : cause;
}

static uint8_t attributes(int fd, struct cc_entry *e, size_t limit)
{
#if defined(__linux__) || defined(__APPLE__)
#ifdef __APPLE__
#define list_keys(fd, p, n) flistxattr(fd, p, n, 0)
#define read_key(fd, k, p, n) fgetxattr(fd, k, p, n, 0, 0)
#else
#define list_keys(fd, p, n) flistxattr(fd, p, n)
#define read_key(fd, k, p, n) fgetxattr(fd, k, p, n)
#endif
    ssize_t len = list_keys(fd, NULL, 0);
    if (len <= 0) {
        if (len < 0 && (errno == ENOTSUP || errno == ENOSYS)) {
            e->meta_flags |= CC_META_NO_XATTR;
            return CC_ATTR_OK;
        }
        return len == 0 ? CC_ATTR_OK : attribute_failure(CC_ATTR_LIST);
    }
    char *keys = malloc((size_t)len);
    if (!keys) {
        return CC_ATTR_MEMORY;
    }
    ssize_t actual = list_keys(fd, keys, (size_t)len);
    uint8_t rc = CC_ATTR_OK;
    if (actual != len) {
        rc = actual < 0 ? attribute_failure(CC_ATTR_LIST) : CC_ATTR_CHANGED;
        goto done;
    }
    for (char *p = keys; p < keys + len; p += strlen(p) + 1) {
        size_t n = strlen(p);
        if (cc_alternate_stream(p, n)) {
            continue;
        }
        ssize_t size = read_key(fd, p, NULL, 0);
        if (size < 0) {
            if (rc == CC_ATTR_OK) {
                rc = attribute_failure(CC_ATTR_VALUE);
            }
            continue;
        }
        if ((uint64_t)size + 8 + n + e->metadata_size > limit) {
            if (rc == CC_ATTR_OK) {
                rc = CC_ATTR_LIMIT;
            }
            continue;
        }
        size_t next = 8 + n + (size_t)size + e->metadata_size;
        uint8_t *data = realloc(e->metadata, next);
        if (!data) {
            rc = CC_ATTR_MEMORY;
            goto done;
        }
        e->metadata = data;
        data += e->metadata_size;
        cc_put32(data, (uint32_t)n);
        cc_put32(data + 4, (uint32_t)size);
        memcpy(data + 8, p, n);
        actual = read_key(fd, p, data + 8 + n, (size_t)size);
        if (actual != size) {
            if (rc == CC_ATTR_OK) {
                rc = actual < 0 ? attribute_failure(CC_ATTR_VALUE) : CC_ATTR_CHANGED;
            }
            continue;
        }
        e->metadata_size = next;
    }
done:
    free(keys);
    return rc;
#else
    (void)fd;
    (void)limit;
    e->meta_flags |= CC_META_NO_XATTR;
    return CC_ATTR_OK;
#endif
}

/* One transient display path per progress message. The catalog retains
 * every original byte even if the bounded status line needs an ellipsis. */
static const char *progress_path(const char *path)
{
    static _Thread_local char preview[720];
    static const char digits[] = "0123456789ABCDEF";
    bool utf8 = cc_utf8(path);
    const unsigned char *p = (const unsigned char *)path;
    size_t n = 0;
    while (*p && n + 4 < sizeof(preview) - 3) {
        unsigned char c = *p++;
        if (c < 32 || c == 127 || c == '\\' || (c >= 128 && !utf8)) {
            preview[n++] = '\\';
            preview[n++] = 'x';
            preview[n++] = digits[c >> 4];
            preview[n++] = digits[c & 15];
        } else {
            preview[n++] = (char)c;
            while ((*p & 0xc0) == 0x80 && utf8)
                preview[n++] = (char)*p++;
        }
    }
    if (*p) {
        memcpy(preview + n, "...", 3);
        n += 3;
    }
    preview[n] = 0;
    return preview;
}

static void capture_attributes(const struct cc_builder *b, int fd, struct cc_entry *e)
{
    /* Optional fields cannot consume space reserved for the remaining
     * names, stable observations and header trailers in this frame. */
    size_t entries = CC_FRAME - (b ? b->frame_rows : 0);
    size_t reserve = entries * (CC_ENTRY_SIZE + 1024 + CC_TAG_BYTES);
    size_t used = b ? b->length : 4 * CC_FRAME;
    size_t limit = used + reserve < CC_FRAME_MAX ? CC_FRAME_MAX - used - reserve : 0;
    e->attribute_issue = attributes(fd, e, limit);
    if (e->attribute_issue) {
        e->meta_flags |= CC_META_PARTIAL;
        cc_progress("Incomplete extended metadata for %s. File bytes are checked separately.\n",
                    e->path ? progress_path(e->path) : "source entry");
    }
}

static int64_t monotonic(void)
{
    struct timespec now;
    return clock_gettime(CLOCK_MONOTONIC, &now) ? 0 : ns(now);
}

struct file_progress {
    struct scan *scan;
    const struct cc_entry *entry;
    int64_t began;
    struct cc_sample sample;
};

static int64_t progress_interval(void)
{
    unsigned ms = cc_active_job ? cc_active_job->scan_progress_ms : 0;
    return (int64_t)cc_scan_interval(ms) * 1000000;
}

/* Estimate the two costs independently. A large file should advance the
 * estimate while its path count is unchanged. An inventory of only empty
 * files can still use the observed per-file overhead. Reuse and pending
 * files advance logical progress without adding fictitious read time. */
static double traversal_eta(const struct scan *s, const struct cc_scan_progress *p, int64_t now,
                            double current_seconds)
{
    if (!p->bytes_known || p->completed >= p->discovered || !s->traversal ||
        now - s->traversal < 1000000000)
        return -1;
    double elapsed = (now - s->traversal) / 1e9;
    double reading_time = s->read_seconds + current_seconds;
    uint64_t remaining = p->total_bytes - p->processed_bytes;
    if (remaining && !p->processed_bytes)
        return -1;
    double eta = remaining ? reading_time * remaining / p->processed_bytes : 0;
    if (p->completed && elapsed > reading_time)
        eta += (elapsed - reading_time) * (p->discovered - p->completed) / p->completed;
    return eta > 0 ? eta : -1;
}

static void scan_sample(struct scan *s, enum cc_scan_phase phase, const char *path, uint64_t size,
                        int64_t began, bool force)
{
    if (!s->watching)
        return;
    const struct cc_info *info = &s->builder->info;
    uint64_t completed = info->files - s->kept_files;
    bool reading_file = phase == CC_SCAN_READ;
    if (s->counted && completed + reading_file > s->discovery.files)
        s->discovery.failed = true; /* Directory changed after discovery. */
    uint64_t processed = info->logical_bytes - s->kept_bytes;
    if (s->counted && (processed > s->discovery.bytes ||
                       (reading_file && (size > s->discovery.bytes - processed || s->read > size)) ||
                       (completed == s->discovery.files && processed != s->discovery.bytes)))
        s->discovery.size_failed = true;
    uint64_t current = s->read < size ? s->read : size;
    if (reading_file && current <= UINT64_MAX - processed)
        processed += current;
    int64_t now = monotonic();
    if (!force && s->last_sample && now - s->last_sample < progress_interval())
        return;
    s->last_sample = now;
    double elapsed = began && now > began ? (now - began) / 1e9 : 0;
    double rate = elapsed > 0 ? s->read / elapsed : 0;
    bool final = phase == CC_SCAN_VERIFY;
    struct cc_scan_progress sample = {
        .phase = phase,
        .path = path,
        .total_known = final || (s->counted && !s->discovery.failed),
        .discovered = final ? completed : s->discovery.files,
        .completed = completed,
        .bytes_known = final || (s->counted && !s->discovery.failed && !s->discovery.size_failed),
        .processed_bytes = processed,
        .total_bytes = final ? processed : s->discovery.bytes,
        .size = size,
        .bytes_read = phase >= CC_SCAN_READ && phase <= CC_SCAN_PENDING ? s->read : 0,
        .unverified = info->unverified - s->kept_unverified,
        .reused = s->reused,
        .retries = s->retries,
        .metadata_partial = s->metadata_partial,
        .seconds = s->started && now > s->started ? (now - s->started) / 1e9 : 0,
        .bytes_per_second = rate,
        .file_eta = reading_file && elapsed >= 1 && rate > 0 && s->read < size
                        ? (size - s->read) / rate : -1
    };
    sample.scan_eta = traversal_eta(s, &sample, now, elapsed);
    cc_active_job->scan_progress(cc_active_job->context, &sample);
}

static void discovering(void *data, const char *path)
{
    scan_sample(data, CC_SCAN_DISCOVER, path, 0, 0, false);
}

static void observe_header(void *data, const uint8_t *bytes, size_t count)
{
    struct file_progress *progress = data;
    cc_sample_input(&progress->sample, bytes, count);
    struct scan *s = progress->scan;
    if (s->watching) {
        s->read += count;
        scan_sample(s, CC_SCAN_READ, progress->entry->path, progress->entry->key.size,
                    progress->began, false);
    }
}

/* Streaming diagnostics use the current file's measured length. Never
 * extrapolate an ETA for the traversal from a previous catalog. */
static void reading(void *data, uint64_t bytes)
{
    struct file_progress *progress = data;
    struct scan *s = progress->scan;
    int64_t now = monotonic();
    if (!now || now - s->last_progress < progress_interval()) {
        return;
    }
    s->last_progress = now;
    const struct cc_entry *e = progress->entry;
    double seconds = (now - progress->began) / 1e9;
    double rate = seconds > 0 ? bytes / seconds : 0;
    char eta[80] = "";
    if (seconds >= 1.0 && rate > 0 && bytes < e->key.size) {
        snprintf(eta, sizeof(eta), "   file ETA %.0fs", (e->key.size - bytes) / rate);
    }
    cc_progress("Reading %llu / %llu bytes   %.1f MiB/s   %.1fs%s   %s\n",
                (unsigned long long)bytes, (unsigned long long)e->key.size, rate / 1048576, seconds,
                eta, e->path ? progress_path(e->path) : "selected file");
}

/* The live names and the prior direct children have the same byte order.
 * Leave a matching child at the cursor until the stability checks pass.
 * The retained digest runs supply the hash later, in sequential order. */
static int prior_file(struct scan *s, const char *name, struct cc_entry *prior, struct cc_error *err)
{
    while (s->previous < s->end) {
        uint32_t parent;
        if (cc_read_entry(s->old, (uint32_t)s->previous, prior, &parent, err)) {
            return -1;
        }
        int order = strcmp(prior->path, name);
        if (!order && prior->kind == CC_FILE) {
            return 0;
        }
        cc_entry_clear(prior);
        if (order >= 0) {
            break;
        }
        ++s->previous;
    }
    return 1;
}

static int file_read(struct scan *s, int parent, const char *name, const struct stat *st,
                     struct cc_entry *e, struct cc_error *err)
{
    s->unstable = false;
    s->read = 0;
    s->reused_file = false;
    s->reuse_row = CC_ROW_NONE;
    int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
#ifdef O_NOATIME
    int fd = openat(parent, name, flags | O_NOATIME);
    if (fd < 0 && (errno == EPERM || errno == EINVAL || errno == EOPNOTSUPP)) {
        fd = openat(parent, name, flags);
    }
#else
    int fd = openat(parent, name, flags);
#endif
    if (fd < 0) {
        e->read_issue = errno == EACCES || errno == EPERM ? CC_READ_DENIED
                        : errno == ENOENT                 ? CC_READ_MISSING
                                                          : CC_READ_OPEN;
        e->attribute_issue = CC_ATTR_UNOBSERVED;
        e->meta_flags |= CC_META_PARTIAL;
        if (e->path) {
            cc_progress("Unverified file %s. Open failed. %s\n", progress_path(e->path),
                        strerror(errno));
        }
        return 0;
    }
    int rc = 0;
    struct stat snapshot;
    bool failed_stat = fstat(fd, &snapshot) != 0;
    if (failed_stat || !cc_stat_unchanged(st, &snapshot)) {
        e->read_issue = failed_stat ? CC_READ_STAT : CC_READ_CHANGED;
        e->attribute_issue = CC_ATTR_UNOBSERVED;
        s->unstable = true;
        e->meta_flags |= CC_META_PARTIAL;
        goto done;
    }
    if (!cc_read_guard(fd)) {
        e->read_issue = errno == EAGAIN || errno == EWOULDBLOCK ? CC_READ_BUSY : CC_READ_LOCK;
        e->attribute_issue = CC_ATTR_UNOBSERVED;
        if (e->path) {
            cc_progress("Unverified file %s. Shared lock failed. %s\n", progress_path(e->path),
                        strerror(errno));
        }
        e->meta_flags |= CC_META_PARTIAL;
        goto done;
    }
    capture_attributes(s->builder, fd, e);
    bool reuse = false;
    uint32_t retained = CC_ROW_NONE;
    uint8_t hint = 0;
    struct cc_key key = {0};
    if (s->builder && s->builder->checkpoint) {
        struct cc_entry prior = {0};
        int match = cc_checkpoint_match(s->builder->checkpoint, e, &prior, err);
        if (match < 0) {
            rc = -1;
            goto done;
        }
        if (match) {
            key = prior.key;
            hint = prior.format_hint;
            cc_reuse_fields(&prior, e, fd);
            reuse = true;
        }
    } else if (s->old && !s->force) {
        struct cc_entry prior = {0};
        bool mapped = s->trusted_root && !s->builder->confirmed && s->builder->sort.retained;
        int found = mapped ? prior_file(s, name, &prior, err)
                           : cc_lookup(s->old, e->path, &prior, err);
        if (found < 0) {
            rc = -1;
            goto done;
        }
        if (!found && prior.verified && prior.key.size == e->key.size &&
            prior.mtime_ns == e->mtime_ns && prior.ctime_ns == e->ctime_ns) {
            retained = mapped ? prior.row : CC_ROW_NONE;
            key = prior.key;
            hint = prior.format_hint;
            cc_reuse_fields(&prior, e, fd);
            reuse = true;
        }
        cc_entry_clear(&prior);
    }
    struct cc_error read_error = {0};
    bool monitor = !reuse && e->key.size >= 1048576;
    struct file_progress progress = {.scan = s, .entry = e,
                                     .began = monitor || s->watching ? monotonic() : 0};
    if (s->watching && !reuse)
        scan_sample(s, CC_SCAN_READ, e->path, e->key.size, progress.began,
                    s->builder->info.files == s->kept_files);
    bool unreadable = !reuse && cc_hash_capture(fd, &key, &hint, monitor ? reading : NULL,
                                                 &progress, observe_header, &read_error);
    if (s->watching && !reuse && progress.began) {
        int64_t end = monotonic();
        if (end > progress.began)
            s->read_seconds += (end - progress.began) / 1e9;
    }
    if (!reuse && !unreadable && key.size == e->key.size)
        cc_sample_finish(&progress.sample, e, hint);
    free(progress.sample.bytes);
    failed_stat = fstat(fd, &snapshot) != 0;
    bool changed = !failed_stat && !cc_stat_unchanged(st, &snapshot);
    if (!failed_stat && !changed) {
        failed_stat = fstatat(parent, name, &snapshot, AT_SYMLINK_NOFOLLOW) != 0;
        changed = !failed_stat && !cc_stat_unchanged(st, &snapshot);
    }
    if (failed_stat || changed) {
        e->read_issue = failed_stat ? CC_READ_STAT : CC_READ_CHANGED;
        e->attribute_issue = CC_ATTR_CHANGED;
        free(e->metadata);
        e->metadata = NULL;
        e->metadata_size = 0;
        e->meta_flags &= ~CC_META_EXTENDED;
        s->unstable = true;
        e->meta_flags |= CC_META_PARTIAL;
        goto done;
    }
    if (unreadable || key.size != e->key.size) {
        e->read_issue = unreadable ? CC_READ_DATA : CC_READ_LENGTH;
        if (e->path && !cc_cancelled) {
            cc_progress("Unverified file %s. %s\n", progress_path(e->path),
                        *read_error.message ? read_error.message : "Unexpected file length");
        }
        goto done;
    }
    if (reuse) {
        s->reuse_row = retained;
        s->reused_file = true;
        ++s->reused;
    } else {
        s->hashed += key.size;
    }
    e->key = key;
    e->format_hint = hint;
    e->verified = true;
done:
    close(fd);
    return rc;
}

static int read_link(int parent, const char *name, struct cc_entry *e, struct cc_error *err)
{
    for (size_t cap = 256; cap < CC_FRAME_MAX; cap *= 2) {
        uint8_t *p = realloc(e->metadata, 8 + cap);
        if (!p) {
            return cc_fail(err, "Cannot allocate symbolic link target");
        }
        e->metadata = p;
        ssize_t n = readlinkat(parent, name, (char *)p + 8, cap);
        if (n < 0) {
            break;
        }
        if ((size_t)n < cap) {
            cc_put32(p, 0);
            cc_put32(p + 4, (uint32_t)n);
            e->metadata_size = 8 + (size_t)n;
            return 0;
        }
    }
    return cc_fail(err, "Cannot record symbolic link %s", e->path);
}

static int enqueue(struct scan *s, const struct stat *st, const char *rel, uint32_t row,
                   struct cc_error *err)
{
    struct directory *d = calloc(1, sizeof(*d));
    if (!d || !(d->rel = strdup(rel))) {
        free(d);
        return cc_fail(err, "Cannot allocate pending directory");
    }
    d->expected = *st;
    d->row = row;
    if (s->tail) {
        s->tail->next = d;
    } else {
        s->head = d;
    }
    s->tail = d;
    return 0;
}

/* Count exact surviving names in each sorted directory. A single shared
 * file is insufficient evidence when most of the old inventory is gone. */
static int root_evidence(struct scan *s, const struct cc_entry *e, struct cc_error *err)
{
    if (!s->old || s->builder->confirmed) {
        return 0;
    }
    const char *name = strrchr(e->path, '/');
    name = name ? name + 1 : e->path;
    while (s->previous < s->end) {
        struct cc_entry prior;
        uint32_t parent;
        if (cc_read_entry(s->old, (uint32_t)s->previous, &prior, &parent, err)) {
            return -1;
        }
        int cmp = strcmp(prior.path, name);
        bool match = !cmp && prior.kind == CC_FILE;
        /* There are no independent witnesses outside the chosen folder.
         * At an uncertain root, require the same path and full digest. */
        if (match && s->builder->folder && !s->trusted_root && !s->evidence && e->verified &&
            prior.verified && e->key.size && e->key.size == prior.key.size) {
            uint32_t ordinal;
            struct cc_group g;
            if (cc_group_ref(s->old, prior.row, &ordinal, err) ||
                cc_group(s->old, ordinal, &g, err)) {
                cc_entry_clear(&prior);
                return -1;
            }
            s->evidence = !cc_key_cmp(&g.key, &e->key);
        }
        cc_entry_clear(&prior);
        if (cmp > 0) {
            break;
        }
        s->previous++;
        if (match) {
            s->retained++;
            if (s->trusted_root || (!s->builder->folder && !s->old->info.groups)) {
                s->evidence = true;
            }
            break;
        }
    }
    if (!s->builder->folder && !s->evidence && e->verified && e->key.size) {
        struct cc_group g;
        int found = cc_find(s->old, &e->key, &g, err);
        if (found < 0) {
            return -1;
        }
        s->evidence = !found;
    }
    return 0;
}

static int check_coverage(struct scan *s, struct cc_error *err)
{
    if (s->builder->folder && !s->trusted_root && !s->evidence)
        return cc_fail(err, "Cannot verify the original source within this folder. "
                            "Check the mount and run a full refresh");
    if (!s->old || s->builder->confirmed || !s->old->info.files) {
        return 0;
    }
    uint64_t total = s->builder->folder ? s->prior_files : s->old->info.files;
    if (s->builder->info.exclude != s->old->info.exclude && s->builder->info.n_exclude) {
        for (uint32_t i = 0; i < s->old->info.rows; ++i) {
            struct cc_entry e;
            if (cc_row_meta(s->old, i, &e, err)) {
                return -1;
            }
            if (e.kind == CC_FILE && cc_omitted(&s->builder->info, e.path)) {
                total--;
            }
            cc_entry_clear(&e);
        }
    }
    if (total && !s->evidence) {
        return cc_fail(err, "No evidence of the original source at %s. Check mount or binding",
                       s->builder->info.root);
    }
    if (total >= s->retained + 2 && s->retained * 2 <= total) {
        return cc_fail(err, "%llu of %llu file paths disappeared. Check mount and confirm refresh",
                       (unsigned long long)(total - s->retained), (unsigned long long)total);
    }
    return 0;
}

static void report_scan(struct scan *s, bool final, const char *path)
{
    const struct cc_info *info = &s->builder->info;
    if (!final && (!cc_active_job || (!cc_active_job->progress && !cc_active_job->scan_progress_ms)) &&
        info->rows % 10000) {
        return;
    }
    int64_t now = monotonic();
    if (!final && s->last_progress && now - s->last_progress < progress_interval()) {
        return;
    }
    s->last_progress = now;
    double elapsed = s->started && now > s->started ? (now - s->started) / 1e9 : 0;
    uint64_t files = info->files - s->kept_files;
    uint64_t pending = info->unverified - s->kept_unverified;
    cc_progress("%s rows=%llu files=%llu bytes=%llu unverified=%llu "
                "verified=%llu reused=%llu metadata-partial=%llu retries=%llu "
                "%.1fs %.1f MiB/s   %s\n",
                s->builder->folder ? "folder scan" : "scan",
                (unsigned long long)(info->rows - s->kept_rows), (unsigned long long)files,
                (unsigned long long)(info->logical_bytes - s->kept_bytes),
                (unsigned long long)pending, (unsigned long long)(files - pending),
                (unsigned long long)s->reused, (unsigned long long)s->metadata_partial,
                (unsigned long long)s->retries, elapsed,
                elapsed > 0 ? s->hashed / elapsed / 1048576 : 0,
                final ? "Traversal complete. Checking inventory" : progress_path(path));
}

static void record_stat(int fd, const char *name, struct stat st, struct cc_entry *e)
{
    (void)fd;
    (void)name;
    e->mode = (uint32_t)st.st_mode;
    e->uid = st.st_uid;
    e->gid = st.st_gid;
    e->mtime_ns = ns(CC_MTIME(&st));
    e->atime_ns = ns(CC_ATIME(&st));
    e->ctime_ns = ns(CC_CTIME(&st));
#if defined(__linux__) && defined(STATX_BTIME)
    struct statx extra;
    if (!statx(fd, name, AT_SYMLINK_NOFOLLOW, STATX_BTIME, &extra) &&
        (extra.stx_mask & STATX_BTIME)) {
        e->btime_ns = ns((struct timespec){extra.stx_btime.tv_sec, extra.stx_btime.tv_nsec});
    }
#elif defined(__APPLE__)
    e->meta_flags |= CC_META_LOCAL_OWNER;
    e->btime_ns = ns(st.st_birthtimespec);
#endif
}

static int observe(struct scan *s, int fd, const char *name, struct cc_error *err)
{
    struct cc_entry e = {0};
    struct stat st;
    int rc = -1;
    e.path = cc_join(s->head->rel, name);
    if (!e.path) {
        return cc_fail(err, "Cannot allocate source path");
    }
    if (cc_omitted(&s->builder->info, e.path)) {
        rc = 0;
        goto done;
    }
    if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) || st.st_size < 0) {
        cc_fail(err, "Cannot observe %s: %s", e.path, strerror(errno));
        goto done;
    }
    record_stat(fd, name, st, &e);
    if (S_ISDIR(st.st_mode)) {
        e.kind = CC_DIR;
        if (enqueue(s, &st, e.path, (uint32_t)s->builder->info.rows, err)) {
            goto done;
        }
        int child = openat(fd, name, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (child < 0) {
            cc_fail(err, "Incomplete directory observation at %s", e.path);
            goto done;
        }
        capture_attributes(s->builder, child, &e);
        close(child);
    } else if (S_ISREG(st.st_mode)) {
        e.kind = CC_FILE;
        e.key.size = (uint64_t)st.st_size;
        if (file_read(s, fd, name, &st, &e, err)) {
            goto done;
        }
        if (s->unstable && !cc_cancelled && !fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) &&
            S_ISREG(st.st_mode) && st.st_size >= 0) {
            /* Discard the first observation completely. A retry may never
             * inherit a hash, format or attributes from the previous read. */
            cc_progress("Changed while reading. Retrying %s\n", progress_path(e.path));
            ++s->retries;
            if ((uint64_t)st.st_size != e.key.size)
                s->discovery.size_failed = true;
            char *path = e.path;
            e.path = NULL;
            cc_entry_clear(&e);
            e.path = path;
            e.kind = CC_FILE;
            e.key.size = (uint64_t)st.st_size;
            record_stat(fd, name, st, &e);
            bool force = s->force;
            s->force = true;
            int retry = file_read(s, fd, name, &st, &e, err);
            s->force = force;
            if (retry) {
                goto done;
            }
        }
        if (s->unstable) {
            cc_progress("Still changing. Pending verification for %s\n", progress_path(e.path));
        }
        if (s->reuse_row != CC_ROW_NONE) {
            ++s->previous;
            ++s->retained;
            s->evidence = true;
        } else if (root_evidence(s, &e, err)) {
            goto done;
        }
    } else if (S_ISLNK(st.st_mode)) {
        e.kind = CC_LINK;
        if (read_link(fd, name, &e, err)) {
            goto done;
        }
    } else {
        e.kind = CC_SPECIAL;
    }
    if (e.kind == CC_FILE && s->reuse_row != CC_ROW_NONE) {
        struct cc_entry retained = e;
        retained.path = (char *)name;
        retained.row = s->reuse_row;
        rc = cc_retain_row(s->builder, &retained, s->head->row, err);
    } else {
        rc = cc_builder_push(s->builder, &e, s->head->row, name, err);
    }
    if (!rc && s->builder->checkpoint && e.kind == CC_FILE)
        rc = cc_checkpoint_save(s->builder->checkpoint, &e, err);
    if (!rc) {
        s->metadata_partial += !!(e.meta_flags & CC_META_INCOMPLETE);
        if (e.kind == CC_FILE)
            scan_sample(s, !e.verified ? CC_SCAN_PENDING :
                        s->reused_file ? CC_SCAN_REUSED : CC_SCAN_FILE,
                        e.path, e.key.size, 0, false);
        report_scan(s, false, e.path);
    }
done:
    cc_entry_clear(&e);
    return rc;
}

static int compare_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int open_directory(int root, const char *rel, const struct stat *expected)
{
    char *path = strdup(rel), *save = NULL;
    if (!path) {
        return -1;
    }
    int fd = dup(root);
    for (char *p = strtok_r(path, "/", &save); p && fd >= 0; p = strtok_r(NULL, "/", &save)) {
        struct stat parent;
        if (fstat(fd, &parent) ||
            (expected && expected->st_dev == parent.st_dev && expected->st_ino == parent.st_ino)) {
            close(fd);
            fd = -1;
            errno = ELOOP;
            break;
        }
        int sub = openat(fd, p, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        close(fd);
        fd = sub;
    }
    free(path);
    return fd;
}

/* Both name streams are sorted. A quick check compares direct children
 * only. It never opens their data or trusts a matching stat as a digest. */
static int check_child(struct scan *s, int fd, const char *name, struct cc_error *err)
{
    struct cc_folder_check *check = s->check;
    char *rel = cc_join(s->head->rel, name);
    if (!rel)
        return cc_fail(err, "Cannot allocate child path");
    bool excluded = cc_omitted(&s->old->info, rel);
    free(rel);
    if (excluded)
        return 0;
    struct stat st;
    bool readable = !fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) && st.st_size >= 0;
    while (s->previous < s->end) {
        struct cc_entry e;
        uint32_t parent;
        if (cc_cancelled)
            return cc_fail(err, "Folder check cancelled");
        if (cc_read_entry(s->old, (uint32_t)s->previous, &e, &parent, err))
            return -1;
        int cmp = strcmp(e.path, name);
        if (!cmp) {
            if (!readable)
                ++check->unresolved;
            else if (e.mode != st.st_mode || e.uid != st.st_uid || e.gid != st.st_gid ||
                     e.mtime_ns != ns(CC_MTIME(&st)) || e.ctime_ns != ns(CC_CTIME(&st)) ||
                     (e.kind == CC_FILE && e.key.size != (uint64_t)st.st_size))
                ++check->changed;
            else if ((e.kind == CC_FILE && !e.verified) || (e.meta_flags & CC_META_INCOMPLETE))
                ++check->unresolved;
            else
                ++check->same;
        }
        cc_entry_clear(&e);
        if (cmp > 0)
            break;
        ++s->previous;
        if (!cmp)
            return 0;
        ++check->missing;
    }
    if (readable)
        ++check->added;
    else
        ++check->unresolved;
    return 0;
}

/* A high-fanout directory can take seconds just to enumerate. Sample an
 * included name before the sort, without making it a usable observation. */
static void listing_progress(struct scan *s, const char *name, size_t count)
{
    if (!s->builder || s->check || (count > 1 && count % 256))
        return;
    int64_t now = monotonic();
    if (!now || (s->last_listing && now - s->last_listing < progress_interval()))
        return;
    char *path = cc_join(s->head->rel, name);
    if (!path)
        return;
    if (!cc_omitted(&s->builder->info, path)) {
        s->last_listing = now;
        if (s->counted)
            scan_sample(s, CC_SCAN_LIST, path, 0, 0, false);
        cc_progress("Listing folder    /    %zu names seen    /    Pending    /    %s\n", count,
                    progress_path(path));
    }
    free(path);
}

static const char *listing_name(const struct scan *s)
{
    return *s->head->rel ? progress_path(s->head->rel) : "source root";
}

static int list_directory(struct scan *s, struct cc_error *err)
{
    int fd = open_directory(s->root, s->head->rel, &s->head->expected);
    DIR *dir = fd < 0 ? NULL : fdopendir(fd);
    if (!dir) {
        int failure = errno;
        if (fd >= 0) {
            close(fd);
        }
        return cc_fail(err, "Cannot open directory %s: %s", listing_name(s), strerror(failure));
    }
    char **names = NULL;
    size_t n = 0, cap = 0;
    int rc = -1;
    struct stat cur;
    bool discovering_tree = s->watching && !s->counted;
    if (discovering_tree)
        scan_sample(s, CC_SCAN_DISCOVER, s->head->rel, 0, 0, true);
    for (;;) {
        errno = 0;
        struct dirent *d = readdir(dir);
        if (cc_cancelled) {
            cc_fail(err, "Scan cancelled while listing %s", listing_name(s));
            goto done;
        }
        if (!d) {
            int failure = errno;
            if (failure) {
                cc_fail(err, "Incomplete directory listing at %s: %s", listing_name(s),
                        strerror(failure));
                goto done;
            }
            break;
        }
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..")) {
            continue;
        }
        if (discovering_tree && !s->discovery.failed)
            cc_discover_item(&s->discovery, &s->builder->info, fd, s->head->rel, d, discovering, s);
        if (n == cap) {
            cap = cap ? cap * 2 : 128;
            void *v = realloc(names, cap * sizeof(*names));
            if (!v) {
                cc_fail(err, "Cannot allocate directory listing");
                goto done;
            }
            names = v;
        }
        names[n] = strdup(d->d_name);
        if (!names[n]) {
            cc_fail(err, "Cannot allocate directory entry");
            goto done;
        }
        n++;
        listing_progress(s, d->d_name, n);
    }
    if (discovering_tree) {
        s->counted = true;
        s->traversal = monotonic();
        if (fstat(fd, &cur) || !cc_stat_unchanged(&cur, &s->head->expected))
            s->discovery.failed = true;
        scan_sample(s, CC_SCAN_LIST, s->head->rel, 0, 0, true);
    }
    if (n > 1) {
        qsort(names, n, sizeof(*names), compare_names);
    }
    if (s->old && !s->check && !s->builder->confirmed) {
        uint64_t count;
        int found = cc_children(s->old, s->head->rel, &s->previous, &count, err);
        if (found < 0) {
            goto done;
        }
        s->end = s->previous + count;
    }
    for (size_t i = 0; i < n; ++i) {
        if (i && !strcmp(names[i], names[i - 1])) {
            cc_fail(err, "Unstable directory %s", listing_name(s));
            goto done;
        }
        if (cc_cancelled) {
            cc_fail(err, "Directory check cancelled at %s", listing_name(s));
            goto done;
        }
        if (s->check ? check_child(s, fd, names[i], err) : observe(s, fd, names[i], err)) {
            goto done;
        }
    }
    if (fstat(fd, &cur) || !cc_stat_unchanged(&cur, &s->head->expected)) {
        cc_fail(err, "Directory changed during listing: %s", listing_name(s));
        goto done;
    }
    rc = 0;
done:
    closedir(dir);
    for (size_t i = 0; i < n; ++i) {
        free(names[i]);
    }
    free(names);
    return rc;
}

int cc_check_folder(struct cc_catalog *old, const char *root, const char *folder,
                    const struct cc_root_hint *expected, struct cc_folder_check *result,
                    struct cc_error *err)
{
    *result = (struct cc_folder_check){0};
    struct directory d = {.rel = (char *)folder};
    struct cc_builder b = {.info = old->info, .folder = *folder ? folder : NULL};
    struct scan s = {.builder = &b, .old = old, .head = &d, .check = result};
    uint64_t count;
    if (strcmp(root, old->info.root))
        return cc_fail(err, "Refresh the entire source first to confirm the changed binding");
    if ((*folder && !cc_valid_path(folder)) || cc_omitted(&old->info, folder) ||
        cc_children(old, folder, &s.previous, &count, err))
        return cc_fail(err, "Select an indexed folder or the source root");
    s.end = s.previous + count;
    s.root = b.source_fd = open(root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct cc_root_hint observed;
    int rc = -1;
    if (s.root < 0 || fstat(s.root, &b.source_snapshot) || cc_root_observe(s.root, &observed) ||
        cc_root_compare(expected, &observed) == CC_ROOT_CONFLICT) {
        cc_fail(err, "Reconnect the original source before checking this folder");
        goto done;
    }
    result->trusted = cc_root_compare(expected, &observed) == CC_ROOT_MATCH;
    int fd = open_directory(s.root, folder, NULL);
    if (fd < 0 || fstat(fd, &d.expected)) {
        if (fd >= 0)
            close(fd);
        cc_fail(err, "Cannot open the selected folder. Check the mount or refresh its parent");
        goto done;
    }
    close(fd);
    b.folder_snapshot = d.expected;
    if (list_directory(&s, err) || cc_check_source(&b, err))
        goto done;
    result->missing += s.end - s.previous;
    rc = 0;
done:
    if (s.root >= 0)
        close(s.root);
    return rc;
}

static void pop_directory(struct scan *s)
{
    struct directory *d = s->head;
    s->head = d->next;
    if (!s->head)
        s->tail = NULL;
    free(d->rel);
    free(d);
}

static int selected_directory(struct scan *s, uint32_t parent, const char *name,
                              struct cc_error *err)
{
    struct cc_builder *b = s->builder;
    int fd = open_directory(s->root, b->folder, NULL);
    if (fd < 0 || fstat(fd, &b->folder_snapshot)) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err,
                       "Cannot open the selected folder. Check the mount or refresh its parent");
    }
    struct cc_entry e = {.kind = CC_DIR, .path = (char *)b->folder};
    record_stat(fd, ".", b->folder_snapshot, &e);
    capture_attributes(b, fd, &e);
    close(fd);
    int rc = enqueue(s, &b->folder_snapshot, b->folder, (uint32_t)b->info.rows, err);
    if (!rc)
        rc = cc_builder_push(b, &e, parent, name, err);
    free(e.metadata);
    return rc;
}

/* Original directory runs are ordered by parent row. Drop descendants
 * of the selected directory by leaving their map positions undefined.
 * Interleave new live directory runs before the next retained parent.
 * No sibling directory on the live source is opened or enumerated. */
static int scan_folder(struct scan *s, struct cc_error *err)
{
    struct cc_builder *b = s->builder;
    struct cc_entry e;
    int rc = cc_lookup(s->old, b->folder, &e, err);
    if (rc < 0)
        return -1;
    bool directory = !rc && e.kind == CC_DIR;
    uint64_t selected = e.row;
    cc_entry_clear(&e);
    if (!directory)
        return cc_fail(err, "Select a folder already present in the catalog");
    cc_progress("Verifying the source catalog before updating a folder\n");
    if (cc_retain_begin(b, s->old, err))
        return -1;
    uint32_t *map = b->sort.positions;
    for (uint32_t i = 0; i < s->old->info.rows; ++i) {
        uint32_t parent;
        if (cc_cancelled)
            return cc_fail(err, "Folder refresh cancelled");
        if (cc_read_entry(s->old, i, &e, &parent, err))
            return -1;
        if (parent != CC_ROW_NONE && map[parent] == CC_ROW_NONE) {
            s->prior_files += e.kind == CC_FILE;
            cc_entry_clear(&e);
            continue;
        }
        uint32_t target = parent == CC_ROW_NONE ? CC_ROW_NONE : map[parent];
        while (target != CC_ROW_NONE && s->head && s->head->row < target) {
            if (list_directory(s, err)) {
                cc_entry_clear(&e);
                return -1;
            }
            pop_directory(s);
        }
        if (i == selected)
            rc = selected_directory(s, target, e.path, err);
        else {
            rc = cc_retain_row(b, &e, target, err);
            ++s->kept_rows;
            if (e.kind == CC_FILE) {
                ++s->kept_files;
                s->kept_bytes += e.key.size;
                s->kept_unverified += !e.verified;
            }
        }
        cc_entry_clear(&e);
        if (rc)
            return -1;
    }
    return 0;
}

int cc_scan_inventory(struct cc_builder *b, struct cc_catalog *old, bool force,
                      struct cc_error *err)
{
    bool same = old && !strcmp(b->info.root, old->info.root);
    struct scan s = {.started = monotonic(),
                     .watching = cc_active_job && cc_active_job->scan_progress,
                     .builder = b,
                     .old = old,
                     .trusted_root = same && !b->expected_root,
                     .force = force || !same};
    struct stat st;
    s.root = open(b->info.root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (s.root < 0 || fstat(s.root, &st)) {
        if (s.root >= 0) {
            close(s.root);
        }
        return cc_fail(err, "Cannot open source directory %s", b->info.root);
    }
    b->guarded = true;
    b->source_fd = s.root;
    b->source_snapshot = st;
    if (b->observed_root) {
        if (cc_root_observe(s.root, b->observed_root))
            return cc_fail(err, "Cannot identify the mounted root");
        enum cc_root_state state = cc_root_compare(b->expected_root, b->observed_root);
        if (state == CC_ROOT_CONFLICT ||
            (b->confirmed && b->expected_root &&
             memcmp(b->expected_root, b->observed_root, sizeof(*b->expected_root))))
            return cc_fail(err, "The mounted root changed. Verify the source again");
        s.trusted_root = state == CC_ROOT_MATCH && same;
        /* Never use a cached hash to establish continuity at an uncertain root. */
        s.force |= !s.trusted_root;
    }
    if (b->initial_file &&
        cc_checkpoint_open(&b->checkpoint, b->initial_dir, b->initial_file, b->manifest,
                           b->observed_root, b->resume, err))
        return -1;
    if (old && !s.force && s.trusted_root && !b->folder && !b->confirmed) {
        cc_progress("Verifying the source catalog before reusing digests\n");
        if (cc_retain_begin(b, old, err)) {
            return -1;
        }
    }
    int rc = b->folder ? scan_folder(&s, err) : enqueue(&s, &st, "", CC_ROW_NONE, err);
    while (s.head) {
        if (!rc) {
            rc = list_directory(&s, err);
        }
        pop_directory(&s);
    }
    struct stat current;
    if (!rc && (lstat(b->info.root, &current) || !cc_stat_unchanged(&st, &current))) {
        rc = cc_fail(err, "Source root changed during scan");
    }
    if (!rc) {
        scan_sample(&s, CC_SCAN_VERIFY, NULL, 0, 0, true);
        report_scan(&s, true, NULL);
        rc = check_coverage(&s, err);
    }
    return rc;
}

static int by_row(const void *a, const void *b)
{
    const struct cc_update *x = a, *y = b;
    return (x->entry.row > y->entry.row) - (x->entry.row < y->entry.row);
}

/* Open every component beneath the pinned root without following links.
 * Observe only the explicitly named regular files. */
static int open_parent(int root, const char *path)
{
    char *parent = strdup(path);
    if (!parent) {
        return -1;
    }
    char *slash = strrchr(parent, '/');
    if (slash) {
        *slash = 0;
    }
    int fd = open_directory(root, slash ? parent : "", NULL);
    free(parent);
    return fd;
}

/* Index generation and validation may take minutes. Keep the root pinned
 * and recheck all corrected paths immediately before atomic replacement. */
int cc_check_source(struct cc_builder *b, struct cc_error *err)
{
    struct stat current;
    if (b->folder) {
        int fd = open_directory(b->source_fd, b->folder, &b->folder_snapshot);
        bool stable =
            fd >= 0 && !fstat(fd, &current) && cc_stat_unchanged(&current, &b->folder_snapshot);
        if (fd >= 0)
            close(fd);
        if (!stable)
            return cc_fail(err, "Selected folder changed or disconnected");
    }
    if (b->n_updates && cc_active_job && cc_active_job->progress) {
        cc_progress("Checking %zu corrected donor paths\n", b->n_updates);
    }
    for (size_t i = 0; i < b->n_updates; ++i) {
        struct cc_update *u = &b->updates[i];
        const char *name = strrchr(u->path, '/');
        int parent = open_parent(b->source_fd, u->path);
        const char *leaf = name ? name + 1 : u->path;
        bool stable = false;
        if (parent >= 0 && u->missing) {
            stable = fstatat(parent, leaf, &current, AT_SYMLINK_NOFOLLOW) && errno == ENOENT;
        } else if (parent >= 0 && !u->entry.verified) {
            stable = !fstatat(parent, leaf, &current, AT_SYMLINK_NOFOLLOW) &&
                     cc_stat_unchanged(&u->expected, &current);
        } else if (parent >= 0) {
            int fd = openat(parent, leaf, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
            stable = fd >= 0 && !fstat(fd, &current) && cc_stat_unchanged(&u->expected, &current);
            if (fd >= 0) {
                close(fd);
            }
        }
        if (parent >= 0) {
            close(parent);
        }
        if (!stable || cc_cancelled) {
            return cc_fail(err, "Correction cancelled or donor changed during publication");
        }
    }
    if (fstat(b->source_fd, &current) || !cc_stat_unchanged(&b->source_snapshot, &current) ||
        lstat(b->info.root, &current) || !cc_stat_unchanged(&b->source_snapshot, &current)) {
        return cc_fail(err, "Source disconnected or replaced during the operation");
    }
    return 0;
}

static int correction(int root, const char *path, const struct cc_entry *prior, bool retry,
                      struct cc_update *update, struct cc_error *err)
{
    struct cc_entry *out = &update->entry;
    int fd = open_parent(root, path);
    if (fd < 0) {
        return retry ? cc_fail(err, "Cannot reach the parent of %s. Refresh its folder", path) : 0;
    }
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    struct stat st;
    int rc = 0;
    int status = fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW);
    if (!status && S_ISREG(st.st_mode) && st.st_size >= 0) {
        struct scan s = {.force = true};
        update->path = path;
        update->expected = st;
        out->kind = CC_FILE;
        out->row = prior->row;
        out->key.size = (uint64_t)st.st_size;
        record_stat(fd, name, st, out);
        out->path = (char *)path;
        rc = file_read(&s, fd, name, &st, out, err);
        out->path = NULL;
    } else if (retry && status && errno == ENOENT) {
        /* Do not delete the row from a single-path observation. Keep its
         * last known length as pending and discard any prior digest. */
        update->path = path;
        update->missing = true;
        out->kind = CC_FILE;
        out->row = prior->row;
        out->mode = prior->mode;
        out->key.size = prior->key.size;
        out->read_issue = CC_READ_MISSING;
        out->attribute_issue = CC_ATTR_UNOBSERVED;
        out->meta_flags = CC_META_PARTIAL;
    } else if (retry) {
        rc = cc_fail(err, "Cannot confirm a regular file at %s. Refresh its folder", path);
    }
    close(fd);
    return rc;
}

/* If the server exposes no reliable directory birth time, seek an
 * independently verified, unchanged path. Bound extra reads on large disks.
 * Absence of evidence defers correction to a user-initiated refresh. */
static int sample_root(struct cc_catalog *old, int root, struct cc_error *err)
{
    uint64_t count = old->info.groups, probes = count < 16 ? count : 16;
    uint64_t budget = 16 * 1024 * 1024;
    for (uint64_t i = 0; i < probes && budget; ++i) {
        struct cc_group g;
        struct cc_entry prior;
        uint64_t row;
        if (cc_cancelled)
            return cc_fail(err, "Cancelled during source validation");
        if (cc_group(old, i * count / probes, &g, err))
            return -1;
        if (!g.key.size || g.key.size > budget)
            continue;
        if (cc_occurrence(old, &g, 0, &row, err) || cc_row_meta(old, row, &prior, err))
            return -1;
        int fd = open_parent(root, prior.path);
        const char *name = strrchr(prior.path, '/');
        name = name ? name + 1 : prior.path;
        struct stat st;
        struct cc_entry entry = {.kind = CC_FILE, .key = g.key};
        struct scan scan = {.force = true};
        int rc = 0;
        if (fd >= 0 && !fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode) &&
            (uint64_t)st.st_size == g.key.size) {
            budget -= g.key.size;
            rc = file_read(&scan, fd, name, &st, &entry, err);
        }
        if (fd >= 0)
            close(fd);
        bool match = entry.verified && !cc_key_cmp(&entry.key, &g.key);
        cc_entry_clear(&entry);
        cc_entry_clear(&prior);
        if (rc || match)
            return rc ? -1 : 1;
    }
    return 0;
}

/* Reads can advance atime. All other recorded observations participate in
 * correction, even when the approved output keeps its original metadata. */
static bool same_observation(const struct cc_entry *a, const struct cc_entry *b)
{
    return a->verified == b->verified && a->format_hint == b->format_hint &&
           a->read_issue == b->read_issue && a->attribute_issue == b->attribute_issue &&
           !cc_key_cmp(&a->key, &b->key) && a->mtime_ns == b->mtime_ns &&
           a->ctime_ns == b->ctime_ns && a->btime_ns == b->btime_ns && a->mode == b->mode &&
           a->uid == b->uid && a->gid == b->gid && a->meta_flags == b->meta_flags &&
           a->metadata_size == b->metadata_size &&
           (!a->metadata_size || !memcmp(a->metadata, b->metadata, a->metadata_size));
}

static int corrections(const char *file, struct cc_catalog *old, const char *binding,
                       const char *const *paths, size_t count, const struct cc_root_hint *expected,
                       int pinned_root, char published[37], bool retry, struct cc_error *err)
{
    if (published) {
        *published = 0;
    }
    if (!count) {
        return 0;
    }
    int rc = 0;
    size_t n = 0;
    struct cc_scratch changes = {0};
    struct cc_update *edits = NULL;
    int root = open(binding, O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat original, current;
    if (root < 0 || fstat(root, &original)) {
        goto done;
    }
    if (pinned_root >= 0) {
        struct stat saved;
        if (fstat(pinned_root, &saved) || saved.st_dev != original.st_dev ||
            saved.st_ino != original.st_ino) {
            cc_progress("Source changed during copy. Catalog unchanged for %s\n", binding);
            goto done;
        }
    }
    char *canonical = realpath(binding, NULL);
    bool same = canonical && !strcmp(canonical, old->info.root);
    free(canonical);
    if (!same) {
        rc = cc_fail(err, "Confirm the changed source binding with a full refresh");
        goto done;
    }
    if (expected) {
        struct cc_root_hint observed;
        if (cc_root_observe(root, &observed)) {
            cc_progress("Root unavailable. Catalog unchanged for %s\n", binding);
            goto done;
        }
        enum cc_root_state state = cc_root_compare(expected, &observed);
        int matched =
            state == CC_ROOT_UNKNOWN ? sample_root(old, root, err) : state == CC_ROOT_MATCH;
        if (matched < 0) {
            rc = -1;
            goto done;
        }
        if (!matched) {
            cc_progress("Verify the source and refresh %s. Catalog unchanged.\n", binding);
            goto done;
        }
    }
    edits = cc_scratch_table(&changes, count, sizeof(*edits));
    if (!edits) {
        rc = cc_fail(err, "Cannot allocate correction list");
        goto done;
    }
    for (size_t i = 0; i < count; ++i) {
        struct cc_entry prior;
        if (cc_cancelled || !cc_valid_path(paths[i])) {
            rc = cc_fail(err, "Cancelled or invalid correction path");
            goto done;
        }
        int found = cc_lookup(old, paths[i], &prior, err);
        if (found < 0) {
            rc = -1;
            goto done;
        }
        if (found || prior.kind != CC_FILE) {
            cc_entry_clear(&prior);
            continue;
        }
        struct cc_update fresh = {0};
        rc = correction(root, paths[i], &prior, retry, &fresh, err);
        if (!rc && (fresh.entry.verified || (retry && fresh.entry.read_issue)) &&
            !same_observation(&fresh.entry, &prior)) {
            edits[n++] = fresh;
        } else {
            cc_entry_clear(&fresh.entry);
        }
        cc_entry_clear(&prior);
        if (rc) {
            goto done;
        }
    }
    if (!n) {
        goto done;
    }
    if (lstat(binding, &current) || !cc_stat_unchanged(&original, &current)) {
        rc = cc_fail(err, "Source changed during correction");
        goto done;
    }
    qsort(edits, n, sizeof(*edits), by_row);
    for (size_t i = 1; i < n; ++i) {
        if (edits[i].entry.row == edits[i - 1].entry.row) {
            if (!same_observation(&edits[i].entry, &edits[i - 1].entry)) {
                rc = cc_fail(err, "Unstable donor during correction");
                goto done;
            }
        }
    }
    size_t unique = 0;
    for (size_t i = 0; i < n; ++i) {
        if (unique && edits[i].entry.row == edits[unique - 1].entry.row) {
            cc_entry_clear(&edits[i].entry);
        } else {
            edits[unique++] = edits[i];
        }
    }
    n = unique;
    rc = cc_apply_corrections(file, old, edits, n, root, &original, published, err);
done:
    for (size_t i = 0; i < n; ++i) {
        cc_entry_clear(&edits[i].entry);
    }
    cc_scratch_clear(&changes);
    if (root >= 0) {
        close(root);
    }
    return rc;
}

int cc_correct_open(const char *file, struct cc_catalog *old, const char *binding,
                    const char *const *paths, size_t count, const struct cc_root_hint *expected,
                    int pinned_root, char published[37], struct cc_error *err)
{
    return corrections(file, old, binding, paths, count, expected, pinned_root, published, false,
                       err);
}

int cc_retry_open(const char *file, struct cc_catalog *old, const char *binding,
                  const char *const *paths, size_t count, const struct cc_root_hint *expected,
                  struct cc_error *err)
{
    return corrections(file, old, binding, paths, count, expected, -1, NULL, true, err);
}

int cc_correct_guarded(const char *file, const char *binding, const char *const *paths,
                       size_t count, const struct cc_root_hint *expected, int pinned_root,
                       struct cc_error *err)
{
    if (!count) {
        return 0;
    }
    struct cc_catalog *old;
    if (cc_catalog_open(file, &old, err)) {
        return -1;
    }
    int rc = cc_correct_open(file, old, binding, paths, count, expected, pinned_root, NULL, err);
    cc_catalog_close(old);
    return rc;
}

int cc_catalog_correct(const char *file, const char *binding, const char *const *paths,
                       size_t count, struct cc_error *err)
{
    return cc_correct_guarded(file, binding, paths, count, NULL, -1, err);
}
