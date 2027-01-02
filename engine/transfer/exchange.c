#include "ccurate/inspection.h"
#include "internal.h"
#include <stdio.h>
#include <sys/file.h>

#define UNCHECKED "unchecked.ccr"

/* The checked, detached ledger is the portable index. Until all bytes and
 * metadata pass the audit it has no active ledger name and cannot be reused. */
static bool completed_only(const struct cc_book *book)
{
    for (size_t i = 0; i < book->count; ++i) {
        if (book->ops[i].state != CC_COMPLETE) {
            return false;
        }
    }
    return true;
}

static int copy_index(struct cc_book *book, int folder, const char *leaf, struct cc_error *err)
{
    char temp[37];
    int stage = cc_stage(folder, temp, err);
    if (stage < 0) {
        return -1;
    }
    uint8_t bytes[65536];
    int rc = -1;
    for (uint64_t at = 0; at < book->end;) {
        size_t n = book->end - at > sizeof(bytes) ? sizeof(bytes) : (size_t)(book->end - at);
        if (cc_cancelled || pread(book->db, bytes, n, at) != (ssize_t)n ||
            write(stage, bytes, n) != (ssize_t)n) {
            goto done;
        }
        at += n;
    }
    if (cc_sync(stage) || cc_snapshot_check(book, err) || cc_cancelled) {
        goto done;
    }
    int check = openat(folder, temp, CC_READ_FLAGS);
    bool same = check >= 0 && cc_same_object(check, stage);
    if (check >= 0) {
        close(check);
    }
    if (same && !cc_move_new(folder, temp, folder, leaf)) {
        *temp = 0;
        rc = cc_sync(folder);
    }
done:
    if (*temp) {
        cc_discard(folder, temp, stage);
    }
    close(stage);
    return rc ? cc_fail(err, "Cannot publish the index safely. Choose a new file and check space")
              : 0;
}

static bool outside_sources(const struct cc_book *book, const char *dir)
{
    for (size_t i = 0; i < book->nsources; ++i) {
        const char *root = book->sources[i].root;
        size_t n = strlen(root);
        if (n && !strncmp(dir, root, n) && (root[n - 1] == '/' || !dir[n] || dir[n] == '/')) {
            return false;
        }
    }
    return true;
}

int cc_archive_exchange(const char *target, const char *file, bool importing, struct cc_error *err)
{
    struct cc_book book;
    char *dir = NULL, *copy = NULL;
    int root = -1, folder = -1;
    bool created = false;
    int rc = cc_book_snapshot(&book, importing ? file : target, err);
    if (rc) {
        goto done;
    }
    rc = -1;
    if ((book.root < 0) != importing || !completed_only(&book)) {
        cc_fail(err, "Choose a completed archive for export or a detached index for import");
        goto done;
    }
    if (importing) {
        dir = realpath(target, NULL);
        root = open(target, CC_DIR_FLAGS);
        if (root < 0 || !dir || !outside_sources(&book, dir) || cc_overlap(dir, file) ||
            flock(root, LOCK_EX | LOCK_NB) || !cc_bound(root, target) ||
            mkdirat(root, CC_CONTROL, 0700)) {
            cc_fail(err, "Select a separate writable destination with no .ccurate directory");
            goto done;
        }
        created = true;
        folder = openat(root, CC_CONTROL, CC_DIR_FLAGS);
        if (folder < 0 || cc_sync(root)) {
            cc_fail(err, "Cannot prepare the unchecked archive");
            goto done;
        }
        rc = copy_index(&book, folder, UNCHECKED, err);
        if (!rc) {
            fprintf(cc_output(), "Unchecked index imported. Audit before using the archive.\n");
        }
    } else {
        copy = strdup(file);
        char *leaf = copy ? strrchr(copy, '/') : NULL;
        if (leaf) {
            *leaf++ = 0;
            dir = realpath(*copy ? copy : "/", NULL);
        } else {
            leaf = copy;
            dir = realpath(".", NULL);
        }
        char *archive = realpath(target, NULL);
        size_t n = archive ? strlen(archive) : 0;
        bool inside = !dir || !n || (!strncmp(archive, dir, n) && (!dir[n] || dir[n] == '/'));
        free(archive);
        if (inside || !cc_safe_dest(leaf) || !outside_sources(&book, dir) ||
            (folder = open(dir, CC_DIR_FLAGS)) < 0) {
            cc_fail(err, "Choose a new file outside the archive and all recorded sources");
            goto done;
        }
        rc = copy_index(&book, folder, leaf, err);
        if (!rc) {
            fprintf(cc_output(), "Portable archive index saved.\n");
        }
    }
done:
    if (folder >= 0) {
        close(folder);
    }
    if (created && rc) {
        unlinkat(root, CC_CONTROL, AT_REMOVEDIR);
    }
    if (root >= 0) {
        close(root);
    }
    free(dir);
    free(copy);
    cc_book_close(&book);
    return rc;
}

