#include "ccurate/embedded.h"
#include "internal.h"
#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

#ifndef _WIN32
#include <openssl/evp.h>
#include <sys/file.h>
#ifdef __linux__
#include <linux/posix_acl.h>
#include <linux/posix_acl_xattr.h>
#endif
#if defined(__linux__) || defined(__APPLE__)
#include <sys/xattr.h>
#endif

int cc_sync(int fd)
{
    if (fsync(fd)) {
        return -1;
    }
#if defined(__APPLE__) && defined(F_FULLFSYNC)
    struct stat st;
    if (fstat(fd, &st) || (S_ISREG(st.st_mode) && fcntl(fd, F_FULLFSYNC) < 0)) {
        return -1;
    }
#endif
    return 0;
}

/* Device and inode are ephemeral race checks only. They are never serialized. */
static bool same_stat(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

bool cc_same_object(int a, int b)
{
    struct stat x, y;
    return fstat(a, &x) == 0 && fstat(b, &y) == 0 && same_stat(&x, &y);
}

#ifdef __APPLE__
#define CC_MTIME st_mtimespec
#define CC_CTIME st_ctimespec
#else
#define CC_MTIME st_mtim
#define CC_CTIME st_ctim
#endif

bool cc_unchanged(const struct stat *a, const struct stat *b)
{
    return same_stat(a, b) && a->st_size == b->st_size &&
           a->CC_MTIME.tv_sec == b->CC_MTIME.tv_sec && a->CC_MTIME.tv_nsec == b->CC_MTIME.tv_nsec &&
           a->CC_CTIME.tv_sec == b->CC_CTIME.tv_sec && a->CC_CTIME.tv_nsec == b->CC_CTIME.tv_nsec;
}

bool cc_bound(int root, const char *path)
{
    int fd = open(path, CC_DIR_FLAGS);
    if (fd < 0) {
        return false;
    }
    bool ok = cc_same_object(root, fd);
    close(fd);
    return ok;
}

static bool under(const char *base, const char *candidate)
{
    size_t n = strlen(base);
    return (n == 1 && base[0] == '/') ||
           (!strncmp(base, candidate, n) && (candidate[n] == '/' || !candidate[n]));
}

bool cc_overlap(const char *a, const char *b)
{
    if (!a || !b || !*a || !*b) {
        return false;
    }
    char *pa = realpath(a, NULL);
    char *pb = realpath(b, NULL);
    if (!pa && *a == '/') {
        pa = strdup(a);
    }
    if (!pb && *b == '/') {
        pb = strdup(b);
    }
    bool overlap = !pa || !pb || under(pa, pb) || under(pb, pa);
    free(pa);
    free(pb);
    return overlap;
}

/* Restore preview predicts group ownership from the closest existing
 * parent. Darwin propagates the directory group to newly created children,
 * including intermediate directories. Actual metadata is still verified. */
static int creation_group(int fd, gid_t *group)
{
    if (!group) {
        return 0;
    }
    struct stat st;
    if (fstat(fd, &st))
        return -1;
#ifdef __APPLE__
    *group = st.st_gid;
#else
    *group = st.st_mode & S_ISGID ? st.st_gid : getegid();
#endif
    return 0;
}

/* Existing directories may cross mounts. Once traversal stops, all names
 * still to create inherit the nearest existing parent's byte limit. */
static int check_names(int fd, const char *path, const char *cursor, struct cc_error *err)
{
    long limit = fpathconf(fd, _PC_NAME_MAX);
    if (limit < 0)
        return cc_fail(err, "Destination name limit unknown at byte %zu. Check the target filesystem",
                       (size_t)(cursor - path));
    while (*cursor) {
        size_t length = strcspn(cursor, "/");
        if (length > (size_t)limit)
            return cc_fail(err, "Component at byte %zu uses %zu bytes, destination limit %ld. "
                                "Shorten this name or choose another target and recheck",
                           (size_t)(cursor - path), length, limit);
        cursor += length;
        if (*cursor)
            ++cursor;
    }
    return 0;
}

/* Return 1 when no parent exists. Never follow a symlink component. */
static int walk_parent(int root, const char *rel, bool create, struct cc_parent *parent,
                       gid_t *group, struct cc_error *names, bool keep_ancestor)
{
    parent->fd = -1;
    if (!cc_valid_path(rel)) {
        errno = EINVAL;
        return -1;
    }
    int fd = openat(root, ".", CC_DIR_FLAGS);
    if (fd < 0) {
        return -1;
    }
    const char *cursor = rel, *slash;
    while ((slash = strchr(cursor, '/'))) {
        char *name = strndup(cursor, (size_t)(slash - cursor));
        if (!name) {
            close(fd);
            return -1;
        }
        int next = openat(fd, name, CC_DIR_FLAGS);
        if (next < 0 && errno == ENOENT && create) {
            if (mkdirat(fd, name, 0700) == 0 && cc_sync(fd) == 0) {
                next = openat(fd, name, CC_DIR_FLAGS);
            }
        }
        int saved = errno;
        free(name);
        if (next < 0 && names && (saved == ENOENT || saved == ENAMETOOLONG) &&
            check_names(fd, rel, cursor, names)) {
            close(fd);
            return -1;
        }
        if (next < 0 && !create && saved == ENOENT && group &&
            (creation_group(fd, group) || faccessat(fd, ".", W_OK | X_OK, 0))) {
            close(fd);
            return -1;
        }
        if (next < 0 && !create && saved == ENOENT && keep_ancestor) {
            parent->fd = fd;
            parent->leaf = NULL;
            return 1;
        }
        close(fd);
        if (next < 0) {
            errno = saved;
            return !create && saved == ENOENT ? 1 : -1;
        }
        fd = next;
        cursor = slash + 1;
    }
    if ((names && check_names(fd, rel, cursor, names)) || creation_group(fd, group)) {
        close(fd);
        return -1;
    }
    parent->fd = fd;
    parent->leaf = cursor;
    return 0;
}

int cc_walk_parent(int root, const char *rel, bool create, struct cc_parent *parent)
{
    return walk_parent(root, rel, create, parent, NULL, NULL, false);
}

int cc_restore_parent(int root, const char *rel, struct cc_parent *parent, gid_t *group,
                      struct cc_error *names)
{
    return walk_parent(root, rel, false, parent, group, names, false);
}

int cc_target_parent(int root, const char *rel, struct cc_parent *parent, gid_t *group,
                     struct cc_error *names)
{
    return walk_parent(root, rel, false, parent, group, names, true);
}

int cc_open_read(int parent, const char *name)
{
#ifdef O_NOATIME
    int fd = openat(parent, name, CC_READ_FLAGS | O_NOATIME);
    if (fd >= 0 || (errno != EPERM && errno != EINVAL && errno != EOPNOTSUPP))
        return fd;
#endif
    return openat(parent, name, CC_READ_FLAGS);
}

int cc_open_input(int root, const char *rel)
{
    struct cc_parent parent;
    if (cc_walk_parent(root, rel, false, &parent)) {
        return -1;
    }
    int fd = cc_open_read(parent.fd, parent.leaf);
    int saved = errno;
    close(parent.fd);
    errno = saved;
    return fd;
}

/* Match catalog reads. A busy donor is unavailable, never evidence of a
 * content change. Filesystems without advisory locks still require stable
 * before/after observations and a complete digest. The owner closes fd. */
static bool can_read_file(int fd)
{
    return cc_read_guard(fd);
}

static int verify_locked(int fd, const struct cc_entry *e, struct cc_error *err)
{
    struct stat a, b;
    struct cc_key actual;
    if (fstat(fd, &a)) {
        return cc_fail(err, "Cannot inspect the output");
    }
    if (e->kind == CC_DIR) {
        return S_ISDIR(a.st_mode) ? 0 : cc_fail(err, "Expected a directory");
    }
    if (!S_ISREG(a.st_mode) || (uint64_t)a.st_size != e->key.size || lseek(fd, 0, SEEK_SET) < 0 ||
        cc_hash_fd(fd, &actual, err) || fstat(fd, &b) || !cc_unchanged(&a, &b) ||
        cc_key_cmp(&actual, &e->key)) {
        return cc_fail(err, "Output does not match the approved full SHA-512 and length");
    }
    return 0;
}

int cc_verify_fd(int fd, const struct cc_entry *e, struct cc_error *err)
{
    if (e->kind == CC_FILE && !can_read_file(fd))
        return cc_fail(err, "The file is busy or inaccessible");
    return verify_locked(fd, e, err);
}

int cc_verify_path(int root, const char *path, const struct cc_entry *e, bool metadata,
                   struct cc_error *err)
{
    enum cc_check_reason reason;
    return cc_verify_observation(root, path, e, metadata, &reason, err);
}

int cc_verify_observation(int root, const char *path, const struct cc_entry *e, bool metadata,
                          enum cc_check_reason *reason, struct cc_error *err)
{
    *reason = CC_CHECK_ACCESS;
    int fd = cc_open_input(root, path);
    if (fd < 0) {
        return cc_fail(err, "Output missing or inaccessible: %s", path);
    }
    /* A restore may select an alternate origin whose metadata differs from
     * the output. An audit checks bytes and metadata on one stable handle. */
    struct stat before, after;
    if (fstat(fd, &before) || (e->kind == CC_FILE && !can_read_file(fd))) {
        close(fd);
        return cc_fail(err, "Cannot inspect a busy or inaccessible output: %s", path);
    }
    *reason = CC_CHECK_BYTES;
    int rc = verify_locked(fd, e, err);
    if (!rc) {
        *reason = CC_CHECK_METADATA;
        if (metadata) {
            rc = cc_metadata(fd, e, false, err);
        }
        /* Even a metadata discrepancy can establish a stable payload read.
         * Losing this identity check must invalidate both observations. */
        int now = cc_open_input(root, path);
        if (now < 0 || fstat(now, &after) || !cc_unchanged(&before, &after)) {
            *reason = CC_CHECK_UNSTABLE;
            rc = cc_fail(err, "Output replaced during verification: %s", path);
        } else if (!rc) {
            *reason = CC_CHECK_OK;
        }
        if (now >= 0) {
            close(now);
        }
    }
    close(fd);
    return rc;
}

/* Only portable user attributes are replayed across operating systems.
 * Platform annotations remain in the catalog and in the origin report. */
static bool recorded_only(const uint8_t *name, size_t n)
{
    if (n == sizeof("windows.file_attributes") - 1 &&
        !memcmp(name, "windows.file_attributes", n)) {
        return true;
    }
    if (cc_alternate_stream(name, n))
        return true;
#ifndef __APPLE__
    if (n > 10 && !memcmp(name, "com.apple.", 10))
        return true;
#endif
    return (n == 16 && !memcmp(name, "security.selinux", 16)) ||
           (n == 14 && !memcmp(name, "user.DOSATTRIB", 14));
}

/* Call after validating the attribute list. */
bool cc_log_only(const struct cc_entry *e)
{
    size_t n = cc_attribute_size(e);
    const uint8_t *p = e->metadata;
    while (n) {
        size_t name = le32(p), size = le32(p + 4);
        if (recorded_only(p + 8, name))
            return true;
        n -= 8 + name + size;
        p += 8 + name + size;
    }
    return false;
}

bool cc_applied_attributes(const struct cc_entry *e)
{
    size_t at = 0;
    struct cc_field field;
    while (cc_next_attribute(e, &at, &field)) {
        if (!recorded_only(field.name, field.name_size))
            return true;
    }
    return false;
}

static bool acl_name(const uint8_t *name, size_t n)
{
    static const char access_name[] = "system.posix_acl_access";
    static const char default_name[] = "system.posix_acl_default";
    return (n == sizeof(access_name) - 1 && !memcmp(name, access_name, n)) ||
           (n == sizeof(default_name) - 1 && !memcmp(name, default_name, n));
}

#ifdef __linux__
/* Replay only native POSIX ACLs with the approved numeric ownership and
 * matching access mode. The kernel checks the full ACL, including IDs.
 * A default ACL describes future children, not the directory's own mode. */
static bool approved_acl(const struct cc_entry *e, const uint8_t *name, size_t n, size_t size)
{
    const uint8_t *data = name + n;
    if ((e->meta_flags & CC_META_LOCAL_OWNER) || size < 28 || (size - 4) % 8 ||
        le32(data) != POSIX_ACL_XATTR_VERSION) {
        return false;
    }
    bool defaults = n == sizeof("system.posix_acl_default") - 1;
    if (defaults && e->kind != CC_DIR) {
        return false;
    }
    unsigned owner = 8, group = 8, mask = 8, other = 8;
    for (size_t i = 4; i < size; i += 8) {
        unsigned entry = le32(data + i);
        unsigned perm = entry >> 16;
        if (perm > 7) {
            return false;
        }
        switch (entry & 65535) {
        case ACL_USER_OBJ:
            owner = perm;
            break;
        case ACL_GROUP_OBJ:
            group = perm;
            break;
        case ACL_MASK:
            mask = perm;
            break;
        case ACL_OTHER:
            other = perm;
            break;
        case ACL_USER:
        case ACL_GROUP:
            break;
        default:
            return false;
        }
    }
    return owner <= 7 && group <= 7 && other <= 7 &&
           (defaults || (owner == ((e->mode >> 6) & 7) &&
                         (mask <= 7 ? mask : group) == ((e->mode >> 3) & 7) &&
                         other == (e->mode & 7)));
}
#endif

static bool supported(const struct cc_entry *e, const uint8_t *name, size_t n, size_t size)
{
#ifdef __linux__
    if (acl_name(name, n)) {
        return approved_acl(e, name, n, size);
    }
#else
    (void)e;
    (void)size;
#endif
#if defined(__linux__) || defined(__APPLE__)
    if (n > 5 && !memcmp(name, "user.", 5)) {
        return true;
    }
#endif
#ifdef __APPLE__
    static const char *const keys[] = {"com.apple.FinderInfo",   "com.apple.ResourceFork",
                                       "com.apple.quarantine",   "com.apple.lastuseddate#PS",
                                       "com.apple.TextEncoding", "com.apple.provenance"};
    if (n > 19 && !memcmp(name, "com.apple.metadata:", 19)) {
        return true;
    }
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
        if (n == strlen(keys[i]) && !memcmp(name, keys[i], n)) {
            return true;
        }
    }
#endif
    (void)name;
    (void)n;
    return false;
}

