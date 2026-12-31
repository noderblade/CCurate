#include "internal.h"

#ifndef _WIN32
#include <dirent.h>
#include <sys/statvfs.h>

int cc_transfer_order(const char *a, const char *b)
{
    /* Sort descendants immediately after their parent, even before "foo!". */
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;
    while (*p && *p == *q) {
        p++;
        q++;
    }
    int left = *p == '/' ? 1 : (*p ? *p + 1 : 0);
    int right = *q == '/' ? 1 : (*q ? *q + 1 : 0);
    return left - right;
}

static int by_name(const void *x, const void *y)
{
    const struct cc_placement *const *a = x, *const *b = y;
    return cc_transfer_order((*a)->dest, (*b)->dest);
}

static int by_origin(const void *x, const void *y)
{
    const struct cc_origin *const *a = x, *const *b = y;
    int cmp = strcmp((*a)->uuid, (*b)->uuid);
    return cmp ? cmp : cc_transfer_order((*a)->entry.path, (*b)->entry.path);
}

/* Original paths must also form a restorable tree per source. Repeated
 * empty files and directories may project the same fact to several names. */
int cc_check_originals(const struct cc_placement **list, size_t n, struct cc_error *err)
{
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        if (list[i]->count > SIZE_MAX - count)
            return cc_fail(err, "Too many original paths");
        count += list[i]->count;
    }
    if (!count) {
        return 0;
    }
    const struct cc_origin **all = calloc(count, sizeof(*all));
    if (!all)
        return cc_fail(err, "Cannot validate original paths");
    size_t pos = 0;
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < list[i]->count; j++)
            all[pos++] = list[i]->origins + j;
    qsort(all, count, sizeof(*all), by_origin);
    int rc = 0;
    for (size_t i = 1; i < count; i++) {
        if (strcmp(all[i - 1]->uuid, all[i]->uuid))
            continue;
        const struct cc_entry *a = &all[i - 1]->entry, *b = &all[i]->entry;
        size_t len = strlen(a->path);
        if (strncmp(a->path, b->path, len))
            continue;
        if ((!b->path[len] && ((a->kind == CC_FILE && a->key.size) || !cc_same_record(a, b))) ||
            (b->path[len] == '/' && a->kind != CC_DIR)) {
            rc = cc_fail(err, "Conflicting original paths on %s: %s", all[i]->uuid, b->path);
            break;
        }
    }
    free(all);
    return rc;
}

static int by_content(const void *x, const void *y)
{
    const struct cc_placement *const *a = x, *const *b = y;
    return cc_key_cmp(&(*a)->origins->entry.key, &(*b)->origins->entry.key);
}

int cc_check_unique(const struct cc_placement **list, size_t n, struct cc_error *err)
{
    qsort(list, n, sizeof(*list), by_content);
    for (size_t i = 1; i < n; i++) {
        const struct cc_entry *a = &list[i - 1]->origins->entry;
        const struct cc_entry *b = &list[i]->origins->entry;
        if (a->kind == CC_FILE && b->kind == CC_FILE && a->key.size &&
            !cc_key_cmp(&a->key, &b->key)) {
            return cc_fail(err, "Repeated nonempty output: %s and %s", list[i - 1]->dest,
                           list[i]->dest);
        }
    }
    qsort(list, n, sizeof(*list), by_name);
    for (size_t i = 1; i < n; i++) {
        size_t len = strlen(list[i - 1]->dest);
        if (!strncmp(list[i - 1]->dest, list[i]->dest, len) &&
            (!list[i]->dest[len] ||
             (list[i]->dest[len] == '/' && list[i - 1]->origins->entry.kind != CC_DIR))) {
            return cc_fail(err, "Conflicting output paths: %s and %s", list[i - 1]->dest,
                           list[i]->dest);
        }
    }
    return 0;
}

struct existing {
    struct cc_key key;
    char *path;
};

struct inventory {
    struct existing *files;
    size_t count, cap;
    cc_observe_fn observe;
    void *context;
};

static int compare_file(const void *x, const void *y)
{
    const struct existing *a = x, *b = y;
    return cc_key_cmp(&a->key, &b->key);
}

