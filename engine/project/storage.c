#include "approval.h"
#include "portable.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

char *cc_canonical(const char *path)
{
    if (!path || !*path)
        return NULL;
    char *result = realpath(path, NULL);
    if (result || errno != ENOENT)
        return result;
    const char *leaf = strrchr(path, '/');
    char *parent = leaf ? strndup(path, leaf - path + 1) : strdup(".");
    char *dir = parent ? realpath(parent, NULL) : NULL;
    free(parent);
    const char *base = leaf ? leaf + 1 : path;
    if (dir && cc_valid_path(base))
        result = cc_join(dir, base);
    free(dir);
    return result;
}
/* The lock survives replacement of the actual file. Never unlink a live lock. */
static _Thread_local bool existing_guards;

static int guard_file(const char *key, struct cc_error *err)
{
    char dir[96], name[65];
    uint8_t digest[32];
    struct stat st;
    snprintf(dir, sizeof(dir), CC_PRIVATE_DIRECTORY, (unsigned long)geteuid());
    if (cc_sha256(key, strlen(key), digest) ||
        (!existing_guards && mkdir(dir, 0700) && errno != EEXIST))
        return cc_fail(err, "Cannot create lock directory");
    int root = open(dir, O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC);
    if (root < 0 || fstat(root, &st) || st.st_uid != geteuid() || (st.st_mode & 077)) {
        if (root >= 0)
            close(root);
        return cc_fail(err, "Unsafe lock directory");
    }
    cc_hex(digest, sizeof(digest), name);
    int flags = existing_guards ? O_RDONLY : O_CREAT | O_RDWR;
    int fd = openat(root, name, flags | O_CLOEXEC | O_NOFOLLOW, 0600);
    close(root);
    return fd < 0 ? cc_fail(err, "Cannot open lock for %s", key) : fd;
}

#ifdef __linux__
/* Prepare the same inodes before the media worker loses the right to create
 * files. Reopening them read-only preserves the normal lock lifetimes. */
int cc_prepare_review_guards(const struct cc_project *p, struct cc_error *err)
{
    for (size_t i = 0; i < p->count; ++i) {
        int fd = guard_file(p->sources[i].file, err);
        if (fd < 0)
            return -1;
        close(fd);
    }
    int fd = guard_file("scan priority", err);
    if (fd < 0)
        return -1;
    close(fd);
    existing_guards = true;
    cc_scratch_private();
    return 0;
}
#endif

int cc_guard(const char *key, bool exclusive, struct cc_error *err)
{
    int fd = guard_file(key, err);
    if (fd < 0 || flock(fd, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err, "Resource busy or lock unavailable: %s", key);
    }
    return fd;
}

/* Cache exactly one validated, immutable file image. Concurrent readers retain
 * their own references across replacements. Catalogs and mount evidence are
 * opened anew per request. Never retain descriptors between requests. */
struct cc_project_image {
    atomic_size_t references;
    struct stat identity;
    struct cc_project project;
};

static pthread_mutex_t image_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t image_ready = PTHREAD_COND_INITIALIZER;

static void release_image(struct cc_project_image *image)
{
    if (image && atomic_fetch_sub(&image->references, 1) == 1) {
        cc_project_close(&image->project);
        free(image);
    }
}

void cc_project_cache_clear(struct cc_project_cache *cache)
{
    if (!cache)
        return;
    pthread_mutex_lock(&image_lock);
    struct cc_project_image *old = cache->last;
    cache->last = NULL;
    cache->generation++;
    pthread_mutex_unlock(&image_lock);
    release_image(old);
}

/* A different project can publish new exclusions for a shared source.
 * The view may hide affected approvals but must never edit the retained
 * revision or another reader's facts. Rebase the sorted view as well as
 * the primary rows so both entry points see the same reconciled facts. */
