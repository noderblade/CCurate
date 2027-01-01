#include "discovery.h"
#include "ccurate/root.h"
#include "private.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

/* Look ahead only below the first listing already owned by the scanner.
 * Keep one open stream per level, no index of paths. Failure drops the
 * denominator. The ordinary scan still observes every entry independently. */
struct branch {
    struct branch *parent;
    DIR *dir;
    char *path;
    struct stat before;
};

static struct branch *leave(struct branch *b)
{
    struct branch *parent = b->parent;
    closedir(b->dir);
    free(b->path);
    free(b);
    return parent;
}

static struct branch *enter(int fd, const char *name, struct branch *parent, char *path)
{
    int child = openat(fd, name, O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (child < 0)
        return NULL;
    struct branch *b = calloc(1, sizeof(*b));
    if (!b || fstat(child, &b->before))
        goto fail;
    for (struct branch *p = parent; p; p = p->parent)
        if (b->before.st_dev == p->before.st_dev && b->before.st_ino == p->before.st_ino)
            goto fail;
    b->dir = fdopendir(child);
    if (!b->dir)
        goto fail;
    b->parent = parent;
    b->path = path;
    return b;
fail:
    close(child);
    free(b);
    return NULL;
}

/* Sizes are a progress hint only. On Linux ask for cached metadata when
 * available, so distant mounts need not refresh each inode for the meter. */
static int classify(struct cc_discovery *count, int fd, const struct dirent *entry)
{
    bool regular = false;
#ifdef DT_UNKNOWN
    regular = entry->d_type == DT_REG;
    if (!regular && entry->d_type != DT_UNKNOWN)
        return entry->d_type == DT_DIR ? CC_DIR : CC_SPECIAL;
    if (regular && count->size_failed)
        return CC_FILE;
#endif
    uint64_t size;
#if defined(__linux__) && defined(STATX_SIZE) && defined(AT_STATX_DONT_SYNC)
    struct statx cached;
    unsigned fields = STATX_TYPE | STATX_SIZE;
    if (!statx(fd, entry->d_name, AT_SYMLINK_NOFOLLOW | AT_STATX_DONT_SYNC, fields, &cached) &&
        (cached.stx_mask & fields) == fields) {
        if (!S_ISREG(cached.stx_mode))
            return S_ISDIR(cached.stx_mode) ? CC_DIR : CC_SPECIAL;
        size = cached.stx_size;
    } else
#endif
    {
        struct stat st;
        if (fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) || st.st_size < 0) {
            count->size_failed = true;
            return regular ? CC_FILE : -1;
        }
        if (!S_ISREG(st.st_mode))
            return S_ISDIR(st.st_mode) ? CC_DIR : CC_SPECIAL;
        size = (uint64_t)st.st_size;
    }
    if (size > UINT64_MAX - count->bytes)
        count->size_failed = true;
    else
        count->bytes += size;
    return CC_FILE;
}

void cc_discover_item(struct cc_discovery *count, const struct cc_info *info, int fd,
                      const char *prefix, const struct dirent *item,
                      void (*progress)(void *, const char *), void *context)
{
    struct branch *branch = NULL;
    while (!cc_cancelled && (branch || item)) {
        if (branch) {
            errno = 0;
            item = readdir(branch->dir);
            if (!item) {
                struct stat after;
                if (errno || fstat(dirfd(branch->dir), &after) ||
                    !cc_stat_unchanged(&branch->before, &after))
                    break;
                branch = leave(branch);
                continue;
            }
            if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
                continue;
            fd = dirfd(branch->dir);
            prefix = branch->path;
        }
        const char *name = item->d_name;
        char *path = NULL;
        /* Even a stat of an excluded name is unnecessary on filesystems
         * which don't expose entry types through readdir. */
        if (info->n_exclude) {
            path = cc_join(prefix, name);
            if (!path)
                break;
            if (cc_omitted(info, path)) {
                free(path);
                item = NULL;
                continue;
            }
        }
        int kind = classify(count, fd, item);
        if (kind < 0) {
            free(path);
            break;
        }
        bool sample = (++count->names % 256 == 0);
        if (!path && (sample || kind == CC_DIR)) {
            path = cc_join(prefix, name);
            if (!path)
                break;
        }
        if (kind == CC_FILE)
            ++count->files;
        if (sample)
            progress(context, path);
        if (kind == CC_DIR) {
            struct branch *child = enter(fd, name, branch, path);
            if (!child) {
                free(path);
                break;
            }
            branch = child;
        } else {
            free(path);
        }
        item = NULL;
    }
    if (item || branch)
        count->failed = true;
    while (branch)
        branch = leave(branch);
}