static int remember(struct inventory *inv, int fd, char *path, struct cc_error *err)
{
    if (inv->count == inv->cap) {
        size_t cap = inv->cap ? inv->cap * 2 : 128;
        if (cap <= inv->cap || cap > SIZE_MAX / sizeof(*inv->files)) {
            return -1;
        }
        void *tmp = realloc(inv->files, cap * sizeof(*inv->files));
        if (!tmp) {
            return -1;
        }
        inv->files = tmp;
        inv->cap = cap;
    }
    struct existing *f = &inv->files[inv->count];
    if (!(inv->count % 100))
        cc_progress("Reading existing destination file %zu.\n", inv->count + 1);
    if (cc_hash_fd(fd, &f->key, err)) {
        return -1;
    }
    f->path = path;
    inv->count++;
    return 0;
}

/* Walk every user-visible entry, including ones unknown to provenance.
 * Refuse incomplete coverage, traversal through links, or changing files. */
static int visit(struct inventory *inv, int fd, const char *prefix, bool control, unsigned depth,
                 struct cc_error *err)
{
    struct stat start, end;
    int copy = openat(fd, ".", CC_DIR_FLAGS);
    DIR *dir = copy < 0 ? NULL : fdopendir(copy);
    if (!dir) {
        if (copy >= 0) {
            close(copy);
        }
        return cc_fail(err, "Cannot enumerate target directory: %s", prefix);
    }
    int rc = -1;
    if (depth > 512 || fstat(fd, &start)) {
        cc_fail(err, "Cannot inspect a deep or unreadable directory: %s", prefix);
        goto done;
    }
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (cc_cancelled) {
            cc_fail(err, "Destination inspection cancelled");
            break;
        }
        if (!entry) {
            if (errno || fstat(fd, &end) || !cc_unchanged(&start, &end)) {
                cc_fail(err, "Directory incomplete or changed: %s", prefix);
            } else {
                rc = 0;
            }
            break;
        }
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") ||
            (control && !depth && !strcmp(name, CC_CONTROL))) {
            continue;
        }
        char *path = cc_join(prefix, name);
        struct stat before, after;
        if (!path || fstatat(fd, name, &before, AT_SYMLINK_NOFOLLOW) ||
            !(S_ISDIR(before.st_mode) || S_ISREG(before.st_mode))) {
            cc_fail(err, "Unverified or unsafe target entry: %s/%s", prefix, name);
            free(path);
            break;
        }
        int child = cc_open_read(fd, name);
        bool is_dir = S_ISDIR(before.st_mode);
        bool known = child >= 0 && !fstat(child, &after) && cc_unchanged(&before, &after);
        int result = -1;
        if (known) {
            if (inv->observe)
                result = inv->observe(inv->context, child, path, &before, err);
            else
                result = is_dir ? 0 : remember(inv, child, path, err);
            if (is_dir && !result)
                result = visit(inv, child, path, control, depth + 1, err);
        }
        bool stable = known && !fstat(child, &after) && cc_unchanged(&before, &after) &&
                      !fstatat(fd, name, &after, AT_SYMLINK_NOFOLLOW) &&
                      cc_unchanged(&before, &after);
        if (child >= 0) {
            close(child);
        }
        if (!stable || (result && !is_dir && !inv->observe)) {
            cc_fail(err, "Unstable or unreadable target: %s", path);
        }
        if (result || is_dir || inv->observe) {
            free(path);
        }
        if (!stable || result) {
            break;
        }
    }
done:
    closedir(dir);
    return rc;
}

int cc_space(int root, uint64_t need, struct cc_error *err)
{
    struct statvfs v;
    if (fstatvfs(root, &v) || !v.f_frsize) {
        return cc_fail(err, "Cannot determine available destination space");
    }
    if (cc_active_job && v.f_bavail <= UINT64_MAX / v.f_frsize) {
        fprintf(cc_output(),
                "Payload bytes to write    %" PRIu64 "\nAvailable bytes    %" PRIu64 "\n", need,
                (uint64_t)v.f_bavail * v.f_frsize);
        fputs("Allow extra space for metadata, archive records and allocation rounding.\n",
              cc_output());
    }
    if (need / v.f_frsize + !!(need % v.f_frsize) > v.f_bavail) {
        return cc_fail(err, "Insufficient free space for %" PRIu64 " bytes", need);
    }
    return 0;
}