int cc_archive_activate(const char *target, struct cc_error *err)
{
    int root = open(target, CC_DIR_FLAGS);
    int control = root < 0 ? -1 : openat(root, CC_CONTROL, CC_DIR_FLAGS);
    char *path = cc_join(target, CC_CONTROL "/" UNCHECKED);
    int rc = -1;
    if (!path || control < 0 || flock(root, LOCK_EX | LOCK_NB)) {
        cc_fail(err, "Select an available archive with an unchecked index");
        goto done;
    }
    struct cc_book book;
    if (cc_book_snapshot(&book, path, err)) {
        cc_book_close(&book);
        goto done;
    }
    if (book.root >= 0 || !completed_only(&book)) {
        cc_fail(err, "Unchecked index contains pending operations");
        goto release;
    }
    for (size_t i = 0; i < book.count; ++i) {
        const struct cc_placement *p = &book.ops[i].item;
        if (!(i % 100)) {
            cc_progress("Verifying imported placement %zu of %zu\n", i + 1, book.count);
        }
        if (cc_cancelled || cc_verify_path(root, p->dest, &p->origins->entry, true, err)) {
            cc_fail(err, "Unchecked file or metadata at %s. Import remains inactive", p->dest);
            goto release;
        }
    }
    int current = openat(control, UNCHECKED, CC_READ_FLAGS);
    int dir = openat(root, CC_CONTROL, CC_DIR_FLAGS);
    bool same = dir >= 0 && current >= 0 && cc_same_object(dir, control) &&
                cc_same_object(current, book.db);
    if (dir >= 0) {
        close(dir);
    }
    if (current >= 0) {
        close(current);
    }
    if (!same || cc_cancelled || !cc_bound(root, target) || cc_snapshot_check(&book, err) ||
        cc_move_new(control, UNCHECKED, control, CC_LEDGER) || cc_sync(control)) {
        cc_fail(err, "Could not activate safely. Check the destination and current ledger");
        goto release;
    }
    fprintf(cc_output(), "Verified and activated %zu placements.\n", book.count);
    rc = 0;
release:
    cc_book_close(&book);
done:
    if (control >= 0) {
        close(control);
    }
    if (root >= 0) {
        close(root);
    }
    free(path);
    return rc;
}

struct name {
    const struct cc_operation *op;
    const struct cc_origin *origin;
    const char *leaf;
    size_t length;
    bool directory, mapped;
};

static int compare_leaf(const struct name *x, const struct name *y)
{
    size_t n = x->length < y->length ? x->length : y->length;
    int order = memcmp(x->leaf, y->leaf, n);
    if (order) {
        return order;
    }
    return (x->length > y->length) - (x->length < y->length);
}

/* A folder may appear both as a mapped directory and as a prefix of many
 * file paths. Keep each explicit placement before any implied parent row. */
static int compare_name(const void *a, const void *b)
{
    const struct name *x = a, *y = b;
    int order = compare_leaf(x, y);
    if (order)
        return order;
    if (x->mapped != y->mapped)
        return x->mapped ? -1 : 1;
    if ((x->op->state == CC_COMPLETE) != (y->op->state == CC_COMPLETE))
        return x->op->state == CC_COMPLETE ? -1 : 1;
    return (x->op->serial > y->op->serial) - (x->op->serial < y->op->serial);
}

static void field(const char *s, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = s[i];
        if (c < 32 || c >= 127 || c == '%') {
            fprintf(cc_output(), "%%%02X", c);
        } else {
            fputc(c, cc_output());
        }
    }
}

