#include "internal.h"

struct destination_binding {
    const char *expected;
    int target_fd;
    int (*bind)(const char *uuid, void *ctx, struct cc_error *err);
    void *ctx;
    cc_checkpoint_fn record;
    cc_donor_change_fn correct;
};

#ifndef _WIN32
#if defined(__linux__) || defined(__APPLE__)
#include <sys/xattr.h>
#endif

int cc_stage(int dir, char name[37], struct cc_error *err)
{
    if (cc_uuid(name, err)) {
        return -1;
    }
    int fd = openat(dir, name, O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC | O_RDWR, 0600);
    return fd < 0 ? cc_fail(err, "Cannot create private staging file: %s", strerror(errno)) : fd;
}

/* Unlink only a temporary name still bound to the exact file we created. */
int cc_discard(int dir, const char *name, int owned)
{
    int fd = cc_open_read(dir, name);
    if (fd < 0) {
        return -1;
    }
    bool ours = cc_same_object(fd, owned);
    close(fd);
    if (!ours || unlinkat(dir, name, 0) || cc_sync(dir)) {
        return -1;
    }
    return 0;
}

bool cc_under_parent(int root, const char *path, int fd)
{
    struct cc_parent parent;
    if (cc_walk_parent(root, path, false, &parent)) {
        return false;
    }
    bool ok = cc_same_object(fd, parent.fd);
    close(parent.fd);
    return ok;
}

static enum cc_donor_issue source_error(int code)
{
    if (code == EWOULDBLOCK || code == EAGAIN || code == EBUSY)
        return CC_DONOR_LOCKED;
    if (code == EACCES || code == EPERM)
        return CC_DONOR_ACCESS;
    if (code == ENODEV || code == ENXIO || code == ENOENT || code == ESTALE)
        return CC_DONOR_OFFLINE;
    return CC_DONOR_IO;
}

static int read_donor(struct cc_origin *o, int output, enum cc_donor_issue *reason,
                      struct cc_error *err)
{
    *reason = o->unavailable ? o->unavailable : CC_DONOR_OFFLINE;
    if (!o->live || !o->eligible) {
        return 2;
    }
    int root = open(o->live, CC_DIR_FLAGS);
    if (root < 0) {
        *reason = source_error(errno);
        return 2;
    }
    if (o->pinned_root_plus_one && !cc_same_object(root, o->pinned_root_plus_one - 1)) {
        close(root);
        return 2;
    }
    int input = cc_open_input(root, o->entry.path);
    if (input < 0) {
        int code = errno;
        *reason = source_error(code);
        if ((code == ENOENT || code == ENOTDIR || code == ELOOP) && cc_bound(root, o->live)) {
            o->observed_change = true;
            *reason = CC_DONOR_CHANGED;
        }
        close(root);
        return 2;
    }
    /* Skip staging syscalls for unavailable or ineligible aliases. */
    if (ftruncate(output, 0) || lseek(output, 0, SEEK_SET) < 0) {
        close(input);
        close(root);
        return cc_fail(err, "Cannot prepare staged transfer");
    }
    bool changed = false;
    int rc = cc_stream(input, output, &o->entry, &changed, err);
    if (rc == 2)
        *reason = source_error(errno);
    int current = cc_open_input(root, o->entry.path);
    int code = errno;
    if (!cc_bound(root, o->live)) {
        changed = false;
        *reason = CC_DONOR_OFFLINE;
        rc = rc < 0 ? rc : 2;
    } else if (current < 0) {
        changed = code == ENOENT || code == ENOTDIR || code == ELOOP;
        *reason = source_error(code);
        rc = rc < 0 ? rc : 2;
    } else {
        struct stat opened, named;
        if (fstat(input, &opened) || fstat(current, &named)) {
            changed = false;
            *reason = source_error(errno);
            rc = rc < 0 ? rc : 2;
        } else if (opened.st_dev != named.st_dev || opened.st_ino != named.st_ino) {
            changed = true;
            rc = rc < 0 ? rc : 2;
        }
    }
    if (changed)
        *reason = CC_DONOR_CHANGED;
    o->observed_change |= changed;
    if (current >= 0) {
        close(current);
    }
    close(input);
    close(root);
    return rc;
}