bool cc_metadata_supported(const struct cc_entry *e)
{
    if (!cc_metadata_valid(e) || e->meta_flags & CC_META_PARTIAL || e->mode & 07000 ||
        (!(e->meta_flags & CC_META_LOCAL_OWNER) && e->uid != geteuid())) {
        return false;
    }
    const uint8_t *p = e->metadata;
    size_t n = cc_attribute_size(e);
    while (n) {
        size_t name = le32(p), size = le32(p + 4);
        if (!recorded_only(p + 8, name) && !supported(e, p + 8, name, size)) {
            return false;
        }
        n -= 8 + name + size;
        p += 8 + name + size;
    }
    return true;
}

static struct timespec timestamp(int64_t ns)
{
    struct timespec t = {ns / 1000000000, ns % 1000000000};
    if (t.tv_nsec < 0) {
        t.tv_sec--;
        t.tv_nsec += 1000000000;
    }
    return t;
}

/* Looking up each approved attribute detects loss or modification. Enumerate
 * the live user namespace too, so added portable attributes cannot slip
 * through an audit or authorize reuse of an unrelated pre-existing file. */
static bool portable_names_match(int fd, const struct cc_entry *e)
{
#if defined(__linux__) || defined(__APPLE__)
#ifdef __APPLE__
#define list_attrs(buf, size) flistxattr(fd, buf, size, 0)
#else
#define list_attrs(buf, size) flistxattr(fd, buf, size)
#endif
    ssize_t n = list_attrs(NULL, 0);
    if (n <= 0)
        return !n || errno == ENOSYS || errno == ENOTSUP;
    char *keys = malloc((size_t)n);
    bool ok = keys && list_attrs(keys, (size_t)n) == n;
#undef list_attrs
    for (size_t i = 0; ok && i < (size_t)n;) {
        const char *key = keys + i;
        size_t len = strnlen(key, n - i);
        if (len == n - i) {
            ok = false;
            break;
        }
        i += len + 1;
        bool user = len > 5 && !memcmp(key, "user.", 5);
        if ((!user && !acl_name((const uint8_t *)key, len)) ||
            recorded_only((const uint8_t *)key, len)) {
            continue;
        }
        ok = false;
        for (size_t j = 0; j < cc_attribute_size(e);) {
            const uint8_t *p = e->metadata + j;
            size_t name = le32(p);
            if (name == len && !memcmp(key, p + 8, len)) {
                ok = true;
                break;
            }
            j += 8 + name + le32(p + 4);
        }
    }
    free(keys);
    return ok;
#else
    (void)fd;
    (void)e;
    return true;
#endif
}

