#include "ccurate/project.h"
#include "internal.h"
#include "maintenance_internal.h"
#include "move_note.h"

#include <stdio.h>
#include <sys/file.h>
#include <time.h>

struct management_review {
    const struct cc_project *project;
    const char *from, *to, *operation, *expected;
    char token[65];
};

/* Bind confirmation to the actual selected object and both open parents.
 * Content and metadata are checked separately on every invocation. */
static int check_review(const struct cc_book *book, struct management_review *r, int selected,
                        int parent, int destination, struct cc_error *err)
{
    struct stat item, src, dst;
    if (fstat(selected, &item) || fstat(parent, &src) || fstat(destination, &dst))
        return cc_fail(err, "Cannot identify the selected archive item");
    uint64_t ids[] = {item.st_dev, item.st_ino, src.st_dev, src.st_ino, dst.st_dev, dst.st_ino};
    uint8_t input[8][32], result[32];
    const char *snapshot = r->project->snapshot;
    if (cc_book_review(book, input[0], err))
        return -1;
    if (cc_sha256(book->uuid, strlen(book->uuid), input[1]) ||
        cc_sha256(snapshot, strlen(snapshot), input[2]) ||
        cc_sha256(r->from, strlen(r->from), input[3]) ||
        cc_sha256(r->to, strlen(r->to), input[4]) ||
        cc_sha256(book->path, strlen(book->path), input[5]) ||
        cc_sha256(r->operation, strlen(r->operation), input[6]) ||
        cc_sha256(ids, sizeof(ids), input[7]) || cc_sha256(input, sizeof(input), result))
        return cc_fail(err, "Cannot identify archive review");
    cc_hex(result, sizeof(result), r->token);
    if (r->expected && strcmp(r->expected, r->token))
        return cc_fail(err, "Review expired. Check this archive and selection again");
    return 0;
}

static int verify_move(struct cc_book *book, const char *from, const char *to, size_t *matches,
                       const struct cc_move_note *note, struct cc_error *err)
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
        if (cc_cancelled || cc_move_verify(book->root, op->item.dest, entry,
                                           !strcmp(to, op->item.dest) ? note : NULL, err)) {
            rc = cc_fail(err, "Cannot verify the moved payload and metadata at %s", op->item.dest);
        }
    }
    if (!rc && !content && !note) {
        rc = cc_fail(err, "An external move requires verified nonempty content");
    }
    if (!rc) {
        rc = cc_check_unique(list, book->count, err);
    }
    free(list);
    return rc;
}

/* Mapping an external move changes only the ledger. Keep the newly
 * located item and its parent pinned while checking every affected child. */
static int remap(struct cc_book *book, struct management_review *review, bool accept,
                 size_t *matches, struct cc_error *err)
{
    const char *to = review->to;
    struct cc_parent parent;
    if (cc_walk_parent(book->root, to, false, &parent))
        return cc_fail(err, "Cannot identify the moved archive folder");
    int selected = cc_open_read(parent.fd, parent.leaf);
    int rc = selected < 0 ? cc_fail(err, "Cannot identify the moved archive item")
                          : check_review(book, review, selected, parent.fd, parent.fd, err);
    if (!rc)
        rc = verify_move(book, review->from, to, matches, NULL, err);
    int checked = !rc ? cc_open_input(book->root, to) : -1;
    if (!rc && (checked < 0 || !cc_same_object(selected, checked) ||
                !cc_under_parent(book->root, to, parent.fd)))
        rc = cc_fail(err, "The moved archive item changed during review");
    if (!rc && accept)
        rc = cc_publish_event(book, err);
    if (checked >= 0)
        close(checked);
    if (selected >= 0)
        close(selected);
    close(parent.fd);
    return rc;
}

/* Empty items have no distinguishing content. Tie a temporary marker to
 * the selected handle before moving, and retain it until ledger commit. */