/* Browsing detached evidence never grants access to a physical path.
 * Only a completed placement in this exact archive can be handed to the
 * decoder or to an external application after a successful live read. */
int cc_archive_file(const char *target, const char *identity, const char *path, struct cc_error *err)
{
    struct cc_book book;
    int rc = cc_book_open(&book, target, false, err);
    if (rc || book.db < 0 || strcmp(identity, book.uuid) || !cc_safe_dest(path)) {
        cc_book_close(&book);
        return cc_fail(err, "Select a file from the active, connected archive");
    }
    const struct cc_entry *record = NULL;
    for (size_t i = 0; i < book.count && !cc_cancelled; ++i) {
        const struct cc_operation *op = book.ops + i;
        if (op->state == CC_COMPLETE && !strcmp(op->item.dest, path)) {
            record = &op->item.origins->entry;
            break;
        }
    }
    char *dir = realpath(target, NULL);
    char *full = dir ? cc_join(dir, path) : NULL;
    if (!full || !record || record->kind != CC_FILE ||
        cc_verify_path(book.root, path, record, true, err) ||
        cc_cancelled || !cc_bound(book.root, dir) || cc_book_check(&book, err)) {
        rc = cc_fail(err, "Missing, changed or unverified archive file. Inspect its mapping again");
    } else if (cc_active_job && cc_active_job->inspection) {
        struct cc_inspection *reply = cc_active_job->inspection;
        reply->live_path = full;
        /* Retain only the checked identity, never a pointer into the closing book. */
        reply->file.kind = record->kind;
        reply->file.key = record->key;
        reply->file.verified = record->verified;
        full = NULL;
    } else {
        field(full, strlen(full));
        fputc('\n', cc_output());
    }
    free(full);
    free(dir);
    cc_book_close(&book);
    return rc;
}

/* A detached .ccr file alone cannot designate a payload root. For a
 * pending import, match the checked index through the target descriptor
 * before and after the read, without renaming or activating anything. */
static bool attached_import(const struct cc_book *book, int root, const char *target)
{
    int control = openat(root, CC_CONTROL, CC_DIR_FLAGS);
    if (control < 0)
        return false;
    int index_fd = openat(control, UNCHECKED, CC_READ_FLAGS);
    bool same = index_fd >= 0 && cc_same_object(index_fd, book->db) && cc_bound(root, target);
    if (index_fd >= 0)
        close(index_fd);
    close(control);
    return same;
}

struct live_check {
    const struct cc_operation *op;
    const char *result;
};

static const char *check_mapping(int root, const struct cc_operation *op)
{
    if (op->state != CC_COMPLETE)
        return "pending";
    struct cc_error problem = {0};
    enum cc_check_reason reason;
    if (!cc_verify_observation(root, op->item.dest, &op->item.origins->entry, true, &reason,
                               &problem))
        return "matched";
    switch (reason) {
    case CC_CHECK_ACCESS:
        return "inaccessible";
    case CC_CHECK_BYTES:
        return op->item.origins->entry.kind == CC_DIR ? "type" : "content";
    case CC_CHECK_METADATA:
        return "metadata";
    default:
        return "unstable";
    }
}