struct budget {
    uint64_t payload, rounded, block, attrs;
    size_t files, reuse, staged, dirs, completed;
};

static int missing(struct budget *budget, const struct cc_entry *e, struct cc_error *err)
{
    uint64_t padding = e->key.size % budget->block;
    if (padding) {
        padding = budget->block - padding;
    }
    if (e->key.size > UINT64_MAX - padding ||
        e->key.size + padding > UINT64_MAX - budget->rounded) {
        return cc_fail(err, "Requested space overflows");
    }
    budget->files++;
    budget->payload += e->key.size;
    budget->rounded += e->key.size + padding;
    return 0;
}

static int space_report(const struct cc_book *book, const struct cc_placement *items, size_t n,
                        const size_t *ids, const struct budget *budget, struct cc_error *err)
{
    uint64_t ledger;
    if (cc_ledger_growth(book, items, n, ids, budget->reuse, &ledger, err)) {
        return -1;
    }
    if (budget->rounded > UINT64_MAX - ledger) {
        return cc_fail(err, "Requested space overflows");
    }
    if (cc_active_job) {
        fprintf(cc_output(),
                "New files    %zu    /    Existing file matches    %zu    /    Staged    %zu\n"
                "Explicit directories    %zu    /    Already complete    %zu\n"
                "Selected attribute bytes    %" PRIu64 "\n"
                "Allocation unit    %" PRIu64 " bytes    /    Rounded payload    %" PRIu64 "\n"
                "Current ledger    %" PRIu64 " bytes\n"
                "Estimated ledger growth    %" PRIu64 " bytes\n"
                "Estimated rounded payload and records    %" PRIu64 " bytes\n",
                budget->files, budget->reuse, budget->staged, budget->dirs, budget->completed,
                budget->attrs, budget->block, budget->rounded, book->end, ledger,
                budget->rounded + ledger);
        fputs("Directory and filesystem metadata costs vary. Target attribute and hard-link "
              "support are confirmed during publication.\n", cc_output());
    }
    if (cc_space(book->root, budget->payload, err)) {
        return -1;
    }
    struct statvfs v;
    if (fstatvfs(book->root, &v) || !v.f_frsize || v.f_frsize != budget->block) {
        return cc_fail(err, "Review destination allocation size again");
    }
    uint64_t total = budget->rounded + ledger;
    if (total / v.f_frsize + !!(total % v.f_frsize) > v.f_bavail) {
        return cc_fail(err, "Insufficient space for estimated payload allocation and archive records");
    }
    return 0;
}

static void field(const char *text)
{
    while (*text) {
        unsigned char ch = *text++;
        if (ch < 32 || ch >= 127 || ch == '%') {
            fprintf(cc_output(), "%%%02X", ch);
        } else {
            fputc(ch, cc_output());
        }
    }
}

/* Collect independent path conflicts only after the inventory is complete.
 * A failed structural, identity or integrity check still stops immediately. */
static void blocker(size_t *count, const char *path, const struct cc_error *problem,
                    struct cc_error *err)
{
    if (!(*count)++) {
        cc_fail(err, "%s", problem->message);
    }
    if (cc_active_job && *count <= 100) {
        fputs("blocked\t", cc_output());
        field(path);
        fputc('\t', cc_output());
        field(problem->message);
        fputc('\n', cc_output());
    }
}