/* A managed removal, recovery or recopy changes the containing directory
 * timestamp. Restore only the recorded modification time on the same parent. */
int cc_parent_time(struct cc_book *book, int parent, const char *path, struct cc_error *err)
{
    const char *slash = strrchr(path, '/');
    if (!slash) {
        return 0;
    }
    size_t n = slash - path;
    for (size_t i = 0; i < book->count; ++i) {
        const struct cc_operation *op = book->ops + i;
        const struct cc_entry *record = &op->item.origins->entry;
        if (op->state != CC_COMPLETE || record->kind != CC_DIR ||
            (record->meta_flags & CC_META_NEW_FOLDER) || strlen(op->item.dest) != n ||
            memcmp(op->item.dest, path, n)) {
            continue;
        }
        struct timespec t[2] = {{.tv_nsec = UTIME_OMIT}, timestamp(record->mtime_ns)};
        if (!cc_under_parent(book->root, path, parent) || futimens(parent, t) ||
            cc_sync(parent) || cc_metadata(parent, record, false, err)) {
            return cc_fail(err, "Check recorded directory metadata for %s", op->item.dest);
        }
        break;
    }
    return 0;
}

static int extended_metadata(int fd, const struct cc_entry *e, bool apply, bool *has_acl,
                             struct cc_error *err)
{
    const uint8_t *p = e->metadata;
    size_t n = cc_attribute_size(e);
    while (n) {
        size_t name = le32(p), size = le32(p + 4);
        bool match = recorded_only(p + 8, name);
        *has_acl |= acl_name(p + 8, name);
#if defined(__linux__) || defined(__APPLE__)
        if (!match && supported(e, p + 8, name, size)) {
            char *key = strndup((const char *)p + 8, name);
            void *data = malloc(size ? size : 1);
#ifdef __APPLE__
            if (key && data && (!apply || fsetxattr(fd, key, p + 8 + name, size, 0, 0) == 0)) {
                ssize_t got = fgetxattr(fd, key, data, size, 0, 0);
#else
            if (key && data && (!apply || fsetxattr(fd, key, p + 8 + name, size, 0) == 0)) {
                ssize_t got = fgetxattr(fd, key, data, size);
#endif
                match = got >= 0 && (size_t)got == size && !memcmp(data, p + 8 + name, size);
            }
            free(key);
            free(data);
        }
#endif
        if (!match) {
            return cc_fail(err, "Extended metadata needs review: %s", e->path);
        }
        n -= 8 + name + size;
        p += 8 + name + size;
    }
    if (!portable_names_match(fd, e))
        return cc_fail(err, "Unexpected or unreadable attributes or ACL: %s", e->path);
    return 0;
}

int cc_metadata(int fd, const struct cc_entry *e, bool apply, struct cc_error *err)
{
    struct stat s;
    struct timespec t[2] = {timestamp(e->atime_ns), timestamp(e->mtime_ns)};
    bool local = e->meta_flags & CC_META_LOCAL_OWNER;
    if (fstat(fd, &s) || (e->mode & 07000) || (e->meta_flags & CC_META_PARTIAL) ||
        (local ? s.st_uid != geteuid() : s.st_uid != e->uid || s.st_gid != e->gid)) {
        return cc_fail(err, "Ownership or privileged mode needs explicit resolution: %s", e->path);
    }
    if (!cc_metadata_valid(e)) {
        return cc_fail(err, "Invalid extended metadata for %s", e->path);
    }
    bool has_acl = false;
    if (extended_metadata(fd, e, apply, &has_acl, err)) {
        return -1;
    }
    bool keep_time = !(e->meta_flags & CC_META_NEW_FOLDER);
    if ((apply && (fchmod(fd, e->mode & 0777) || (keep_time && futimens(fd, t)))) ||
        fstat(fd, &s) || (s.st_mode & 07777) != (e->mode & 07777) ||
        (keep_time && (s.CC_MTIME.tv_sec != t[1].tv_sec || s.CC_MTIME.tv_nsec != t[1].tv_nsec))) {
        return cc_fail(err, "Mode or modification time does not match: %s", e->path);
    }
    /* chmod can change ACL masks. Recheck the approved bytes afterwards. */
    if (apply && has_acl) {
        return extended_metadata(fd, e, false, &has_acl, err);
    }
    return 0;
}

/* A source failure permits another donor. A staging write failure does not. */
int cc_stream(int src, int dst, const struct cc_entry *e, bool *changed, struct cc_error *err)
{
    struct stat before, after;
    *changed = false;
    if (!can_read_file(src) || fstat(src, &before)) {
        return 2;
    }
    if (!S_ISREG(before.st_mode) || (uint64_t)before.st_size != e->key.size) {
        *changed = true;
        return 2;
    }
    uint8_t buf[65536], digest[64];
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    int rc = -1;
    unsigned int length = 0;
    uint64_t total = 0;
    int source_error = 0;
    if (!ctx || !EVP_DigestInit_ex(ctx, EVP_sha512(), NULL)) {
        goto done;
    }
    for (;;) {
        if (cc_cancelled) {
            break;
        }
        ssize_t got = read(src, buf, sizeof(buf));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            source_error = errno;
            rc = 2;
            break;
        }
        if (!got) {
            if (!EVP_DigestFinal_ex(ctx, digest, &length) || length != 64) {
                break;
            }
            if (fstat(src, &after)) {
                source_error = errno;
                rc = 2;
            } else if (!cc_unchanged(&before, &after) || total != e->key.size ||
                       memcmp(digest, e->key.sha512, 64)) {
                *changed = true;
                rc = 2;
            } else {
                /* The content is still an authorized donor. Ask the catalog
                 * owner to refresh current facts without changing the frozen
                 * output metadata. Reads alone may update the access time. */
                struct timespec mtime = timestamp(e->mtime_ns);
                struct timespec ctime = timestamp(e->ctime_ns);
                *changed = (before.st_mode & 07777) != (e->mode & 07777) ||
                           before.st_uid != e->uid || before.st_gid != e->gid ||
                           before.CC_MTIME.tv_sec != mtime.tv_sec ||
                           before.CC_MTIME.tv_nsec != mtime.tv_nsec ||
                           before.CC_CTIME.tv_sec != ctime.tv_sec ||
                           before.CC_CTIME.tv_nsec != ctime.tv_nsec;
                rc = 0;
            }
            break;
        }
        if ((uint64_t)got > e->key.size - total) {
            *changed = true;
            rc = 2;
            break;
        }
        total += (uint64_t)got;
        if (!EVP_DigestUpdate(ctx, buf, (size_t)got)) {
            break;
        }
        for (size_t off = 0; off < (size_t)got;) {
            ssize_t n = write(dst, buf + off, (size_t)got - off);
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                goto done;
            }
            off += (size_t)n;
        }
    }
done:
    EVP_MD_CTX_free(ctx);
    if (source_error)
        errno = source_error;
    if (rc < 0) {
        return cc_fail(err, cc_cancelled ? "Copy interrupted" : "Cannot hash or stage output");
    }
    return rc;
}
#endif
