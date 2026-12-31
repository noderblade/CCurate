#include "ccurate/project.h"
#include "internal.h"

#include <stdio.h>
#include <time.h>

/* Bind the two UI steps to an unchanged ledger, project, operation and path.
 * The token is a review guard. Every live check is repeated at confirmation. */
static int token_for(const struct cc_project *p, const struct cc_book *book, const char *from,
                     const char *to, const char *operation, char token[65], struct cc_error *err)
{
    uint8_t input[7][32], result[32];
    memcpy(input[0], book->digest, 32);
    if (cc_sha256(book->uuid, strlen(book->uuid), input[1]) ||
        cc_sha256(p->snapshot, strlen(p->snapshot), input[2]) ||
        cc_sha256(from, strlen(from), input[3]) || cc_sha256(to, strlen(to), input[4]) ||
        cc_sha256(book->path, strlen(book->path), input[5]) ||
        cc_sha256(operation, strlen(operation), input[6]) ||
        cc_sha256(input, sizeof(input), result)) {
        return cc_fail(err, "Cannot identify archive review");
    }
    cc_hex(result, sizeof(result), token);
    return 0;
}

static int verify_move(struct cc_book *book, const char *from, const char *to, size_t *matches,
                       struct cc_error *err)
{
    struct stat status;
    int old = cc_open_input(book->root, from);
    if (old >= 0) {
        close(old);
        return cc_fail(err, "Original path still exists");
    }
    if (errno != ENOENT || fstat(book->root, &status)) {
        return cc_fail(err, "Cannot establish absence of the old path");
    }
    /* Check every recorded child under the new prefix. No implicit matches
     * from an empty marker or an unverified source may authorize a move. */
    for (size_t i = 0; i < book->count; ++i) {
        if (cc_under(to, book->ops[i].item.dest)) {
            return cc_fail(err, "Destination subtree is already mapped");
        }
    }
    if (cc_map_event(book, from, to, time(NULL), err)) {
        return -1;
    }
    const struct cc_placement **list = calloc(book->count + 1, sizeof(*list));
    if (!list) {
        return cc_fail(err, "Cannot allocate destination review");
    }
    int rc = 0;
    bool content = false;
    for (size_t i = 0; i < book->count && !rc; ++i) {
        const struct cc_operation *op = book->ops + i;
        list[i] = &op->item;
        if (!cc_under(to, op->item.dest)) {
            continue;
        }
        if (!op->executed || op->state != CC_COMPLETE) {
            rc = cc_fail(err, "This destination already has an independent mapping");
            break;
        }
        const struct cc_entry *entry = &op->item.origins->entry;
        content |= entry->kind == CC_FILE && entry->key.size;
        ++*matches;
        if (cc_cancelled || cc_verify_path(book->root, op->item.dest, entry, true, err)) {
            rc = cc_fail(err, "Cannot verify the moved payload and metadata at %s", op->item.dest);
        }
    }
    if (!rc && !content) {
        rc = cc_fail(err, "A move requires verified nonempty content");
    }
    if (!rc) {
        rc = cc_check_unique(list, book->count, err);
    }
    free(list);
    return rc;
}

/* Move within one controlled archive. If publication is interrupted, the
 * previous ledger still names FROM. A later review-move reconciles TO. */