int cc_private_selections(struct cc_project *p, struct cc_error *err)
{
    if (!p->image || !p->n || p->items != p->image->project.items)
        return 0;
    struct cc_selection *private = cc_scratch_grow(&p->placements, p->n, sizeof(*p->items));
    struct cc_selection **order = cc_scratch_grow(&p->destination_order, p->n, sizeof(*order));
    if (!private || !order) {
        cc_scratch_clear(&p->placements);
        cc_scratch_clear(&p->destination_order);
        return cc_fail(err, "Cannot reconcile shared approvals");
    }
    memcpy(private, p->items, p->n * sizeof(*p->items));
    for (size_t i = 0; i < p->n; i++)
        order[i] = private + (p->by_destination[i] - p->items);
    p->by_destination = order;
    p->items = private;
    return 0;
}

void cc_project_close(struct cc_project *p)
{
    if (p->image) {
        free(p->location);
        for (size_t i = 0; i < p->count; i++) {
            if (p->sources[i].saved_binding)
                free(p->sources[i].binding);
            if (p->sources[i].catalog)
                cc_catalog_close(p->sources[i].catalog);
        }
        free(p->sources);
        cc_scratch_clear(&p->placements);
        cc_scratch_clear(&p->destination_order);
        release_image(p->image);
        *p = (struct cc_project){0};
        return;
    }
    cc_project_release(p);
}

static int decode_project(int fd, const struct stat *st, struct cc_project *p, bool view,
                          struct cc_error *err)
{
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        close(fd);
        return cc_fail(err, "Cannot read project");
    }
    int bad = view ? cc_project_decode_view(f, st->st_size, p, err)
                   : cc_project_decode(f, st->st_size, p, err);
    fclose(f);
    return bad;
}

static int open_project(const char *file, struct stat *st, struct cc_error *err)
{
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0 || fstat(fd, st) || !S_ISREG(st->st_mode) || st->st_size < 32) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err, "Cannot open project: %s", file);
    }
    return fd;
}

int cc_project_read(const char *file, struct cc_project *p, struct cc_error *err)
{
    struct stat st;
    int fd = open_project(file, &st, err);
    if (fd < 0 || decode_project(fd, &st, p, false, err))
        return -1;
    p->location = realpath(file, NULL);
    return 0;
}

/* File identity is transient evidence against in-place edits or a path
 * swap. The checksum identifies the exact, previously decoded payload,
 * including layout-only edits that intentionally preserve the revision. */
static bool same_image(const struct cc_project_image *image, const struct stat *st,
                       const uint8_t digest[32])
{
    const struct stat *old = &image->identity;
    return old->st_dev == st->st_dev && old->st_ino == st->st_ino &&
           old->st_size == st->st_size && old->st_mtime == st->st_mtime &&
           old->st_ctime == st->st_ctime &&
#ifdef __APPLE__
           old->st_mtimespec.tv_nsec == st->st_mtimespec.tv_nsec &&
           old->st_ctimespec.tv_nsec == st->st_ctimespec.tv_nsec &&
#else
           old->st_mtim.tv_nsec == st->st_mtim.tv_nsec &&
           old->st_ctim.tv_nsec == st->st_ctim.tv_nsec &&
#endif
           !memcmp(digest, image->project.prior, 32);
}

static int borrow_image(const char *file, struct cc_project_image *image, struct cc_project *p,
                        struct cc_error *err)
{
    struct cc_project *frozen = &image->project;
    struct cc_source *sources = NULL;
    if (frozen->count) {
        sources = malloc(frozen->count * sizeof(*sources));
        if (!sources) {
            release_image(image);
            return cc_fail(err, "Cannot allocate source handles");
        }
        memcpy(sources, frozen->sources, frozen->count * sizeof(*sources));
    }
    *p = *frozen;
    p->placements = (struct cc_scratch){0};
    p->destination_order = (struct cc_scratch){0};
    p->key_table = (struct cc_scratch){0};
    p->decision_rows = (struct cc_scratch){0};
    p->fact_blocks = NULL;
    p->location = realpath(file, NULL);
    p->sources = sources;
    p->image = image;
    p->history = (struct cc_history){0};
    return 0;
}