static int relocate(struct cc_book *book, struct management_review *review, bool confirm,
                    size_t *matches, struct cc_error *err)
{
    const char *from = review->from, *to = review->to;
    if (cc_under(from, to) || cc_under(to, from)) {
        return cc_fail(err, "Choose independent archive paths");
    }
    struct cc_parent src = {.fd = -1}, dst = {.fd = -1};
    int fd = -1, rc = -1;
    struct stat before, after;
    bool payload = false;
    struct cc_move_note receipt = {0};
    if (cc_walk_parent(book->root, from, false, &src) ||
        cc_walk_parent(book->root, to, false, &dst) ||
        (fd = cc_open_read(src.fd, src.leaf)) < 0 || fstat(fd, &before) ||
        (!S_ISDIR(before.st_mode) && (!S_ISREG(before.st_mode) || before.st_nlink != 1)) ||
        !fstatat(dst.fd, dst.leaf, &after, AT_SYMLINK_NOFOLLOW) || errno != ENOENT) {
        cc_fail(err, "Choose a recorded file or folder and an unused name in an existing folder");
        goto done;
    }
    if (check_review(book, review, fd, src.fd, dst.fd, err))
        goto done;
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
    if (!*matches) {
        cc_fail(err, "Choose a recorded file or folder");
        goto done;
    }
    if (!payload && faccessat(src.fd, src.leaf, W_OK, 0)) {
        cc_fail(err, "An empty move needs a writable item for the recovery marker");
        goto done;
    }
    if (!confirm) {
        rc = 0;
        goto done;
    }
    if (!payload) {
        if (cc_cancelled || cc_book_check(book, err) ||
            fstatat(src.fd, src.leaf, &after, AT_SYMLINK_NOFOLLOW) ||
            !cc_unchanged(&before, &after)) {
            cc_fail(err, "Selected item changed before the empty move");
            goto done;
        }
        if (cc_move_begin(book, fd, from, to, &receipt, err))
            goto done;
        /* Creating the marker intentionally changes ctime. */
        if (fstat(fd, &before) || cc_move_marked(fd, &receipt) != 1) {
            cc_fail(err, "Cannot verify marker. Review interrupted move");
            goto done;
        }
    }
    if (cc_cancelled || cc_book_check(book, err) ||
        !cc_under_parent(book->root, from, src.fd) || !cc_under_parent(book->root, to, dst.fd) ||
        fstatat(src.fd, src.leaf, &after, AT_SYMLINK_NOFOLLOW) ||
        !cc_unchanged(&before, &after) || cc_move_new(src.fd, src.leaf, dst.fd, dst.leaf)) {
        /* A filesystem error need not mean the rename never happened.
         * Preserve the witness unless the selected object is still here. */
        int original = payload ? -1 : cc_open_input(book->root, from);
        bool retained = original >= 0 && cc_same_object(fd, original);
        if (original >= 0)
            close(original);
        if (!payload && !retained)
            cc_fail(err, "Rename status uncertain. Choose Review interrupted move in Manage files");
        else if (payload || !cc_move_finish(book, fd, &receipt, true, err))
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
        (!payload && cc_move_marked(fd, &receipt) != 1) ||
        verify_move(book, from, to, &checked, payload ? NULL : &receipt, err) || checked != *matches ||
        (S_ISDIR(before.st_mode) && cc_managed_tree(book, fd, to, err)) ||
        cc_publish_event(book, err)) {
        cc_fail(err, payload ? "Physical path changed. Inspect both paths and review the moved item"
                             : "Keep both paths. Choose Review interrupted move in Manage files");
        goto done;
    }
    rc = payload ? 0 : cc_move_finish(book, fd, &receipt, true, err);
done:
    free(receipt.data);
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

static bool absent_item(const struct cc_parent *parent)
{
    struct stat s;
    return fstatat(parent->fd, parent->leaf, &s, AT_SYMLINK_NOFOLLOW) && errno == ENOENT;
}

/* A crash can precede rename, interrupt the ledger update, or leave
 * cleanup after a committed mapping. Never repeat the physical rename.
 * Only the middle state needs an ownership witness to claim the new path. */
static int finish_move(struct cc_book *book, const struct cc_project *project,
                       const char *expected, bool links, struct cc_error *err)
{
    struct cc_move_note note = {0};
    if (cc_move_read(book, &note, err))
        return -1;
    struct cc_parent src = {.fd = -1}, dst = {.fd = -1};
    int fd = -1, rc = -1;
    if (cc_walk_parent(book->root, note.from, false, &src) ||
        cc_walk_parent(book->root, note.to, false, &dst))
        goto ambiguous;
    bool moved = absent_item(&src);
    if (moved == absent_item(&dst) || (!moved && note.committed))
        goto ambiguous;
    const char *path = moved ? note.to : note.from;
    struct stat before, after;
    fd = cc_open_input(book->root, path);
    if (fd < 0 || fstat(fd, &before) ||
        (!S_ISDIR(before.st_mode) && (!S_ISREG(before.st_mode) || before.st_nlink != 1)))
        goto ambiguous;
    int marked = cc_move_marked(fd, &note);
    bool publish = moved && !note.committed;
    if (marked < 0 || (!marked && publish))
        goto ambiguous;
    const char *phase = publish ? "mapping" : moved ? "cleanup" : "cancel";
    char operation[112];
    snprintf(operation, sizeof(operation), "%s-%s-%d", phase, note.marker, marked);
    struct management_review review = {.project = project, .from = note.from, .to = note.to,
                                       .operation = operation, .expected = expected};
    if (check_review(book, &review, fd, src.fd, dst.fd, err))
        goto done;
    size_t matches = 0;
    if (publish && verify_move(book, note.from, note.to, &matches, &note, err))
        goto done;
    size_t count = 0;
    for (size_t i = 0; i < book->count; i++) {
        const struct cc_operation *op = book->ops + i;
        if (!cc_under(path, op->item.dest))
            continue;
        const struct cc_entry *record = &op->item.origins->entry;
        if (op->state != CC_COMPLETE || (record->kind == CC_FILE && record->key.size) ||
            (!publish && cc_move_verify(book->root, op->item.dest, record,
                                       marked && !strcmp(path, op->item.dest) ? &note : NULL, err)))
            goto ambiguous;
        ++count;
    }
    if (!count || (publish && count != matches) ||
        (S_ISDIR(before.st_mode) && cc_managed_tree(book, fd, path, err)) ||
        cc_cancelled || cc_book_check(book, err) ||
        !cc_under_parent(book->root, note.from, src.fd) ||
        !cc_under_parent(book->root, note.to, dst.fd) ||
        !absent_item(moved ? &src : &dst) ||
        fstatat(moved ? dst.fd : src.fd, moved ? dst.leaf : src.leaf, &after, AT_SYMLINK_NOFOLLOW) ||
        !cc_unchanged(&before, &after))
        goto ambiguous;
    if (!expected) {
        cc_management_result(book->uuid, review.token, count);
        struct cc_maintenance_reply *reply = cc_maintenance();
        if (reply) {
            reply->step = publish ? CC_MOVE_MAPPING : moved ? CC_MOVE_CLEANUP : CC_MOVE_CANCEL;
            reply->from = strdup(note.from);
            reply->to = strdup(note.to);
            if (!reply->from || !reply->to) {
                cc_fail(err, "Cannot retain interrupted move details");
                goto done;
            }
        } else
            cc_relocation_paths(phase, note.from, note.to);
        rc = links ? cc_affected_links(book, path, err) : 0;
        goto done;
    }
    if (publish && (cc_sync(src.fd) || cc_sync(dst.fd) ||
                    cc_parent_time(book, src.fd, note.from, err) ||
                    cc_parent_time(book, dst.fd, note.to, err) || cc_publish_event(book, err)))
        goto done;
    if (cc_sync(book->control) || cc_move_finish(book, fd, &note, marked != 0, err))
        goto done;
    cc_management_result(book->uuid, NULL, count);
    rc = 0;
    goto done;
ambiguous:
    cc_fail(err, "Cannot establish ownership of the interrupted move. Keep both paths and "
                 "the archive control directory intact for inspection");
done:
    if (fd >= 0)
        close(fd);
    if (src.fd >= 0)
        close(src.fd);
    if (dst.fd >= 0)
        close(dst.fd);
    free(note.data);
    return rc;
}

static bool current_source(const struct cc_source *s, int fd)
{
    struct cc_root_hint observed = {0};
    return !cc_root_observe(fd, &observed) &&
           !memcmp(&s->observed, &observed, sizeof(observed)) && cc_bound(fd, s->binding);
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
        int fd = current_source(s, root) ? cc_open_input(root, origin->entry.path) : -1;
        struct stat before, after;
        bool match = fd >= 0 && !fstat(fd, &before) && !cc_same_object(fd, target) &&
                     !cc_same_object(root, book->root) &&
                     !cc_lookup(s->catalog, origin->entry.path, &live, NULL) && live.verified &&
                     live.kind == CC_FILE && !cc_key_cmp(&live.key, &origin->entry.key) &&
                     !cc_verify_fd(fd, &live, NULL);
        int check = match ? cc_open_input(root, live.path) : -1;
        match = check >= 0 && !fstat(check, &after) && cc_unchanged(&before, &after) &&
                current_source(s, root);
        if (check >= 0)
            close(check);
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
                         struct management_review *review, struct cc_error *err)
{
    struct stat before, after, collision;
    int fd = cc_open_read(book->control, stage);
    if (fd < 0)
        return cc_fail(err, "Cannot open the staged file .ccurate/%s", stage);
    int rc = -1;
    if (check_review(book, review, fd, book->control, parent->fd, err))
        goto done;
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

static int manage_file(struct cc_project *p, struct cc_book *book, struct management_review *review,
                       bool confirm, bool recover, bool *detached, struct cc_error *err)
{
    const char *path = review->from;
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
        int rc = restore_stage(book, &parent, path, stage, entry, confirm, review, err);
        close(parent.fd);
        return rc;
    }
    int fd = cc_open_read(parent.fd, parent.leaf);
    int rc = -1;
    struct stat before, after;
    if (fd >= 0 && check_review(book, review, fd, parent.fd, book->control, err))
        goto done;
    if (fd < 0 || fstat(fd, &before) || !S_ISREG(before.st_mode) || before.st_nlink != 1 ||
        flock(fd, LOCK_SH | LOCK_NB) || cc_verify_path(book->root, path, entry, true, err)) {
        cc_fail(err, "Archive file missing, busy, linked, changed or unverifiable");
        goto done;
    }
    if (source_check(p, book, op, fd, err) || cc_book_check(book, err)) {
        goto done;
    }
    if (!confirm) {
        rc = 0;
        goto done;
    }
    if (cc_cancelled || !cc_under_parent(book->root, path, parent.fd) ||
        fstatat(parent.fd, parent.leaf, &after, AT_SYMLINK_NOFOLLOW) ||
        !cc_unchanged(&before, &after) ||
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
    bool check_move = n == 1 && !strcmp(args[0], "review-interrupted-move");
    bool finish = n == 2 && !strcmp(args[0], "finish-move");
    bool pair = move || accept || transfer || check_transfer;
    if (!check_move && !finish &&
        ((!pair && !remove_file && !drop && !recover && !check_recovery) ||
         !cc_safe_dest(args[1]) || (pair && !cc_safe_dest(args[2])))) {
        return cc_fail(err, "Select a valid archive management action and relative paths");
    }
    struct cc_book book;
    int rc = cc_book_open(&book, target, accept || drop || recover || transfer || finish, err);
    if (rc || !*p->archive || book.db < 0 || strcmp(p->archive, book.uuid)) {
        cc_book_close(&book);
        return cc_fail(err, "Open the project’s bound archive and close any other writer");
    }
    if (check_move || finish) {
        rc = finish_move(&book, p, finish ? args[1] : NULL, links, err);
        cc_book_close(&book);
        return rc;
    }
    if (cc_move_outstanding(book.control)) {
        cc_book_close(&book);
        return cc_fail(err, "Choose Review interrupted move before editing this archive");
    }
    const char *from = args[1], *to = pair ? args[2] : "";
    bool detached = false;
    const char *operation = move || accept ? "map" : pair ? "relocate" :
                            recover || check_recovery ? "recover" : "remove";
    bool confirmed = accept || drop || transfer || (recover && n == 3);
    struct management_review review = {.project = p, .from = from, .to = to,
                                       .operation = operation,
                                       .expected = confirmed ? args[n - 1] : NULL};
    size_t matches = 0;
    if (move || accept) {
        rc = remap(&book, &review, accept, &matches, err);
    } else if (pair) {
        rc = relocate(&book, &review, transfer, &matches, err);
    } else {
        rc = manage_file(p, &book, &review, drop || recover, recover || check_recovery,
                         &detached, err);
        matches = 1;
    }
    if (!rc && (move || remove_file || check_transfer || check_recovery)) {
        rc = cc_book_check(&book, err);
        if (!rc) {
            cc_management_result(book.uuid, review.token, matches);
            if (links) {
                if (check_recovery && cc_maintenance())
                    cc_maintenance()->untracked = detached;
                else if (check_recovery)
                    fprintf(cc_output(), "recovery\t%s\n", detached ? "untracked" : "recorded");
                rc = cc_affected_links(&book, detached ? NULL : move ? to : from, err);
            }
        }
    } else if (!rc) {
        cc_management_result(book.uuid, NULL, matches);
    }
    cc_book_close(&book);
    return rc;
}