static int check_file(int fd, const struct cc_entry *approved, const char *path, bool apply,
                      enum cc_copy_issue *issue, struct cc_error *err)
{
    struct cc_error detail = {0};
    if (cc_verify_fd(fd, approved, &detail)) {
        *issue = CC_COPY_BYTES;
        return cc_fail(err, "Payload verification failed for %s. %s", path, detail.message);
    }
    if (cc_metadata(fd, approved, apply, &detail)) {
        *issue = CC_COPY_METADATA;
        return cc_fail(err, "Payload checked for %s. Metadata incomplete. %s", path,
                       detail.message);
    }
    return 0;
}

static int stage_file(struct cc_book *book, const struct cc_placement *p, size_t *id,
                      const struct destination_binding *binding, enum cc_copy_issue *issue,
                      struct cc_wait *wait, struct cc_error *err)
{
    const struct cc_entry *approved = &p->origins->entry;
    char name[37];
    int stage = -1;
    bool named = false;
#if defined(__linux__) && defined(O_TMPFILE) && defined(AT_EMPTY_PATH)
    /* Interrupted reads leave no ambiguous private file on supporting
     * filesystems. A verified, synchronized file gets a recovery link. */
    stage = openat(book->control, ".", O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
#endif
    if (stage < 0) {
        stage = cc_stage(book->control, name, err);
        if (stage < 0) {
            return -1;
        }
        named = true;
    }
    int rc = 2;
    bool keep = false;
    for (size_t i = 0; i < p->count; i++) {
        if (cc_cancelled) {
            rc = cc_fail(err, "Copy interrupted while selecting a donor");
            break;
        }
        struct cc_origin *origin = p->origins + i;
        enum cc_donor_issue reason;
        rc = read_donor(origin, stage, &reason, err);
        /* Keep the first strongest eligible observation. An offline alias
         * must not hide a changed file or a lock on the connected disk. */
        if (rc == 2 && origin->eligible && reason > wait->reason) {
            wait->reason = reason;
            for (size_t j = 0; j < sizeof(wait->index); ++j)
                wait->index[j] = (uint8_t)((uint32_t)i >> (8 * j));
        }
        /* An alternate may take hours to read. Reconcile this observation
         * first, then recheck the pinned archive after the owner's I/O. */
        if (origin->observed_change && binding && binding->correct &&
            (binding->correct(origin, binding->ctx, err) || cc_book_check(book, err))) {
            rc = -1;
            break;
        }
        if (rc == 2) {
            continue;
        }
        if (rc < 0) {
            break;
        }
        if (cc_sync(stage)) {
            rc = cc_fail(err, "Cannot synchronize staged payload: %s", p->dest);
            break;
        }
        if (check_file(stage, approved, p->dest, true, issue, err)) {
            rc = -1;
            break;
        }
#if defined(__linux__) && defined(O_TMPFILE) && defined(AT_EMPTY_PATH)
        if (!named) {
            if (cc_uuid(name, err) || linkat(stage, "", book->control, name, AT_EMPTY_PATH)) {
                rc = cc_fail(err, "Cannot create a private recovery link");
                break;
            }
            named = true;
        }
#endif
        if (cc_sync(stage) || cc_sync(book->control)) {
            rc = cc_fail(err, "Cannot synchronize staged metadata");
            break;
        }
        /* Missing or changed donors are a project-level wait. Only admit
         * a new intent when a fully verified staging file exists. */
        if (*id == SIZE_MAX && cc_intent(book, p, id, err)) {
            rc = -1;
            break;
        }
        /* From here on a failed commit may already be visible. Retain the
         * private link for reconciliation, including ambiguous I/O errors. */
        keep = true;
        rc = cc_ready(book, *id, (uint32_t)(i + 1), name, err);
        break;
    }
    if (named && !keep && cc_discard(book->control, name, stage)) {
        rc = cc_fail(err, "Staging file needs review: %s", name);
    }
    close(stage);
    return rc;
}

static int publish(struct cc_book *book, size_t id, const struct cc_parent *parent,
                   enum cc_copy_issue *issue, struct cc_error *err)
{
    struct cc_operation *op = book->ops + id;
    const struct cc_entry *approved = &op->item.origins->entry;
    const char *path = op->item.dest;
    int rc = -1, stage = -1, final = -1;
    if (cc_cancelled || cc_book_check(book, err) ||
        !cc_under_parent(book->root, path, parent->fd)) {
        return cc_fail(err, "Interrupted or redirected before publication: %s", path);
    }
    if (*op->stage) {
        stage = cc_open_read(book->control, op->stage);
        if (stage < 0) {
            cc_fail(err, "Staging file unavailable: %s", path);
            goto done;
        }
        if (check_file(stage, approved, path, false, issue, err)) {
            goto done;
        }
        /* Keep the private link until the durable completion record. A
         * restarted job can then distinguish its output from a name race. */
        if (linkat(book->control, op->stage, parent->fd, parent->leaf, 0) && errno != EEXIST) {
            cc_fail(err, "Exclusive publication failed: %s (%s)", path, strerror(errno));
            goto done;
        }
    }
    final = cc_open_input(book->root, path);
    if (final < 0 || (stage >= 0 && !cc_same_object(stage, final))) {
        cc_fail(err, "Uncertain publication or conflicting name: %s", path);
        goto done;
    }
    if (check_file(final, approved, path, false, issue, err)) {
        goto done;
    }
    if (cc_sync(parent->fd) || !cc_under_parent(book->root, path, parent->fd)) {
        cc_fail(err, "Cannot confirm publication under the approved parent: %s", path);
        goto done;
    }
    if (cc_complete(book, id, err)) {
        goto done;
    }
    if (stage >= 0 && cc_discard(book->control, op->stage, final)) {
        cc_fail(err, "Published safely, staging cleanup requires review: %s", path);
        goto done;
    }
    rc = 0;
done:
    if (stage >= 0) {
        close(stage);
    }
    if (final >= 0) {
        close(final);
    }
    return rc;
}

static int copy_file(struct cc_book *book, size_t id, const struct cc_placement *p,
                     const struct destination_binding *binding, enum cc_copy_issue *issue,
                     struct cc_wait *wait, struct cc_error *err)
{
    struct cc_operation *op = id == SIZE_MAX ? NULL : book->ops + id;
    if (op && op->state == CC_COMPLETE) {
        if (*op->stage) {
            struct stat s;
            if (!fstatat(book->control, op->stage, &s, AT_SYMLINK_NOFOLLOW)) {
                int final = cc_open_input(book->root, p->dest);
                bool ok = final >= 0 && !cc_discard(book->control, op->stage, final);
                if (final >= 0) {
                    close(final);
                }
                if (!ok) {
                    return cc_fail(err, "Cannot confirm ownership of %s", op->stage);
                }
            } else if (errno != ENOENT) {
                return cc_fail(err, "Cannot inspect staged output");
            }
        }
        return 0;
    }
    if (!op || op->state == CC_INTENT) {
        int fd = cc_open_input(book->root, p->dest);
        if (fd >= 0) {
            const struct cc_entry *e = &p->origins->entry;
            bool reuse = !check_file(fd, e, p->dest, false, issue, err);
            close(fd);
            if (!reuse || (id == SIZE_MAX && cc_intent(book, p, &id, err)) ||
                cc_ready(book, id, 0, "", err)) {
                return -1;
            }
        } else {
            if (errno != ENOENT) {
                return cc_fail(err, "Destination inaccessible: %s", p->dest);
            }
            int rc = stage_file(book, p, &id, binding, issue, wait, err);
            if (rc < 0 && *issue == CC_COPY_UNCERTAIN) {
                *issue = CC_COPY_STAGE;
            }
            if (rc) {
                return rc;
            }
        }
    }
    struct cc_parent parent;
    if (cc_book_check(book, err) || cc_walk_parent(book->root, p->dest, true, &parent)) {
        return cc_fail(err, "Cannot create or confirm destination parent: %s", p->dest);
    }
    int rc = publish(book, id, &parent, issue, err);
    if (rc && *issue == CC_COPY_UNCERTAIN) {
        *issue = CC_COPY_PUBLISH;
    }
    for (const struct cc_event *event = book->events; !rc && event; event = event->next) {
        if (!*event->to && !strcmp(event->from, p->dest)) {
            rc = cc_parent_time(book, parent.fd, p->dest, err);
            break;
        }
    }
    close(parent.fd);
    return rc;
}

struct new_directory {
    dev_t device;
    ino_t inode;
    size_t id;
    const char *path;
    bool waiting;
    bool marked;
    size_t plan_index;
};

/* A process-local inode check alone cannot prove ownership after a restart.
 * Bind a randomly named, temporary xattr to the durably recorded READY
 * operation. Never claim an existing directory merely because it is 0700. */
#define CC_MARK "user.ccurate.pending."

enum mark_operation { create_mark, check_mark, remove_mark };

static int directory_mark(int fd, const char *token, enum mark_operation action)
{
#if defined(__linux__) || defined(__APPLE__)
    char name[sizeof(CC_MARK) + 36];
    memcpy(name, CC_MARK, sizeof(CC_MARK) - 1);
    memcpy(name + sizeof(CC_MARK) - 1, token, 37);
    if (action == create_mark) {
#ifdef __APPLE__
        int rc = fsetxattr(fd, name, token, 36, 0, XATTR_CREATE);
#else
        int rc = fsetxattr(fd, name, token, 36, XATTR_CREATE);
#endif
        if (rc && (errno == ENOTSUP || errno == ENOSYS))
            return 1; /* Same-process completion only. */
        return rc;
    }
    char value[36];
#ifdef __APPLE__
    ssize_t n = fgetxattr(fd, name, value, sizeof(value), 0, 0);
#else
    ssize_t n = fgetxattr(fd, name, value, sizeof(value));
#endif
    if (n != 36 || memcmp(value, token, 36))
        return -1;
    if (action == check_mark)
        return 0;
#ifdef __APPLE__
    return fremovexattr(fd, name, 0);
#else
    return fremovexattr(fd, name);
#endif
#else
    (void)fd;
    (void)token;
    return action == create_mark ? 1 : -1;
#endif
}

bool cc_pending_directory(int fd, const struct cc_operation *op)
{
    struct stat s;
    return op && op->state == CC_READY && op->item.origins->entry.kind == CC_DIR && *op->stage &&
           !fstat(fd, &s) && S_ISDIR(s.st_mode) && (s.st_mode & 07777) == 0700 &&
           s.st_uid == geteuid() && !directory_mark(fd, op->stage, check_mark);
}

static int directory(struct cc_book *book, size_t id, struct new_directory *created, size_t *count,
                     int checked_parent, struct cc_error *err)
{
    struct cc_operation *op = &book->ops[id];
    if (op->state == CC_COMPLETE) {
        return 0;
    }
    if (op->state == CC_INTENT) {
        char token[37];
        if (cc_uuid(token, err) || cc_ready(book, id, 0, token, err))
            return -1;
    }
    const char *path = op->item.dest;
    struct cc_parent parent;
    if (cc_book_check(book, err) || cc_walk_parent(book->root, path, checked_parent < 0, &parent)) {
        return cc_fail(err, "Cannot access directory parent for %s", path);
    }
    if (checked_parent >= 0 && (cc_cancelled || !cc_same_object(parent.fd, checked_parent) ||
                                !cc_under_parent(book->root, path, parent.fd))) {
        close(parent.fd);
        return cc_fail(err, "Parent changed or folder creation cancelled");
    }
    bool made = !mkdirat(parent.fd, parent.leaf, 0700);
    int fd = made || errno == EEXIST ? openat(parent.fd, parent.leaf, CC_DIR_FLAGS) : -1;
    int rc = -1;
    struct stat s;
    if (fd < 0 || !cc_under_parent(book->root, path, parent.fd) || fstat(fd, &s) || cc_sync(fd) ||
        cc_sync(parent.fd)) {
        cc_fail(err, "Cannot confirm directory creation: %s", path);
    } else if (made || cc_pending_directory(fd, op)) {
        int marked = made && *op->stage ? directory_mark(fd, op->stage, create_mark) : !*op->stage;
        if (marked < 0 || cc_sync(fd)) {
            cc_fail(err, "Cannot record pending directory ownership: %s", path);
        } else {
            created[(*count)++] =
                (struct new_directory){s.st_dev, s.st_ino, id, path, false, marked == 0, 0};
            rc = 0;
        }
    } else if (checked_parent >= 0) {
        cc_fail(err, "Destination occupied by an unconfirmed folder");
    } else if (!cc_metadata(fd, &op->item.origins->entry, false, err)) {
        rc = cc_complete(book, id, err);
    }
    if (fd >= 0) {
        close(fd);
    }
    close(parent.fd);
    return rc;
}

static int finish_directory(struct cc_book *book, const struct new_directory *d,
                            enum cc_copy_issue *issue, struct cc_error *err)
{
    const struct cc_operation *op = book->ops + d->id;
    const struct cc_placement *p = &op->item;
    int fd = cc_open_input(book->root, p->dest);
    struct stat s;
    if (fd < 0 || cc_book_check(book, err) || fstat(fd, &s) || !S_ISDIR(s.st_mode) ||
        s.st_dev != d->device || s.st_ino != d->inode ||
        (d->marked && directory_mark(fd, op->stage, remove_mark))) {
        if (fd >= 0) {
            close(fd);
        }
        return cc_fail(err, "Cannot confirm directory or selected metadata: %s", p->dest);
    }
    if (cc_metadata(fd, &p->origins->entry, true, err) || cc_sync(fd)) {
        if (issue) {
            *issue = CC_COPY_METADATA;
        }
        /* For example, ENOSPC can interrupt final attributes after removal
         * of the private marker. Only reclaim the exact directory we pinned
         * above. If the marker cannot be made durable, fail closed. */
        int named = cc_open_input(book->root, p->dest);
        bool retry = d->marked && named >= 0 && cc_same_object(fd, named) &&
                     !cc_book_check(book, err) && !fchmod(fd, 0700) &&
                     !directory_mark(fd, op->stage, create_mark) && !cc_sync(fd);
        if (named >= 0)
            close(named);
        close(fd);
        return cc_fail(err, "Directory metadata incomplete for %s. %s", p->dest,
                       retry ? "Check storage and resume" : "Manual review required");
    }
    int current = cc_open_input(book->root, p->dest);
    bool stable = current >= 0 && cc_same_object(fd, current);
    if (current >= 0)
        close(current);
    close(fd);
    if (!stable)
        return cc_fail(err, "Directory replaced during finalization: %s", p->dest);
    return cc_complete(book, d->id, err);
}

/* Physical New folder never creates ancestors or adopts an unmarked
 * occupant. Keep the existing marker through parent metadata recovery. */
int cc_write_folder(struct cc_book *book, size_t id, int parent, struct cc_error *err)
{
    struct new_directory created;
    size_t count = 0;
    if (id >= book->count || book->ops[id].item.count || parent < 0) {
        return cc_fail(err, "Invalid physical folder request");
    }
    if (directory(book, id, &created, &count, parent, err) || !count ||
        cc_parent_time(book, parent, created.path, err) || finish_directory(book, &created, NULL, err)) {
        return -1;
    }
    return cc_book_check(book, err);
}

static int directory_order(const void *x, const void *y)
{
    const struct cc_placement *const *a = x, *const *b = y;
    return strcmp((*a)->dest, (*b)->dest);
}

/* created[] is a subsequence of directories sorted by destination. Mark
 * just the strict ancestors of a waiting file. Other subtrees can finish. */
static void defer_parents(struct new_directory *created, size_t count, const char *path)
{
    for (const char *slash = strchr(path, '/'); count && slash; slash = strchr(slash + 1, '/')) {
        size_t len = slash - path;
        size_t lo = 0, hi = count;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            int cmp = strncmp(created[mid].path, path, len);
            if (!cmp && !created[mid].path[len]) {
                created[mid].waiting = true;
                break;
            }
            if (cmp < 0)
                lo = mid + 1;
            else
                hi = mid;
        }
    }
}