static int check_path(struct cc_book *book, const struct cc_placement *p,
                      const struct cc_operation *op, const struct inventory *inv, struct budget *budget,
                      const char **proposal, struct cc_error *err)
{
    const struct cc_entry *e = &p->origins->entry;
    if (e->kind == CC_FILE && e->key.size && inv->count) {
        struct existing search = {.key = e->key};
        struct existing *match =
            bsearch(&search, inv->files, inv->count, sizeof(*match), compare_file);
        if (match && strcmp(match->path, p->dest)) {
            /* Only one unambiguous live match can be offered for a plan edit.
             * A ledger operation is immutable. A suggestion must never turn
             * into a successful preflight or authorize a different output. */
            if (proposal && cc_safe_dest(match->path) &&
                (match == inv->files || compare_file(match - 1, match)) &&
                (match + 1 == inv->files + inv->count || compare_file(match, match + 1))) {
                struct cc_error evidence = {0};
                if (!cc_verify_path(book->root, match->path, e, true, &evidence)) {
                    *proposal = match->path;
                }
            }
            return cc_fail(err, "Target already contains these bytes at %s", match->path);
        }
    }
    struct cc_parent parent;
    struct stat s;
    gid_t group;
    int rc = cc_restore_parent(book->root, p->dest, &parent, &group);
    if (!rc) {
        rc = fstatat(parent.fd, parent.leaf, &s, AT_SYMLINK_NOFOLLOW);
        if (rc && errno == ENOENT) {
            if (faccessat(parent.fd, ".", W_OK | X_OK, 0)) {
                close(parent.fd);
                return cc_fail(err, "Destination parent is not writable: %s", p->dest);
            }
            rc = 1;
        }
        close(parent.fd);
    }
    if (rc < 0) {
        return cc_fail(err, "Destination component conflict: %s", p->dest);
    }
    if (rc == 1) {
        if (!(e->meta_flags & CC_META_LOCAL_OWNER) && group != e->gid)
            return cc_fail(err, "Destination would assign group %u instead of %u for %s",
                           (unsigned)group, e->gid, p->dest);
        if (op && (op->state == CC_COMPLETE ||
                   (op->state == CC_READY && !*op->stage && e->kind == CC_FILE))) {
            return cc_fail(err, "Recorded output is missing: %s", p->dest);
        }
        if (e->kind == CC_FILE && !(op && op->state == CC_READY) && missing(budget, e, err)) {
            return -1;
        }
    } else {
        if ((e->kind == CC_DIR) != !!S_ISDIR(s.st_mode)) {
            return cc_fail(err, "Destination type conflict: %s", p->dest);
        }
        if (e->kind == CC_DIR) {
            int fd = cc_open_input(book->root, p->dest);
            bool match =
                fd >= 0 && (cc_pending_directory(fd, op) || !cc_metadata(fd, e, false, err));
            if (fd >= 0) {
                close(fd);
            }
            if (!match) {
                return cc_fail(err, "Directory metadata conflict: %s", p->dest);
            }
        }
        if (e->kind == CC_FILE) {
            if (op && op->state == CC_INTENT) {
                return cc_fail(err, "Unsettled output requires review: %s", p->dest);
            }
            int fd = cc_open_input(book->root, p->dest);
            bool ok = fd >= 0 && !cc_verify_fd(fd, e, err) && !cc_metadata(fd, e, false, err);
            if (fd >= 0) {
                close(fd);
            }
            if (!ok) {
                return cc_fail(err, "Target content or metadata conflict: %s", p->dest);
            }
            budget->reuse += !op;
            if (cc_active_job && !op && budget->reuse <= 100) {
                fputs("reuse\t", cc_output());
                field(p->dest);
                fputc('\n', cc_output());
            }
        }
    }
    if (e->kind == CC_FILE && op && op->state == CC_READY && *op->stage) {
        int stage = cc_open_read(book->control, op->stage);
        int output = rc == 0 ? cc_open_input(book->root, p->dest) : -1;
        bool ok = stage >= 0 && !cc_verify_fd(stage, e, err) &&
                  !cc_metadata(stage, e, false, err) &&
                  (rc || (output >= 0 && cc_same_object(stage, output)));
        if (stage >= 0) {
            close(stage);
        }
        if (output >= 0) {
            close(output);
        }
        if (!ok) {
            return cc_fail(err, "Publication ownership uncertain: %s", p->dest);
        }
    }
    return 0;
}

static int compare_stage(const void *x, const void *y)
{
    const struct cc_operation *const *a = x, *const *b = y;
    return strcmp((*a)->stage, (*b)->stage);
}

/* Never treat a foreign file as an internal copy simply because it resides
 * in the control directory. Retained publication links must refer to the
 * recorded payload. A crash before READY can require manual reconciliation. */