int cc_archive_names(const char *target, const char *uuid, const char *folder,
                     uint64_t offset, uint64_t limit, const char *identity, struct cc_error *err)
{
    struct live_check seen[100];
    size_t checked = 0, failed = 0;
    if (identity && (!*uuid || !limit || limit > sizeof(seen) / sizeof(*seen)))
        return cc_fail(err, "Choose one original source and 1 to 100 names to verify");
    if ((*folder && !cc_valid_path(folder)) || limit > 10000) {
        return cc_fail(err, "Choose a valid original folder and up to 10000 rows");
    }
    char *inactive = cc_join(target, CC_CONTROL "/" UNCHECKED);
    struct stat status;
    bool unchecked = inactive && !lstat(inactive, &status) && S_ISREG(status.st_mode);
    struct cc_book book;
    int rc = cc_book_snapshot(&book, unchecked ? inactive : target, err);
    int root = book.root;
    if (!rc && identity) {
        if (strcmp(book.uuid, identity)) {
            rc = cc_fail(err, "Archive identity changed. Browse the original names again");
        } else if (unchecked) {
            root = open(target, CC_DIR_FLAGS);
            if (root < 0 || flock(root, LOCK_SH | LOCK_NB) || !attached_import(&book, root, target))
                rc = cc_fail(err, "Reconnect the archive with its unchecked index");
        } else if (root < 0) {
            rc = cc_fail(err, "A detached index cannot verify payloads. Select the archive root");
        }
    }
    size_t n = 0, cap = 0, length = strlen(folder);
    struct name *names = NULL;
    for (size_t i = 0; !rc && i < book.count; ++i) {
        const struct cc_operation *op = book.ops + i;
        if (cc_cancelled) {
            rc = cc_fail(err, "Archive browsing cancelled");
            break;
        }
        for (size_t j = 0; j < op->item.count; ++j) {
            const struct cc_origin *o = op->item.origins + j;
            const char *path = o->entry.path;
            if (*uuid && (strcmp(uuid, o->uuid) ||
                          (length && (strncmp(path, folder, length) || path[length] != '/')))) {
                continue;
            }
            const char *leaf = *uuid ? path + length + !!length : o->uuid;
            const char *slash = strchr(leaf, '/');
            if (n == cap) {
                size_t next = cap ? cap * 2 : 128;
                struct name *more = next > cap && next <= SIZE_MAX / sizeof(*more)
                                        ? realloc(names, next * sizeof(*more)) : NULL;
                if (!more) {
                    rc = cc_fail(err, "Cannot prepare archive names");
                    break;
                }
                names = more;
                cap = next;
            }
            names[n++] = (struct name){op, o, leaf, slash ? (size_t)(slash - leaf) : strlen(leaf),
                                      !*uuid || slash || o->entry.kind == CC_DIR,
                                      *uuid && !slash};
        }
    }
    if (!rc && n) {
        qsort(names, n, sizeof(*names), compare_name);
    }
    uint64_t count = 0;
    for (size_t i = 0; !rc && i < n; ++i) {
        const struct name *name = names + i;
        if (cc_cancelled) {
            rc = cc_fail(err, "Original name check cancelled");
            break;
        }
        if (i && !name->mapped && !compare_leaf(name, name - 1)) {
            continue;
        }
        if (count++ < offset || count - offset > limit) {
            continue;
        }
        const struct cc_operation *op = name->op;
        const char *state = unchecked || book.root < 0 ? "unchecked" :
                            op->state == CC_COMPLETE ? "recorded" : "pending";
        fprintf(cc_output(), "name\t%s\t%s\t", !*uuid ? "source" : name->directory ? "dir" : "file",
                name->origin->uuid);
        field(name->leaf, name->length);
        fputc('\t', cc_output());
        field(name->origin->label, strlen(name->origin->label));
        fputc('\t', cc_output());
        if (name->mapped) {
            field(op->item.dest, strlen(op->item.dest));
        }
        fprintf(cc_output(), "\t%s\t%" PRIu64 "\t%" PRIu64, state,
                name->directory ? 0 : name->origin->entry.key.size, op->completed);
        if (identity && name->mapped) {
            size_t k = 0;
            while (k < checked && seen[k].op != op)
                ++k;
            if (k == checked) {
                seen[k] = (struct live_check){op, check_mapping(root, op)};
                failed += strcmp(seen[k].result, "matched") != 0;
                ++checked;
            }
            fprintf(cc_output(), "\t%s", seen[k].result);
        }
        fputc('\n', cc_output());
    }
    if (!rc && (cc_cancelled || (identity && unchecked && !attached_import(&book, root, target))))
        rc = cc_fail(err, "Page check interrupted or target changed. Browse the archive again");
    if (!rc && !cc_snapshot_check(&book, err)) {
        fprintf(cc_output(), "page\t%" PRIu64 "\t%s", count, book.uuid);
        if (identity)
            fprintf(cc_output(), "\t%zu\t%zu", checked, failed);
        fputc('\n', cc_output());
        if (failed) {
            cc_fail(err, "Review the affected original names. No changes were made");
            rc = 2;
        }
    } else {
        rc = -1;
    }
    if (root >= 0 && root != book.root)
        close(root);
    cc_book_close(&book);
    free(inactive);
    free(names);
    return rc;
}
