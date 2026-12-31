#include "internal.h"

/* Revising a pending placement never reinterprets an existing archive event.
 * Recheck the bound identity and path during consent as well as preview. */
int cc_unrecorded(const char *target, const char *archive, const char *dest, struct cc_error *err)
{
#ifndef _WIN32
    if (!target || !*target || !archive || !*archive || !cc_safe_dest(dest)) {
        return cc_fail(err, "Select the bound archive to check this unfinished path");
    }
    struct cc_book book;
    int rc = cc_book_open(&book, target, false, err);
    if (!rc && (book.db < 0 || strcmp(archive, book.uuid))) {
        rc = cc_fail(err, "Reconnect the bound archive before reviewing this change");
    }
    for (size_t i = 0; !rc && i < book.count; ++i) {
        if (cc_cancelled || !strcmp(book.ops[i].item.dest, dest)) {
            rc = cc_fail(err, "Cancelled or the archive already records this destination");
        }
    }
    if (!rc) {
        struct cc_parent parent;
        int missing = cc_walk_parent(book.root, dest, false, &parent);
        if (!missing) {
            struct stat st;
            missing = fstatat(parent.fd, parent.leaf, &st, AT_SYMLINK_NOFOLLOW) && errno == ENOENT;
            close(parent.fd);
        }
        if (missing != 1) {
            rc = cc_fail(err, "Destination occupied or inaccessible. Review the archive first");
        } else {
            rc = cc_book_check(&book, err);
        }
    }
    cc_book_close(&book);
    return rc;
#else
    (void)target;
    (void)archive;
    (void)dest;
    return cc_fail(err, "Archive review unavailable on this system");
#endif
}