static int control_check(const struct cc_book *book, struct cc_error *err)
{
    if (book->control < 0) {
        return 0;
    }
    int fd = openat(book->control, ".", CC_DIR_FLAGS);
    DIR *dir = fd < 0 ? NULL : fdopendir(fd);
    if (!dir) {
        if (fd >= 0) {
            close(fd);
        }
        return cc_fail(err, "Cannot inspect destination control directory");
    }
    const struct cc_operation **list = NULL;
    size_t count = 0;
    int rc = -1;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            rc = errno ? cc_fail(err, "Incomplete control directory listing") : 0;
            break;
        }
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") || !strcmp(name, CC_LEDGER)) {
            continue;
        }
        if (!list) {
            list = calloc(book->count + 1, sizeof(*list));
            if (!list) {
                cc_fail(err, "Cannot validate staged files");
                break;
            }
            for (size_t i = 0; i < book->count; i++) {
                if (*book->ops[i].stage && book->ops[i].item.origins->entry.kind == CC_FILE) {
                    list[count++] = &book->ops[i];
                }
            }
            qsort(list, count, sizeof(*list), compare_stage);
        }
        const struct cc_operation **found = NULL;
        if (strlen(name) == 36) {
            struct cc_operation key = {0};
            const struct cc_operation *ptr = &key;
            memcpy(key.stage, name, 37);
            found = bsearch(&ptr, list, count, sizeof(*list), compare_stage);
        }
        if (!found) {
            cc_fail(err, "Unrecognized control file requires review: %s", name);
            break;
        }
        if ((*found)->state == CC_COMPLETE) {
            int final = cc_open_input(book->root, (*found)->item.dest);
            int stage = cc_open_read(book->control, name);
            bool ok = final >= 0 && stage >= 0 && cc_same_object(final, stage);
            if (final >= 0) {
                close(final);
            }
            if (stage >= 0) {
                close(stage);
            }
            if (!ok) {
                cc_fail(err, "Uncertain staged file ownership: %s", name);
                break;
            }
        }
    }
    free(list);
    closedir(dir);
    return rc;
}

int cc_visit_folder(int fd, const char *path, cc_observe_fn observe, void *ctx, struct cc_error *err)
{
    struct inventory inv = {.observe = observe, .context = ctx};
    return visit(&inv, fd, path, false, 0, err);
}

int cc_walk_target(struct cc_book *book, cc_observe_fn observe, void *ctx, struct cc_error *err)
{
    struct inventory inv = {.observe = observe, .context = ctx};
    if (!observe || control_check(book, err) || visit(&inv, book->root, "", book->db >= 0, 0, err))
        return -1;
    return cc_book_check(book, err);
}

