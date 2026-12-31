#include "catalog_move.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Keep both names until the destination and the project's new link are
 * durable. A crash can leave an extra complete catalog for Locate. It must
 * never leave an intermediate project pointing at a half-written copy. */
static int parent_folder(const char *file)
{
    const char *leaf = strrchr(file, '/');
    if (!leaf || !leaf[1])
        return -1;
    char *dir = strndup(file, leaf - file + 1);
    int fd = dir ? open(dir, O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW) : -1;
    free(dir);
    return fd;
}

static bool still_here(int dir, const char *leaf, const struct stat *expected)
{
    struct stat now;
    return !fstatat(dir, leaf, &now, AT_SYMLINK_NOFOLLOW) && S_ISREG(now.st_mode) &&
           now.st_ino == expected->st_ino && now.st_dev == expected->st_dev &&
           now.st_size == expected->st_size;
}

static int stage(int source, int destination, const char *leaf, off_t size, struct cc_error *err)
{
    char token[37];
    if (cc_uuid(token, err))
        return -1;
    char name[64];
    snprintf(name, sizeof(name), ".ccurate-catalog-%s", token);
    int fd = openat(destination, name, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return cc_fail(err, "Cannot stage catalog: %s", strerror(errno));
    unsigned char buffer[65536];
    off_t copied = 0;
    while (copied < size && !cc_cancelled) {
        ssize_t got = read(source, buffer, sizeof(buffer));
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0 || got > size - copied)
            break;
        ssize_t sent = 0;
        while (sent < got) {
            ssize_t n = write(fd, buffer + sent, (size_t)(got - sent));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            sent += n;
        }
        if (sent != got)
            break;
        off_t prior = copied;
        copied += sent;
        if ((prior >> 24) != (copied >> 24) || copied == size)
            cc_progress("Moving catalog    %" PRIu64 " / %" PRIu64 " bytes\n",
                        (uint64_t)copied, (uint64_t)size);
    }
    bool ready = copied == size && !cc_cancelled && !fsync(fd);
    if (close(fd))
        ready = false;
    if (!ready || cc_cancelled || cc_move_new(destination, name, destination, leaf)) {
        int failure = errno;
        unlinkat(destination, name, 0);
        return cc_fail(err, "Catalog move stopped. Original retained. %s",
                       cc_cancelled ? "Cancelled" : ready ? strerror(failure) : "Copy incomplete");
    }
    return 0;
}

static int relocate(struct cc_project *p, const char *project, struct cc_source *s,
                    char **target, int from, int to, struct cc_error *err)
{
    const char *original = strrchr(s->file, '/') + 1;
    const char *leaf = strrchr(*target, '/') + 1;
    struct stat before, after;
    if (from < 0 || to < 0 || fstatat(from, original, &before, AT_SYMLINK_NOFOLLOW) ||
        !S_ISREG(before.st_mode) || !fstatat(to, leaf, &after, AT_SYMLINK_NOFOLLOW) ||
        errno != ENOENT)
        return cc_fail(err, "Choose an unused catalog name in an existing folder");
    if (cc_catalog_verify(s->catalog, err) || cc_cancelled)
        return -1;
    if (linkat(from, original, to, leaf, 0)) {
        if (errno == EEXIST)
            return cc_fail(err, "Catalog destination already exists");
        int fd = openat(from, original, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
            return cc_fail(err, "Cannot open the original catalog");
        int rc = stage(fd, to, leaf, before.st_size, err);
        close(fd);
        if (rc)
            return rc;
    }
    struct cc_catalog *new_file = NULL;
    bool valid = !fsync(to) && !fstatat(to, leaf, &after, AT_SYMLINK_NOFOLLOW) &&
                 after.st_size == before.st_size && !cc_catalog_open(*target, &new_file, err) &&
                 !strcmp(cc_catalog_info(new_file)->uuid, s->uuid) &&
                 !strcmp(cc_catalog_info(new_file)->token, s->info->token) &&
                 !cc_catalog_verify(new_file, err);
    cc_catalog_close(new_file);
    if (!valid || !still_here(from, original, &before) || !still_here(to, leaf, &after) ||
        cc_cancelled)
        return cc_fail(err, "Catalog move interrupted. Check both names before retrying");
    char *old = s->file;
    s->file = *target;
    *target = old;
    if (cc_uuid(p->revision, err) || cc_project_store(project, p, false, err))
        return cc_fail(err, "Project update uncertain. Both catalog names retained. Reopen to review");
    if (!still_here(to, leaf, &after) || !still_here(from, original, &before) ||
        unlinkat(from, original, 0) || fsync(from))
        return cc_fail(err, "New link saved. Check the original location before removing any extra copy");
    return 0;
}

/* Neither archive payload space nor its private control tree is a
 * destination for an independent source catalog. */
static bool archive_location(char *path)
{
    bool occupied = false;
    for (char *at = path + 1; (at = strchr(at, '/')); ++at) {
        *at = 0;
        char *control = cc_join(path, ".ccurate");
        *at = '/';
        struct stat st;
        occupied = !control || !lstat(control, &st) || errno != ENOENT;
        free(control);
        if (occupied) {
            break;
        }
    }
    return occupied;
}

int cc_move_catalog(struct cc_project *p, const char *project, struct cc_source *s,
                    const char *destination, struct cc_error *err)
{
    struct stat st;
    if (!s->catalog || !lstat(destination, &st) || errno != ENOENT)
        return cc_fail(err, "Locate the catalog and choose a new, unused destination");
    char *target = cc_canonical(destination);
    if (!target)
        return cc_fail(err, "Choose a catalog file in an existing folder");
    if (archive_location(target)) {
        free(target);
        return cc_fail(err, "Keep catalog files outside physical archive roots");
    }
    for (size_t i = 0; i < p->count; ++i) {
        const struct cc_source *other = p->sources + i;
        const char *root = other->info ? other->info->root : NULL;
        if (cc_under(other->binding, target) || cc_under(root, target) ||
            cc_under(other->binding, s->file) || cc_under(root, s->file) ||
            !strcmp(other->file, target)) {
            free(target);
            return cc_fail(err, "Keep catalog files outside source roots and existing links");
        }
    }
    int lock = cc_guard(target, true, err);
    int rc = -1;
    if (lock >= 0) {
        int from = parent_folder(s->file), to = parent_folder(target);
        rc = relocate(p, project, s, &target, from, to, err);
        if (to >= 0)
            close(to);
        if (from >= 0)
            close(from);
        close(lock);
    }
    free(target);
    return rc;
}