static int relocate(struct cc_book *book, const char *from, const char *to, bool confirm,
                    size_t *matches, struct cc_error *err)
{
    if (cc_under(from, to) || cc_under(to, from)) {
        return cc_fail(err, "Choose independent archive paths");
    }
    struct cc_parent src = {.fd = -1}, dst = {.fd = -1};
    int fd = -1, rc = -1;
    struct stat before, after;
    bool payload = false;
    if (cc_walk_parent(book->root, from, false, &src) ||
        cc_walk_parent(book->root, to, false, &dst) ||
        (fd = cc_open_read(src.fd, src.leaf)) < 0 || fstat(fd, &before) ||
        (!S_ISDIR(before.st_mode) && (!S_ISREG(before.st_mode) || before.st_nlink != 1)) ||
        !fstatat(dst.fd, dst.leaf, &after, AT_SYMLINK_NOFOLLOW) || errno != ENOENT) {
        cc_fail(err, "Choose a recorded file or folder and an unused name in an existing folder");
        goto done;
    }
    if (S_ISDIR(before.st_mode) && cc_managed_tree(book, fd, from, err)) {
        goto done;
    }
    for (size_t i = 0; i < book->count; ++i) {
        const struct cc_operation *op = book->ops + i;
        const struct cc_entry *entry = &op->item.origins->entry;
        if (cc_under(to, op->item.dest) ||
            (entry->kind != CC_DIR && cc_under(op->item.dest, to))) {
            cc_fail(err, "The new path conflicts with an existing archive mapping");
            goto done;
        }
        if (!cc_under(from, op->item.dest)) {
            continue;
        }
        if (cc_cancelled || op->state != CC_COMPLETE ||
            cc_verify_path(book->root, op->item.dest, entry, true, err)) {
            cc_fail(err, "Cannot verify recorded content at %s", op->item.dest);
            goto done;
        }
        payload |= entry->kind == CC_FILE && entry->key.size;
        ++*matches;
    }
    if (!payload) {
        cc_fail(err, "A move requires verified nonempty content");
        goto done;
    }
    if (!confirm) {
        rc = 0;
        goto done;
    }
    if (cc_cancelled || cc_book_check(book, err) ||
        !cc_under_parent(book->root, from, src.fd) || !cc_under_parent(book->root, to, dst.fd) ||
        fstatat(src.fd, src.leaf, &after, AT_SYMLINK_NOFOLLOW) ||
        !cc_unchanged(&before, &after) || cc_move_new(src.fd, src.leaf, dst.fd, dst.leaf)) {
        cc_fail(err, "Path changed or exclusive rename unavailable. Inspect the archive again");
        goto done;
    }
    int moved = cc_open_read(dst.fd, dst.leaf);
    bool same = moved >= 0 && cc_same_object(fd, moved);
    if (moved >= 0) {
        close(moved);
    }
    size_t checked = 0;
    if (!same || cc_sync(src.fd) || cc_sync(dst.fd) ||
        cc_parent_time(book, src.fd, from, err) || cc_parent_time(book, dst.fd, to, err) ||
        verify_move(book, from, to, &checked, err) || checked != *matches ||
        cc_publish_event(book, err)) {
        cc_fail(err, "Physical path changed. Inspect both paths and review the moved item");
        goto done;
    }
    rc = 0;
done:
    if (fd >= 0) {
        close(fd);
    }
    if (src.fd >= 0) {
        close(src.fd);
    }
    if (dst.fd >= 0) {
        close(dst.fd);
    }
    return rc;
}

static int source_check(struct cc_project *p, struct cc_book *book, const struct cc_operation *op,
                        int target, struct cc_error *err)
{
    for (size_t i = 0; !cc_cancelled && i < op->item.count; ++i) {
        const struct cc_origin *origin = op->item.origins + i;
        int id = cc_source_id(p, origin->uuid);
        if (!origin->eligible || id < 0 || !p->sources[id].online || !p->sources[id].catalog ||
            cc_rejected(p, id, origin->entry.path)) {
            continue;
        }
        struct cc_source *s = p->sources + id;
        struct cc_entry live = {0};
        int root = open(s->binding, CC_DIR_FLAGS);
        if (root < 0) {
            continue;
        }
        int fd = cc_open_input(root, origin->entry.path);
        bool match = fd >= 0 && !cc_same_object(fd, target) && !cc_same_object(root, book->root) &&
                     !cc_lookup(s->catalog, origin->entry.path, &live, NULL) && live.verified &&
                     live.kind == CC_FILE && !cc_key_cmp(&live.key, &origin->entry.key) &&
                     !cc_verify_path(root, live.path, &live, false, NULL) &&
                     cc_bound(root, s->binding);
        cc_entry_clear(&live);
        if (fd >= 0) {
            close(fd);
        }
        close(root);
        if (match) {
            return 0;
        }
    }
    return cc_fail(err, "Connect a recorded original with matching, freshly verified bytes");
}

int cc_move_new(int src, const char *from, int dst, const char *to)
{
#if defined(__linux__)
    return renameat2(src, from, dst, to, RENAME_NOREPLACE);
#elif defined(__APPLE__)
    return renameatx_np(src, from, dst, to, RENAME_EXCL);
#else
    (void)src;
    (void)from;
    (void)dst;
    (void)to;
    errno = ENOTSUP;
    return -1;
#endif
}