static void count_record(struct cc_checkpoint *t, const struct cc_operation *op)
{
    const struct cc_entry *e = &op->item.origins->entry;
    if (e->kind == CC_DIR) {
        t->folders++;
    } else if (op->supplier) {
        t->copied++;
        t->copied_bytes += e->key.size;
    } else {
        t->reused++;
        t->reused_bytes += e->key.size;
    }
}

static bool complete(const struct cc_book *book, size_t id)
{
    return id < book->count && book->ops[id].state == CC_COMPLETE;
}

static void record_state(struct cc_checkpoint *t, size_t index, enum cc_record_state state)
{
    t->row = index;
    if (t->map) {
        size_t shift = 2 * (index % 4);
        uint8_t *byte = &t->map[index / 4];
        *byte = (uint8_t)((*byte & ~(3u << shift)) | ((unsigned)state << shift));
    }
}

static void record_new(const struct destination_binding *binding, struct cc_checkpoint *t,
                       const struct cc_book *book, size_t id, size_t index, bool prior)
{
    if (binding && binding->record && !prior && complete(book, id)) {
        record_state(t, index, CC_FINISHED);
        t->supplied = book->ops[id].supplier != 0;
        count_record(t, book->ops + id);
        binding->record(t, binding->ctx);
    }
}

