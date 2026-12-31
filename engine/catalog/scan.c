#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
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
    bool force, same_binding, evidence;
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

static int file_read(struct scan *s, int parent, const char *name, const struct stat *st,
                     struct cc_entry *e, struct cc_error *err)
{
    int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
#ifdef O_NOATIME
    int fd = openat(parent, name, flags | O_NOATIME);
    if (fd < 0 && (errno == EPERM || errno == EINVAL)) {
        fd = openat(parent, name, flags);
    }
#else
    int fd = openat(parent, name, flags);
#endif
    if (fd < 0) {
        return 0;
    }
    int rc = 0;
    struct stat snapshot;
    if (fstat(fd, &snapshot) || !unchanged(st, &snapshot) ||
        (flock(fd, LOCK_SH | LOCK_NB) && errno != ENOTSUP && errno != ENOSYS) ||
        attributes(fd, e)) {
        goto done;
    }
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
    if ((!reuse && cc_hash_fd(fd, &key, &read_error)) || key.size != e->key.size ||
        fstat(fd, &snapshot) || !unchanged(st, &snapshot) ||
        fstatat(parent, name, &snapshot, AT_SYMLINK_NOFOLLOW) || !unchanged(st, &snapshot)) {
        goto done;
    }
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

/* A mount path can survive disconnection. Never turn its empty fallback
 * directory or an unrelated replacement into a mass deletion. A moved
 * source needs a live matching content key. Within the same binding a
 * retained path also permits refreshing a source whose bytes all changed. */
static int root_evidence(struct scan *s, const struct cc_entry *e, struct cc_error *err)
{
    if (!s->old || s->evidence || e->kind != CC_FILE) {
        return 0;
    }
    if (e->verified && e->key.size) {
        struct cc_group g;
        int found = cc_find(s->old, &e->key, &g, err);
        if (found < 0) {
            return -1;
        }
        if (!found) {
            s->evidence = true;
            return 0;
        }
    }
    if (s->same_binding || !s->old->info.groups) {
        struct cc_entry prior;
        int found = cc_lookup(s->old, e->path, &prior, err);
        if (found < 0) {
            return -1;
        }
        s->evidence = !found && prior.kind == CC_FILE;
        cc_entry_clear(&prior);
    }
    return 0;
}

static int check_coverage(struct scan *s, struct cc_error *err)
{
    if (!s->old || s->evidence || !s->old->info.files) {
        return 0;
    }
    for (uint32_t i = 0; i < s->old->info.rows; ++i) {
        struct cc_entry e;
        if (cc_row_meta(s->old, i, &e, err)) {
            return -1;
        }
        bool retained = e.kind == CC_FILE && !cc_omitted(&s->builder->info, e.path);
        cc_entry_clear(&e);
        if (retained) {
            return cc_fail(err, "No evidence of the original source at %s. Check mount or binding",
                           s->builder->info.root);
        }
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
    e.mode = (uint32_t)st.st_mode;
    e.uid = st.st_uid;
    e.gid = st.st_gid;
    e.mtime_ns = ns(CC_MTIME(&st));
    e.atime_ns = ns(CC_ATIME(&st));
    e.ctime_ns = ns(CC_CTIME(&st));
#if defined(__linux__) && defined(STATX_BTIME)
    struct statx extra;
    if (!statx(fd, name, AT_SYMLINK_NOFOLLOW, STATX_BTIME, &extra) &&
        (extra.stx_mask & STATX_BTIME)) {
        e.btime_ns = ns((struct timespec){extra.stx_btime.tv_sec, extra.stx_btime.tv_nsec});
    }
#elif defined(__APPLE__)
    e.btime_ns = ns(st.st_birthtimespec);
#endif
    if (S_ISDIR(st.st_mode)) {
        e.kind = CC_DIR;
        if (enqueue(s, &st, e.path, (uint32_t)s->builder->info.rows, err)) {
            goto done;
        }
        int child = openat(fd, name, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (child < 0 || attributes(child, &e)) {
            if (child >= 0) {
                close(child);
            }
            cc_fail(err, "Incomplete directory observation at %s", e.path);
            goto done;
        }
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
            (expected->st_dev == parent.st_dev && expected->st_ino == parent.st_ino)) {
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

int cc_enumerate(struct cc_builder *b, struct cc_catalog *old, bool force, struct cc_error *err)
{
    bool same = old && !strcmp(b->info.root, old->info.root);
    struct scan s = {.builder = b, .old = old, .same_binding = same, .force = force || !same};
    struct stat st;
    s.root = open(b->info.root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (s.root < 0 || fstat(s.root, &st)) {
        if (s.root >= 0) {
            close(s.root);
        }
        return cc_fail(err, "Cannot open source directory %s", b->info.root);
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
    close(s.root);
    if (!rc) {
        report_scan(&s, true);
        rc = check_coverage(&s, err);
    }
    return rc;
}