static int inspect(struct cc_book *book, const struct cc_placement *items, size_t n, size_t *ids,
                   struct inventory *inv, const struct cc_placement **list, struct cc_error *err)
{
    struct statvfs v;
    if (fstatvfs(book->root, &v) || !v.f_frsize || (v.f_flag & ST_RDONLY)) {
        return cc_fail(err, "Cannot inspect available space or destination is read-only");
    }
    struct budget budget = {.block = v.f_frsize};
    const struct cc_origin *last = NULL;
    size_t local_owners = 0, log_only = 0, folders = 0;
    for (size_t i = 0; i < n; i++) {
        if (!cc_valid_placement(items + i)) {
            return cc_fail(err, "Unsafe path, unverified file or invalid approved placement");
        }
        const struct cc_entry *selected = &items[i].origins->entry;
        if (!items[i].count) {
            folders++;
        } else if (selected->meta_flags & CC_META_LOCAL_OWNER)
            local_owners++;
        else if (selected->uid != geteuid())
            return cc_fail(err, "Owner %u differs from the current user %u for %s", selected->uid,
                           (unsigned)geteuid(), items[i].dest);
        if (!cc_metadata_supported(selected))
            return cc_fail(err, "Unsupported selected mode or extended attributes: %s",
                           items[i].dest);
        if (selected->metadata_size > UINT64_MAX - budget.attrs) {
            return cc_fail(err, "Selected metadata total overflows");
        }
        budget.attrs += selected->metadata_size;
        budget.dirs += selected->kind == CC_DIR;
        log_only += cc_log_only(selected);
        list[i] = items + i;
        ids[i] = SIZE_MAX;
        for (size_t j = 0; j < items[i].count; j++) {
            const struct cc_origin *o = items[i].origins + j;
            if (last && last->root == o->root && last->live == o->live) {
                continue;
            }
            last = o;
            if (cc_overlap(book->path, o->live) || cc_overlap(book->path, o->root)) {
                return cc_fail(err, "Destination overlaps source %s", o->uuid);
            }
        }
    }
    if (cc_active_job && folders) {
        fprintf(cc_output(), "%zu new plan folders use local ownership and mode 0700.\n", folders);
    }
    if (cc_active_job && local_owners)
        fprintf(cc_output(), "Local ownership for %zu outputs. Original IDs stay in provenance.\n",
                local_owners);
    if (cc_active_job && log_only)
        fprintf(cc_output(), "Platform attributes kept only in provenance for %zu outputs.\n",
                log_only);
    qsort(list, n, sizeof(*list), by_name);
    size_t total = n;
    for (size_t i = 0; i < book->count; i++) {
        struct cc_operation *op = book->ops + i;
        const struct cc_placement *p = &op->item;
        const struct cc_placement **match = bsearch(&p, list, n, sizeof(*list), by_name);
        if (!match) {
            if (op->state != CC_COMPLETE) {
                return cc_fail(err, "Resume or reconcile the pending output %s first", p->dest);
            }
            list[total++] = p;
        } else if (!cc_same_approval(*match, p)) {
            return cc_fail(err, "Prior approval differs for %s", p->dest);
        } else {
            ids[*match - items] = i;
            budget.completed += op->state == CC_COMPLETE;
            budget.staged += op->state == CC_READY && op->item.origins->entry.kind == CC_FILE &&
                             *op->stage;
        }
    }
    if (cc_check_unique(list, total, err) || cc_check_originals(list, total, err) ||
        control_check(book, err) || visit(inv, book->root, "", book->db >= 0, 0, err)) {
        return -1;
    }
    if (inv->count) {
        qsort(inv->files, inv->count, sizeof(*inv->files), compare_file);
    }
    size_t problems = 0;
    for (size_t i = 1; i < inv->count; i++) {
        struct existing *file = inv->files + i;
        if (file->key.size && !compare_file(file - 1, file)) {
            struct cc_error problem = {0};
            cc_fail(&problem, "Existing duplicates on target: %s and %s", file[-1].path, file->path);
            blocker(&problems, file->path, &problem, err);
        }
    }
    for (size_t i = 0; i < book->count && !cc_cancelled; i++) {
        struct cc_operation *op = &book->ops[i];
        struct cc_error problem = {0};
        if (check_path(book, &op->item, op, inv, &budget, NULL, &problem)) {
            blocker(&problems, op->item.dest, &problem, err);
        }
    }
    for (size_t i = 0; i < n && !cc_cancelled; i++) {
        if (!(i % 100))
            cc_progress("Checking planned destination %zu of %zu.\n", i + 1, n);
        struct cc_error problem = {0};
        const char *proposal = NULL;
        const char **offer = cc_active_job && problems < 100 ? &proposal : NULL;
        if (ids[i] == SIZE_MAX &&
            check_path(book, items + i, NULL, inv, &budget, offer, &problem)) {
            blocker(&problems, items[i].dest, &problem, err);
            if (proposal) {
                fputs("propose-location\t", cc_output());
                field(items[i].dest);
                fputc('\t', cc_output());
                field(proposal);
                fputc('\n', cc_output());
            }
        }
    }
    if (cc_cancelled) {
        return cc_fail(err, "Destination inspection cancelled");
    }
    if (problems) {
        if (cc_active_job) {
            fprintf(cc_output(), "conflicts\t%zu\n", problems);
        }
        return -1;
    }
    if (space_report(book, items, n, ids, &budget, err) || cc_book_check(book, err)) {
        return -1;
    }
    return cc_cancelled ? cc_fail(err, "Destination inspection cancelled") : 0;
}

int cc_inspect(struct cc_book *book, const struct cc_placement *items, size_t n, size_t *ids,
               struct cc_error *err)
{
    if (!items || !n || n > SIZE_MAX / sizeof(*items) || n > SIZE_MAX - book->count) {
        return cc_fail(err, "Missing or invalid transfer plan");
    }
    struct inventory inv = {0};
    const struct cc_placement **list = calloc(n + book->count, sizeof(*list));
    if (!list) {
        return cc_fail(err, "Insufficient memory for transfer plan");
    }
    int rc = inspect(book, items, n, ids, &inv, list, err);
    for (size_t i = 0; i < inv.count; i++) {
        free(inv.files[i].path);
    }
    free(inv.files);
    free(list);
    return rc;
}
#endif