static int view_image(const char *file, struct cc_project *p, struct cc_project_cache *cache,
                      struct cc_error *err)
{
    /* Only the first reader decodes a cold project. Never hold the cache
     * mutex during a full decode, a query, or cleanup of a large image. */
    struct stat st;
    int fd;
    for (;;) {
        fd = open_project(file, &st, err);
        if (fd < 0)
            return -1;
        uint8_t digest[32];
        if (cc_cancelled || pread(fd, digest, 32, st.st_size - 32) != 32) {
            close(fd);
            return cc_fail(err, "Project read interrupted");
        }
        pthread_mutex_lock(&image_lock);
        struct cc_project_image *hit = cache->last;
        if (hit && same_image(hit, &st, digest)) {
            cache->hits++;
            atomic_fetch_add(&hit->references, 1);
            pthread_mutex_unlock(&image_lock);
            close(fd);
            return borrow_image(file, hit, p, err);
        }
        if (!cache->loading)
            break;
        close(fd);
        pthread_cond_wait(&image_ready, &image_lock);
        pthread_mutex_unlock(&image_lock);
    }
    cache->loading = true;
    uint64_t generation = cache->generation;
    struct cc_project_image *old = cache->last;
    cache->last = NULL;
    pthread_mutex_unlock(&image_lock);
    release_image(old);

    struct cc_project_image *image = calloc(1, sizeof(*image));
    int rc;
    if (!image) {
        close(fd);
        rc = cc_fail(err, "Cannot allocate project image");
    } else {
        atomic_init(&image->references, 1);
        image->identity = st;
        rc = decode_project(fd, &st, &image->project, true, err);
    }
    pthread_mutex_lock(&image_lock);
    if (!rc && generation == cache->generation) {
        atomic_fetch_add(&image->references, 1);
        cache->last = image;
        cache->loads++;
    }
    cache->loading = false;
    pthread_cond_broadcast(&image_ready);
    pthread_mutex_unlock(&image_lock);
    if (rc) {
        release_image(image);
        return rc;
    }
    return borrow_image(file, image, p, err);
}

int cc_project_view(const char *file, struct cc_project *p, struct cc_error *err)
{
    struct cc_project_cache *cache = cc_active_job ? cc_active_job->project_cache : NULL;
    if (cache)
        return view_image(file, p, cache, err);
    /* One-shot CLI queries get the same streaming validation and immutable
     * ownership rules without leaving a project cached after the command. */
    struct cc_project_cache local = {0};
    int rc = view_image(file, p, &local, err);
    cc_project_cache_clear(&local);
    return rc;
}

/* A cooperating writer holds the path lock. Also reject an unexpected
 * replacement by a second, non-cooperating process during a long scan. */
static bool original_file(const char *file, const uint8_t prior[32])
{
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat st;
    uint8_t digest[32];
    bool same = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= 32 &&
                pread(fd, digest, 32, st.st_size - 32) == 32 && !memcmp(digest, prior, 32);
    close(fd);
    return same;
}

int cc_project_store(const char *file, struct cc_project *p, bool create, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot write a shared query view");
    char *tmp = NULL, *dir = strdup(file);
    if (!dir || !strrchr(dir, '/') || asprintf(&tmp, "%s.new.XXXXXX", file) < 0) {
        free(dir);
        return cc_fail(err, "Invalid project location");
    }
    strrchr(dir, '/')[1] = 0;
    int parent = open(dir, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    free(dir);
    int fd = parent < 0 ? -1 : mkstemp(tmp);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
    int rc = -1;
    if (f) {
        uint8_t digest[32];
        int bad = cc_project_encode(f, p, digest) || fflush(f) || fsync(fd) || cc_cancelled;
        if (fclose(f))
            bad = 1;
        if (!bad && !create && !original_file(file, p->prior)) {
            cc_fail(err, "Project replaced during operation. Reopen to review changes");
            bad = 1;
        }
        if (!bad && (create ? link(tmp, file) : rename(tmp, file)) == 0) {
            if (create)
                unlink(tmp);
            rc = fsync(parent) ? cc_fail(err, "Project published but durability uncertain") : 0;
            /* A first copy may persist its archive binding and then the
             * source publication observed during that same execution. */
            if (!rc && !create)
                memcpy(p->prior, digest, 32);
        }
    } else if (fd >= 0)
        close(fd);
    if (rc && !err->message[0])
        cc_fail(err, "Project write failed: %s", strerror(errno));
    if (fd >= 0)
        unlink(tmp);
    if (parent >= 0)
        close(parent);
    free(tmp);
    return rc;
}
