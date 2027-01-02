#include "ccurate/project.h"
#include "internal.h"
#include "maintenance_internal.h"
#include "move_note.h"
#include <sys/statvfs.h>

/* A folder review is meaningful only on the same live root and parent.
 * Include the operation name so a token from another action cannot match. */
static int folder_token(const struct cc_project *p, const struct cc_book *book, const char *path,
                        int parent, char token[65], struct cc_error *err)
{
    struct stat root, containing;
    if (fstat(book->root, &root) || fstat(parent, &containing) ||
        root.st_dev != containing.st_dev) {
        return cc_fail(err, "Select a parent folder on this archive");
    }
#ifdef __APPLE__
    struct timespec changed = containing.st_ctimespec;
#else
    struct timespec changed = containing.st_ctim;
#endif
    uint64_t ids[] = {root.st_dev,       root.st_ino,    containing.st_dev,
                      containing.st_ino, changed.tv_sec, changed.tv_nsec};
    uint8_t input[7][32], result[32];
    if (cc_book_review(book, input[0], err))
        return -1;
    if (cc_sha256("archive-folder", 14, input[1]) || cc_sha256(ids, sizeof(ids), input[2]) ||
        cc_sha256(book->uuid, strlen(book->uuid), input[3]) ||
        cc_sha256(p->snapshot, strlen(p->snapshot), input[4]) ||
        cc_sha256(book->path, strlen(book->path), input[5]) ||
        cc_sha256(path, strlen(path), input[6]) || cc_sha256(input, sizeof(input), result)) {
        return cc_fail(err, "Cannot identify archive folder review");
    }
    cc_hex(result, sizeof(result), token);
    return 0;
}

static int check_folder(struct cc_book *book, const struct cc_placement *item,
                        const struct cc_parent *parent, size_t *id, struct cc_error *err)
{
    const char *path = item->dest;
    const struct cc_entry *recorded = NULL;
    const char *slash = strrchr(path, '/');
    *id = SIZE_MAX;
    for (size_t i = 0; i < book->count; ++i) {
        const struct cc_operation *op = book->ops + i;
        if (cc_cancelled) {
            return cc_fail(err, "Archive folder review cancelled");
        }
        if (!strcmp(op->item.dest, path) && !op->item.count && op->state != CC_COMPLETE) {
            *id = i;
        } else if (cc_under(path, op->item.dest) ||
                   (cc_under(op->item.dest, path) &&
                    (op->state != CC_COMPLETE || op->item.origins->entry.kind != CC_DIR))) {
            return cc_fail(err, "A recorded archive path conflicts with this folder");
        } else if (slash && strlen(op->item.dest) == (size_t)(slash - path) &&
                   !memcmp(path, op->item.dest, (size_t)(slash - path))) {
            recorded = &op->item.origins->entry;
        }
    }
    struct stat st;
    if (!fstatat(parent->fd, parent->leaf, &st, AT_SYMLINK_NOFOLLOW)) {
        int fd = openat(parent->fd, parent->leaf, CC_DIR_FLAGS);
        bool ours = fd >= 0 && *id != SIZE_MAX && cc_pending_directory(fd, book->ops + *id);
        if (fd >= 0) {
            close(fd);
        }
        if (!ours) {
            return cc_fail(err, "Choose an unused archive folder name");
        }
    } else if (errno != ENOENT) {
        return cc_fail(err, "Cannot check the requested archive name");
    }
    /* Do not hide pre-existing metadata changes by restoring a recorded
     * parent date. A pending creation may itself have advanced that date. */
    if (recorded && *id == SIZE_MAX && cc_metadata(parent->fd, recorded, false, err)) {
        return -1;
    }
    uint64_t growth;
    struct statvfs space;
    if (cc_ledger_growth(book, item, 1, id, 0, &growth, err)) {
        return -1;
    }
    if (fstatvfs(parent->fd, &space) || !space.f_frsize ||
        growth / space.f_frsize + !!(growth % space.f_frsize) >= space.f_bavail) {
        return cc_fail(err, "Check available space for the folder and its archive record");
    }
    if (faccessat(parent->fd, ".", W_OK | X_OK, 0) ||
        !cc_under_parent(book->root, path, parent->fd)) {
        return cc_fail(err, "Parent folder changed or cannot accept a new folder");
    }
    return cc_book_check(book, err);
}

int cc_archive_folder(const struct cc_project *p, const char *target, char *path, const char *token,
                      struct cc_error *err)
{
    if (!*p->archive || !cc_safe_dest(path)) {
        return cc_fail(err, "Select a safe relative folder path in the bound archive");
    }
    struct cc_book book;
    struct cc_parent parent = {.fd = -1};
    struct cc_origin policy;
    struct cc_placement item = {.dest = path, .origins = &policy};
    cc_new_folder_policy(&item);
    size_t id = SIZE_MAX;
    char reviewed[65];
    int rc = cc_book_open(&book, target, token != NULL, err);
    if (!rc && cc_move_outstanding(book.control))
        rc = cc_fail(err, "Review interrupted move before creating an archive folder");
    if (!rc && (book.db < 0 || strcmp(p->archive, book.uuid))) {
        rc = cc_fail(err, "Reconnect the bound archive before creating a folder");
    }
    if (!rc && cc_walk_parent(book.root, path, false, &parent)) {
        rc = cc_fail(err, "Choose an existing parent folder without symbolic links");
    }
    if (!rc && (check_folder(&book, &item, &parent, &id, err) ||
                folder_token(p, &book, path, parent.fd, reviewed, err))) {
        rc = -1;
    }
    if (!rc && !token) {
        cc_management_result(book.uuid, reviewed, 1);
    } else if (!rc) {
        if (cc_cancelled || strcmp(reviewed, token)) {
            rc = cc_fail(err, "Review expired. Check the selected archive folder again");
        } else if ((id == SIZE_MAX && cc_intent(&book, &item, &id, err)) ||
                   cc_write_folder(&book, id, parent.fd, err)) {
            rc = -1;
        } else {
            cc_management_result(book.uuid, NULL, 1);
        }
    }
    if (parent.fd >= 0) {
        close(parent.fd);
    }
    cc_book_close(&book);
    return rc;
}