static int run(const char *target, const struct cc_placement *items, size_t n, bool execute,
               const struct destination_binding *binding, struct cc_error *err)
{
    int rc = -1;
    const struct cc_placement **dirs = NULL;
    struct new_directory *created = NULL;
    size_t num_dirs = 0, made = 0;
    struct cc_checkpoint tally = {.phase = CC_COPYING};
    bool tracking = false;
    size_t wait_capacity = 0;
    size_t *ids = calloc(n ? n : 1, sizeof(*ids));
    if (!ids) {
        return cc_fail(err, "Insufficient memory for transfer plan");
    }
    struct cc_book book;
    if (cc_book_open(&book, target, execute, err)) {
        goto done;
    }
    if (binding && (strcmp(binding->expected, book.uuid) ||
                    (binding->target_fd >= 0 && !cc_same_object(book.root, binding->target_fd)))) {
        cc_fail(err,
                "Destination changed since selection. Reconnect and verify the original target");
        goto done;
    }
    if (cc_inspect(&book, items, n, ids, err)) {
        goto done;
    }
    if (!execute) {
        rc = 0;
        goto done;
    }
    for (size_t i = 0; i < n; i++) {
        num_dirs += items[i].origins->entry.kind == CC_DIR;
    }
    if (num_dirs) {
        dirs = calloc(num_dirs, sizeof(*dirs));
        created = calloc(num_dirs, sizeof(*created));
        if (!dirs || !created) {
            cc_fail(err, "Cannot prepare directory metadata");
            goto done;
        }
        for (size_t i = 0, j = 0; i < n; i++) {
            if (items[i].origins->entry.kind == CC_DIR) {
                dirs[j++] = items + i;
            }
        }
        qsort(dirs, num_dirs, sizeof(*dirs), directory_order);
    }
    if (cc_book_create(&book, err)) {
        goto done;
    }
    /* Keep this descriptor and the directory lock across the durable
     * project acknowledgement. A failed binding leaves at most a new,
     * empty archive. Recheck the named root after the callback returns. */
    if (binding && (binding->bind(book.uuid, binding->ctx, err) || cc_book_check(&book, err))) {
        goto done;
    }
    if (binding && binding->record) {
        tracking = true;
        tally.map = calloc(n / 4 + !!(n % 4), 1);
        for (size_t i = 0; i < n; ++i) {
            if (complete(&book, ids[i])) {
                record_state(&tally, i, CC_FINISHED);
                count_record(&tally, book.ops + ids[i]);
            }
        }
        binding->record(&tally, binding->ctx);
    }
    for (size_t j = 0; j < num_dirs; j++) {
        size_t i = (size_t)(dirs[j] - items);
        if (cc_cancelled) {
            cc_fail(err, "Copy interrupted while creating directories");
            goto done;
        }
        bool prior = complete(&book, ids[i]);
        size_t before = made;
        if ((ids[i] == SIZE_MAX && cc_intent(&book, dirs[j], &ids[i], err)) ||
            directory(&book, ids[i], created, &made, -1, err)) {
            if (!prior) {
                record_state(&tally, i, CC_UNSETTLED);
            }
            goto done;
        }
        if (made > before) {
            created[before].plan_index = i;
        }
        record_new(binding, &tally, &book, ids[i], i, prior);
    }
    size_t waiting = 0, processed = 0;
    const char *first = NULL;
    for (size_t i = 0; i < n; i++) {
        if (cc_cancelled) {
            cc_fail(err, "Copy interrupted. Revalidate and resume to continue");
            goto done;
        }
        const struct cc_placement *p = items + i;
        if (p->origins->entry.kind == CC_DIR) {
            continue;
        }
        ++processed;
        if (processed == 1 || processed % 100 == 0 || processed == n - num_dirs)
            cc_progress("Verifying output %zu of %zu. Waiting for %zu.\n", processed, n - num_dirs,
                        waiting);
        size_t id = ids[i] == SIZE_MAX ? book.count : ids[i];
        bool prior = complete(&book, id);
        struct cc_wait wait = {.reason = CC_DONOR_REJECTED};
        int result = copy_file(&book, ids[i], p, binding, &tally.issue, &wait, err);
        if (result && !prior) {
            record_state(&tally, i, result == 2 ? CC_NEED_SOURCE : CC_UNSETTLED);
        }
        record_new(binding, &tally, &book, id, i, prior);
        p->origins->waiting = result == 2;
        if (result < 0) {
            goto done;
        }
        if (result == 2) {
            if (tracking && !prior) {
                if (tally.map && tally.n_waits == wait_capacity) {
                    size_t next = wait_capacity ? 2 * wait_capacity : 64;
                    struct cc_wait *list = next > wait_capacity && next <= SIZE_MAX / sizeof(*list)
                                               ? realloc(tally.waits, next * sizeof(*list))
                                               : NULL;
                    if (list) {
                        tally.waits = list;
                        wait_capacity = next;
                    } else {
                        /* Local history is optional. Never publish a partial map. */
                        free(tally.map);
                        tally.map = NULL;
                    }
                }
                if (tally.map)
                    tally.waits[tally.n_waits++] = wait;
                binding->record(&tally, binding->ctx);
            }
            defer_parents(created, made, p->dest);
            if (!waiting) {
                first = p->dest;
            }
            waiting++;
        }
    }
    while (made) {
        struct new_directory *d = created + --made;
        if (cc_cancelled) {
            cc_fail(err, "Copy interrupted while finalizing directories");
            goto done;
        }
        if (!d->waiting) {
            bool prior = complete(&book, d->id);
            if (finish_directory(&book, d, &tally.issue, err)) {
                record_state(&tally, d->plan_index, CC_UNSETTLED);
                goto done;
            }
            record_new(binding, &tally, &book, d->id, d->plan_index, prior);
        } else {
            record_state(&tally, d->plan_index, CC_NEED_SOURCE);
            if (tracking)
                binding->record(&tally, binding->ctx);
        }
    }
    if (cc_book_check(&book, err)) {
        goto done;
    }
    if (waiting) {
        cc_fail(err, "Waiting for a verified source for %zu output(s), starting with %s", waiting,
                first);
        rc = 2;
    } else {
        rc = 0;
    }
done:
    if (tracking) {
        int stop = cc_cancelled;
        if (stop && rc < 0) {
            tally.issue = CC_COPY_UNCERTAIN;
            if (err) {
                struct cc_error detail = *err;
                cc_fail(err, "Copy %s. %s", stop == CC_STOP_CANCEL ? "cancelled" : "paused",
                        detail.message);
            }
        }
        tally.phase = !rc ? CC_RECORDED : rc == 2 ? CC_WAITING :
                      stop == CC_STOP_CANCEL ? CC_CANCELLED : stop ? CC_PAUSED : CC_ATTENTION;
        binding->record(&tally, binding->ctx);
    }
    /* A cancelled run keeps its private directories pending for the next
     * invocation, even when some children have already been published. */
    cc_book_close(&book);
    free(tally.map);
    free(tally.waits);
    free(created);
    free(dirs);
    free(ids);
    return rc;
}
#else
static int run(const char *target, const struct cc_placement *items, size_t n, bool execute,
               const struct destination_binding *binding, struct cc_error *err)
{
    (void)target;
    (void)items;
    (void)n;
    (void)execute;
    (void)binding;
    return cc_fail(err, "Windows publication guarantees have not been verified");
}
#endif

