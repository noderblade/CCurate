#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ccurate/root.h"
#include "private.h"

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
    bool force, trusted_root, evidence;
    uint64_t retained, previous, end;
    int64_t last_progress;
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
static bool unchanged(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_mode == b->st_mode &&
           a->st_size == b->st_size && ns(CC_MTIME(a)) == ns(CC_MTIME(b)) &&
           ns(CC_CTIME(a)) == ns(CC_CTIME(b));
}

static int attributes(int fd, struct cc_entry *e)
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
        return len == 0 || errno == ENOTSUP || errno == ENOSYS ? 0 : -1;
    }
    char *keys = malloc((size_t)len);
    if (!keys || list_keys(fd, keys, (size_t)len) != len) {
        free(keys);
        return -1;
    }
    int rc = -1;
    for (char *p = keys; p < keys + len; p += strlen(p) + 1) {
        size_t n = strlen(p);
        if (cc_alternate_stream(p, n))
            continue;
        ssize_t size = read_key(fd, p, NULL, 0);
        if (size < 0 || (uint64_t)size + 8 + n + e->metadata_size > CC_FRAME_MAX) {
            goto done;
        }
        size_t next = 8 + n + (size_t)size + e->metadata_size;
        uint8_t *data = realloc(e->metadata, next);
        if (!data) {
            goto done;
        }
        e->metadata = data;
        data += e->metadata_size;
        cc_put32(data, (uint32_t)n);
        cc_put32(data + 4, (uint32_t)size);
        memcpy(data + 8, p, n);
        if (read_key(fd, p, data + 8 + n, (size_t)size) != size) {
            goto done;
        }
        e->metadata_size = next;
    }
    rc = 0;
done:
    free(keys);
    return rc;
#else
    (void)fd;
    (void)e;
    return 0;
#endif
}

static void capture_attributes(int fd, struct cc_entry *e)
{
    if (attributes(fd, e)) {
        e->meta_flags |= CC_META_PARTIAL;
        cc_progress("Incomplete extended metadata for %s. File bytes are checked separately.\n",
                    e->path ? e->path : "source entry");
    }
}