static bool staged_object(struct cc_book *book, const char *name, int expected)
{
    int fd = cc_open_read(book->control, name);
    if (fd < 0) {
        return false;
    }
    bool same = cc_same_object(fd, expected);
    close(fd);
    return same;
}

static int restore_stage(struct cc_book *book, struct cc_parent *parent, const char *path,
                         const char *stage, const struct cc_entry *entry, bool confirm,
                         struct cc_error *err)
{
    struct stat before, after, collision;
    int fd = cc_open_read(book->control, stage);
    if (fd < 0)
        return cc_fail(err, "Cannot open the staged file .ccurate/%s", stage);
    int rc = -1;
    if (fstat(fd, &before) || !S_ISREG(before.st_mode) || before.st_nlink != 1 ||
        cc_verify_path(book->control, stage, entry, true, err) ||
        fstat(fd, &after) || !cc_unchanged(&before, &after) ||
        !staged_object(book, stage, fd) || cc_cancelled || cc_book_check(book, err) ||
        !cc_under_parent(book->root, path, parent->fd) ||
        !fstatat(parent->fd, parent->leaf, &collision, AT_SYMLINK_NOFOLLOW) || errno != ENOENT) {
        cc_fail(err, "Cannot restore safely. Keep both paths and inspect .ccurate/%s", stage);
        goto done;
    }
    if (!confirm) {
        rc = 0;
        goto done;
    }
    if (cc_cancelled || cc_move_new(book->control, stage, parent->fd, parent->leaf)) {
        cc_fail(err, "Recovery stopped. Keep both paths and inspect .ccurate/%s", stage);
        goto done;
    }
    int moved = cc_open_input(book->root, path);
    bool same = moved >= 0 && cc_same_object(fd, moved);
    if (moved >= 0)
        close(moved);
    if (!same || cc_sync(parent->fd) || cc_sync(book->control) || cc_book_check(book, err)) {
        cc_fail(err, "Check the restored file before continuing");
        goto done;
    }
    rc = cc_parent_time(book, parent->fd, path, err);
done:
    close(fd);
    return rc;
}

static int manage_file(struct cc_project *p, struct cc_book *book, const char *path, bool confirm,
                       bool recover, bool *detached, struct cc_error *err)
{
    const struct cc_operation *op = NULL;
    for (size_t i = 0; i < book->count; ++i) {
        if (!strcmp(book->ops[i].item.dest, path)) {
            op = book->ops + i;
            break;
        }
    }
    if (recover && !op) {
        for (const struct cc_event *e = book->events; e; e = e->next) {
            if (!*e->to && !strcmp(path, e->from)) {
                op = &e->retired;
                *detached = true;
            }
        }
    }
    if (!op || op->state != CC_COMPLETE || !op->item.count ||
        op->item.origins->entry.kind != CC_FILE || !op->item.origins->entry.key.size) {
        return cc_fail(err, "Choose one indexed nonempty file");
    }
    struct cc_parent parent;
    if (cc_walk_parent(book->root, path, false, &parent)) {
        return cc_fail(err, "Cannot access the recorded parent folder");
    }
    char stage[96];
    snprintf(stage, sizeof(stage), "recover-%s-%" PRIu64, book->uuid, op->serial);
    const struct cc_entry *entry = &op->item.origins->entry;
    if (recover) {
        int rc = restore_stage(book, &parent, path, stage, entry, confirm, err);
        close(parent.fd);
        return rc;
    }
    int fd = cc_open_read(parent.fd, parent.leaf);
    int rc = -1;
    struct stat before, after;
    if (fd < 0 || fstat(fd, &before) || !S_ISREG(before.st_mode) || before.st_nlink != 1 ||
        cc_verify_path(book->root, path, entry, true, err)) {
        cc_fail(err, "Archive file missing, linked, changed or unverifiable");
        goto done;
    }
    if (source_check(p, book, op, fd, err) || cc_book_check(book, err)) {
        goto done;
    }
    if (!confirm) {
        rc = 0;
        goto done;
    }
    if (cc_cancelled || fstat(fd, &after) || !cc_unchanged(&before, &after) ||
        !cc_under_parent(book->root, path, parent.fd) ||
        cc_move_new(parent.fd, parent.leaf, book->control, stage)) {
        cc_fail(err, "Cannot stage removal without overwriting an existing path");
        goto done;
    }
    if (!staged_object(book, stage, fd) || cc_sync(parent.fd) || cc_sync(book->control) ||
        cc_verify_path(book->control, stage, entry, true, err) ||
        source_check(p, book, op, fd, err) || cc_cancelled) {
        cc_fail(err, "Removal stopped. Recover the staged file from .ccurate/%s", stage);
        goto done;
    }
    if (cc_parent_time(book, parent.fd, path, err) ||
        cc_map_event(book, path, "", time(NULL), err) || cc_publish_event(book, err)) {
        cc_fail(err, "Review the ledger and recover .ccurate/%s without deleting it", stage);
        goto done;
    }
    /* Publication can be slow and has moved the operation into the event history. */
    const struct cc_operation *retired = &book->last_event->retired;
    if (cc_cancelled || cc_verify_path(book->control, stage, &retired->item.origins->entry,
                                       true, err) ||
        source_check(p, book, retired, fd, err) || cc_cancelled ||
        cc_book_check(book, err) || !staged_object(book, stage, fd) ||
        unlinkat(book->control, stage, 0) || cc_sync(book->control)) {
        cc_fail(err, "Mapping detached. Check the recovery file .ccurate/%s", stage);
        goto done;
    }
    rc = 0;
done:
    if (fd >= 0) {
        close(fd);
    }
    close(parent.fd);
    return rc;
}