int cc_preflight(const char *target, const struct cc_placement *items, size_t n,
                 struct cc_error *err)
{
    return run(target, items, n, false, NULL, err);
}

int cc_preflight_bound(const char *target, const struct cc_placement *items, size_t n,
                       const char *expected, int target_fd, struct cc_error *err)
{
    if (!expected || target_fd < 0) {
        return cc_fail(err, "Missing destination binding");
    }
    const struct destination_binding binding = {.expected = expected, .target_fd = target_fd};
    return run(target, items, n, false, &binding, err);
}

int cc_execute(const char *target, const struct cc_placement *items, size_t n, struct cc_error *err)
{
    return run(target, items, n, true, NULL, err);
}

int cc_execute_bound(const char *target, const struct cc_placement *items, size_t n,
                     const char *expected, int target_fd,
                     int (*bind)(const char *uuid, void *ctx, struct cc_error *err), void *ctx,
                     struct cc_error *err)
{
    return cc_execute_tracked(target, items, n, expected, target_fd, bind, NULL, NULL, ctx, err);
}

int cc_execute_tracked(const char *target, const struct cc_placement *items, size_t n,
                       const char *expected, int target_fd,
                       int (*bind)(const char *uuid, void *ctx, struct cc_error *err),
                       cc_checkpoint_fn record, cc_donor_change_fn correct, void *ctx,
                       struct cc_error *err)
{
    if (!expected || !bind || target_fd < -1) {
        return cc_fail(err, "Missing destination binding");
    }
    const struct destination_binding binding = {expected, target_fd, bind, ctx, record, correct};
    return run(target, items, n, true, &binding, err);
}