static int file_read(struct scan *s, int parent, const char *name, const struct stat *st,
                     struct cc_entry *e, struct cc_error *err)
{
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
        e->meta_flags |= CC_META_PARTIAL;
        return 0;
    }
    int rc = 0;
    struct stat snapshot;
    if (fstat(fd, &snapshot) || !unchanged(st, &snapshot) ||
        (flock(fd, LOCK_SH | LOCK_NB) && errno != ENOTSUP && errno != ENOSYS)) {
        e->meta_flags |= CC_META_PARTIAL;
        goto done;
    }
    capture_attributes(fd, e);
    bool reuse = false;
    struct cc_key key = {0};
    if (s->old && !s->force) {
        struct cc_entry prior;
        int found = cc_lookup(s->old, e->path, &prior, err);
        if (found < 0) {
            rc = -1;
            goto done;
        }
        if (!found && prior.verified && prior.key.size == e->key.size &&
            prior.mtime_ns == e->mtime_ns && prior.ctime_ns == e->ctime_ns) {
            key = prior.key;
            reuse = true;
        }
        cc_entry_clear(&prior);
    }
    struct cc_error read_error = {0};
    bool unreadable = (!reuse && cc_hash_fd(fd, &key, &read_error)) || key.size != e->key.size;
    if (fstat(fd, &snapshot) || !unchanged(st, &snapshot) ||
        fstatat(parent, name, &snapshot, AT_SYMLINK_NOFOLLOW) || !unchanged(st, &snapshot)) {
        e->meta_flags |= CC_META_PARTIAL;
        goto done;
    }
    if (unreadable)
        goto done;
    e->key = key;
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
        cc_entry_clear(&prior);
        if (cmp > 0) {
            break;
        }
        s->previous++;
        if (match) {
            s->retained++;
            if (s->trusted_root || !s->old->info.groups) {
                s->evidence = true;
            }
            break;
        }
    }
    if (!s->evidence && e->verified && e->key.size) {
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
    if (!s->old || s->builder->confirmed || !s->old->info.files) {
        return 0;
    }
    uint64_t total = s->old->info.files;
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

static void report_scan(struct scan *s, bool final)
{
    const struct cc_info *info = &s->builder->info;
    if (cc_active_job && cc_active_job->progress) {
        struct timespec now;
        if (!clock_gettime(CLOCK_MONOTONIC, &now)) {
            int64_t t = ns(now);
            if (!final && s->last_progress && t - s->last_progress < 250000000) {
                return;
            }
            s->last_progress = t;
        }
    } else if (final || info->rows % 10000) {
        return;
    }
    cc_progress("scan rows=%llu files=%llu bytes=%llu unverified=%llu\n",
                (unsigned long long)info->rows, (unsigned long long)info->files,
                (unsigned long long)info->logical_bytes, (unsigned long long)info->unverified);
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
        capture_attributes(child, &e);
        close(child);
    } else if (S_ISREG(st.st_mode)) {
        e.kind = CC_FILE;
        e.key.size = (uint64_t)st.st_size;
        if (file_read(s, fd, name, &st, &e, err) || root_evidence(s, &e, err)) {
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
    rc = cc_builder_push(s->builder, &e, s->head->row, name, err);
    if (!rc) {
        report_scan(s, false);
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

static int list_directory(struct scan *s, struct cc_error *err)
{
    int fd = open_directory(s->root, s->head->rel, &s->head->expected);
    DIR *dir = fd < 0 ? NULL : fdopendir(fd);
    if (!dir) {
        if (fd >= 0) {
            close(fd);
        }
        return cc_fail(err, "Cannot open directory %s: %s", s->head->rel, strerror(errno));
    }
    char **names = NULL;
    size_t n = 0, cap = 0;
    int rc = -1;
    struct stat cur;
    for (;;) {
        errno = 0;
        struct dirent *d = readdir(dir);
        if (cc_cancelled || (!d && errno)) {
            cc_fail(err, "Incomplete directory %s", s->head->rel);
            goto done;
        }
        if (!d) {
            break;
        }
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..")) {
            continue;
        }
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
    }
    if (n > 1) {
        qsort(names, n, sizeof(*names), compare_names);
    }
    if (s->old && !s->builder->confirmed) {
        uint64_t count;
        int found = cc_children(s->old, s->head->rel, &s->previous, &count, err);
        if (found < 0) {
            goto done;
        }
        s->end = s->previous + count;
    }
    for (size_t i = 0; i < n; ++i) {
        if (i && !strcmp(names[i], names[i - 1])) {
            cc_fail(err, "Unstable directory %s", s->head->rel);
            goto done;
        }
        if (observe(s, fd, names[i], err)) {
            goto done;
        }
    }
    if (fstat(fd, &cur) || !unchanged(&cur, &s->head->expected)) {
        cc_fail(err, "Directory changed during listing: %s", s->head->rel);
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

int cc_scan_inventory(struct cc_builder *b, struct cc_catalog *old, bool force,
                      struct cc_error *err)
{
    bool same = old && !strcmp(b->info.root, old->info.root);
    struct scan s = {.builder = b,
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
    int rc = enqueue(&s, &st, "", CC_NONE, err);
    while (s.head) {
        struct directory *d = s.head;
        if (!rc) {
            rc = list_directory(&s, err);
        }
        s.head = d->next;
        free(d->rel);
        free(d);
    }
    struct stat current;
    if (!rc && (lstat(b->info.root, &current) || !unchanged(&st, &current))) {
        rc = cc_fail(err, "Source root changed during scan");
    }
    if (!rc) {
        report_scan(&s, true);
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
    if (b->n_updates && cc_active_job && cc_active_job->progress) {
        cc_progress("Checking %zu corrected donor paths\n", b->n_updates);
    }
    for (size_t i = 0; i < b->n_updates; ++i) {
        struct cc_update *u = &b->updates[i];
        const char *name = strrchr(u->path, '/');
        int parent = open_parent(b->source_fd, u->path);
        int fd = parent < 0 ? -1
                            : openat(parent, name ? name + 1 : u->path,
                                     O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        bool stable = fd >= 0 && !fstat(fd, &current) && unchanged(&u->expected, &current);
        if (fd >= 0) {
            close(fd);
        }
        if (parent >= 0) {
            close(parent);
        }
        if (!stable || cc_cancelled) {
            return cc_fail(err, "Correction cancelled or donor changed during publication");
        }
    }
    if (fstat(b->source_fd, &current) || !unchanged(&b->source_snapshot, &current) ||
        lstat(b->info.root, &current) || !unchanged(&b->source_snapshot, &current)) {
        return cc_fail(err, "Source disconnected or replaced before publication");
    }
    return 0;
}

static int correction(int root, const char *path, uint64_t row, struct cc_update *update,
                      struct cc_error *err)
{
    struct cc_entry *out = &update->entry;
    int fd = open_parent(root, path);
    if (fd < 0) {
        return 0;
    }
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    struct stat st;
    int rc = 0;
    if (!fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode) && st.st_size >= 0) {
        struct scan s = {.force = true};
        update->path = path;
        update->expected = st;
        out->kind = CC_FILE;
        out->row = row;
        out->key.size = (uint64_t)st.st_size;
        record_stat(fd, name, st, out);
        rc = file_read(&s, fd, name, &st, out, err);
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
    return a->verified == b->verified && !cc_key_cmp(&a->key, &b->key) &&
           a->mtime_ns == b->mtime_ns && a->ctime_ns == b->ctime_ns && a->btime_ns == b->btime_ns &&
           a->mode == b->mode && a->uid == b->uid && a->gid == b->gid &&
           a->meta_flags == b->meta_flags && a->metadata_size == b->metadata_size &&
           (!a->metadata_size || !memcmp(a->metadata, b->metadata, a->metadata_size));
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
    int rc = 0;
    size_t n = 0;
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
    edits = calloc(count, sizeof(*edits));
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
        rc = correction(root, paths[i], prior.row, &fresh, err);
        if (!rc && fresh.entry.verified && !same_observation(&fresh.entry, &prior)) {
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
    if (lstat(binding, &current) || !unchanged(&original, &current)) {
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
    rc = cc_apply_corrections(file, old, edits, n, root, &original, err);
done:
    for (size_t i = 0; i < n; ++i) {
        cc_entry_clear(&edits[i].entry);
    }
    free(edits);
    if (root >= 0) {
        close(root);
    }
    cc_catalog_close(old);
    return rc;
}

int cc_catalog_correct(const char *file, const char *binding, const char *const *paths,
                       size_t count, struct cc_error *err)
{
    return cc_correct_guarded(file, binding, paths, count, NULL, -1, err);
}