int cc_manage_archive(struct cc_project *p, const char *target, int n, char **args,
                      struct cc_error *err)
{
    bool links = n > 1 && !strcmp(args[n - 1], "--links") &&
                 !strncmp(args[0], "review-", 7);
    if (links) {
        --n;
    }
    bool check_transfer = n == 3 && !strcmp(args[0], "review-relocate");
    bool transfer = n == 4 && !strcmp(args[0], "relocate");
    bool move = n == 3 && !strcmp(args[0], "review-move");
    bool remove_file = n == 2 && !strcmp(args[0], "review-remove");
    bool accept = n == 4 && !strcmp(args[0], "accept-move");
    bool drop = n == 3 && !strcmp(args[0], "remove");
    bool check_recovery = n == 2 && !strcmp(args[0], "review-recover");
    bool recover = (n == 2 || n == 3) && !strcmp(args[0], "recover");
    bool pair = move || accept || transfer || check_transfer;
    if ((!pair && !remove_file && !drop && !recover && !check_recovery) ||
        !cc_safe_dest(args[1]) || (pair && !cc_safe_dest(args[2]))) {
        return cc_fail(err, "Select a valid archive management action and relative paths");
    }
    struct cc_book book;
    int rc = cc_book_open(&book, target, accept || drop || recover || transfer, err);
    if (rc || !*p->archive || book.db < 0 || strcmp(p->archive, book.uuid)) {
        cc_book_close(&book);
        return cc_fail(err, "Open the project’s bound archive and close any other writer");
    }
    const char *from = args[1], *to = pair ? args[2] : "";
    bool detached = false;
    const char *operation = move || accept ? "map" : pair ? "relocate" :
                            recover || check_recovery ? "recover" : "remove";
    char token[65];
    size_t matches = 0;
    rc = token_for(p, &book, from, to, operation, token, err);
    if (!rc && (accept || drop || transfer || (recover && n == 3)) &&
        strcmp(token, args[n - 1])) {
        rc = cc_fail(err, "Review expired. Check this archive and selection again");
    }
    if (!rc && (move || accept)) {
        rc = verify_move(&book, from, to, &matches, err);
        if (!rc && accept) {
            rc = cc_publish_event(&book, err);
        }
    } else if (!rc && pair) {
        rc = relocate(&book, from, to, transfer, &matches, err);
    } else if (!rc) {
        rc = manage_file(p, &book, from, drop || recover, recover || check_recovery,
                         &detached, err);
        matches = 1;
    }
    if (!rc && (move || remove_file || check_transfer || check_recovery)) {
        rc = cc_book_check(&book, err);
        if (!rc) {
            fprintf(cc_output(), "review\t%s\t%zu\t%s\n", token, matches, book.uuid);
            if (links) {
                if (check_recovery)
                    fprintf(cc_output(), "recovery\t%s\n", detached ? "untracked" : "recorded");
                if (!detached)
                    cc_affected_links(&book, move ? to : from);
            }
        }
    } else if (!rc) {
        fprintf(cc_output(), "completed\t%zu\n", matches);
    }
    cc_book_close(&book);
    return rc;
}
