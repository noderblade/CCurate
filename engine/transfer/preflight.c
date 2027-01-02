#include "internal.h"
#include "maintenance_internal.h"

#ifndef _WIN32
#include "ccurate/scratch.h"
#include "ccurate/review_reply.h"
#include "move_note.h"
#include "target_names.h"
#include <dirent.h>
#include <sys/statvfs.h>
#ifdef __linux__
#include <sys/vfs.h>
#elif defined(__APPLE__)
#include <sys/mount.h>
#endif
#if defined(__linux__) || defined(__APPLE__)
#include <sys/xattr.h>
#endif

struct existing {
    struct cc_key key;
    size_t offset;
    /* In-process evidence for this inspection only. No stat identifiers
     * enter the project or the ledger. */
    dev_t device;
    ino_t inode;
    struct timespec modified, changed;
};
#ifdef __APPLE__
#define CC_MTIME st_mtimespec
#define CC_CTIME st_ctimespec
#else
#define CC_MTIME st_mtim
#define CC_CTIME st_ctim
#endif

struct inventory {
    struct cc_target_names portable;
    struct cc_scratch rows, names;
    size_t used;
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

static int remember(struct inventory *inv, int fd, char *path, const struct stat *before, struct cc_error *err)
{
    if (inv->count == inv->cap) {
        size_t cap = inv->cap ? inv->cap * 2 : 128;
        if (cap <= inv->cap || cap > SIZE_MAX / sizeof(*inv->files)) {
            return -1;
        }
        void *tmp = cc_scratch_grow(&inv->rows, cap, sizeof(*inv->files));
        if (!tmp) {
            return -1;
        }
        inv->files = tmp;
        inv->cap = cap;
    }
    struct existing *f = &inv->files[inv->count];
    if (!(inv->count % 100))
        cc_progress("Reading existing destination file %zu.\n", inv->count + 1);
    if (!cc_read_guard(fd) || cc_hash_fd(fd, &f->key, err)) {
        return -1;
    }
    size_t length = strlen(path) + 1;
    if (length > SIZE_MAX - inv->used)
        return -1;
    if (inv->used + length > inv->names.bytes) {
        size_t cap = inv->names.bytes ? inv->names.bytes : 4096;
        while (cap < inv->used + length) {
            if (cap > SIZE_MAX / 2)
                return -1;
            cap *= 2;
        }
        if (!cc_scratch_grow(&inv->names, cap, 1))
            return -1;
    }
    f->offset = inv->used;
    memcpy((char *)inv->names.data + inv->used, path, length);
    inv->used += length;
    f->device = before->st_dev;
    f->inode = before->st_ino;
    f->modified = before->CC_MTIME;
    f->changed = before->CC_CTIME;
    inv->count++;
    return 0;
}

/* Walk every user-visible entry, including ones unknown to provenance.
 * Refuse incomplete coverage, traversal through links, or changing files. */
static int visit(struct inventory *inv, int fd, const char *prefix, bool control, unsigned depth,
                 enum cc_target_policy policy, struct cc_error *err)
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
        if (policy != CC_EXACT_NAMES && cc_existing_name(&inv->portable, path, err)) {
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
                result = is_dir ? 0 : remember(inv, child, path, &before, err);
            if (is_dir && !result) {
                enum cc_target_policy nested = policy;
                if (!inv->observe && !(cc_active_job && cc_active_job->portable_names)) {
                    nested = cc_restricted_names(child);
                    if (nested != policy)
                        cc_name_boundary(&inv->portable, path, nested);
                }
                result = visit(inv, child, path, control, depth + 1, nested, err);
            }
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
        free(path);
        if (!stable || result) {
            break;
        }
    }
done:
    closedir(dir);
    return rc;
}

static struct cc_preflight_review *preflight_reply(void)
{
    struct cc_review_reply *r = cc_active_job ? cc_active_job->review_reply : NULL;
    return r && r->kind == CC_REVIEW_PREFLIGHT ? &r->preflight : NULL;
}

void cc_target_conflicts(size_t count)
{
    struct cc_preflight_review *review = preflight_reply();
    if (review)
        review->conflicts = count;
    else if (cc_active_job)
        fprintf(cc_output(), "conflicts\t%zu\n", count);
}

int cc_space(int root, uint64_t need, struct cc_error *err)
{
    struct statvfs v;
    if (fstatvfs(root, &v) || !v.f_frsize) {
        return cc_fail(err, "Cannot determine available destination space");
    }
    if (cc_maintenance() && cc_maintenance()->kind == CC_MAINT_RESTORE) {
        struct cc_restore_reply *restore = &cc_maintenance()->restore;
        restore->space_known = v.f_bavail <= UINT64_MAX / v.f_frsize;
        if (restore->space_known)
            restore->available_bytes = (uint64_t)v.f_bavail * v.f_frsize;
    } else if (cc_active_job && !preflight_reply() && v.f_bavail <= UINT64_MAX / v.f_frsize) {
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
    dev_t staging_device;
    bool no_attrs;
};

/* Never create a "test file" during preflight. A reported limit or a
 * rejected read can rule out a target. Neither proves a write will work. */
static int target_support(const struct cc_book *book, struct budget *budget, struct cc_error *err)
{
    if (cc_move_outstanding(book->control))
        return cc_fail(err, "Open Archive → Manage files → Review interrupted move before copying");
    int stage = book->control >= 0 ? book->control : book->root;
    struct stat s;
    if (fstat(stage, &s) || faccessat(stage, ".", W_OK | X_OK, 0))
        return cc_fail(err, "The archive staging directory is not writable");
    budget->staging_device = s.st_dev;
    long limit = fpathconf(stage, _PC_LINK_MAX);
    bool no_links = limit >= 0 && limit < 2;
#if defined(__linux__) || defined(__APPLE__)
    struct statfs fs;
    if (!fstatfs(stage, &fs)) {
#ifdef __linux__
        unsigned long type = (unsigned long)fs.f_type & 0xffffffffUL;
        no_links |= type == 0x4d44 || type == 0x2011bab0; /* FAT and exFAT */
#else
        no_links |= !strcmp(fs.f_fstypename, "msdos") || !strcmp(fs.f_fstypename, "exfat");
#endif
    }
#ifdef __linux__
    ssize_t n = fgetxattr(stage, "user.ccurate.preflight", NULL, 0);
    bool readable = n >= 0 || errno == ENODATA;
#else
    ssize_t n = fgetxattr(stage, "user.ccurate.preflight", NULL, 0, 0, 0);
    bool readable = n >= 0 || errno == ENOATTR;
#endif
    budget->no_attrs = n < 0 && (errno == ENOTSUP || errno == ENOSYS);
#else
    bool readable = false;
#endif
    struct cc_preflight_review *review = preflight_reply();
    if (review) {
        review->link_limit = limit;
        review->no_attrs = budget->no_attrs;
        review->readable_attrs = readable;
    } else if (cc_active_job) {
        fputs("Target capabilities    /    Read-only inspection\n"
              "Archive lock    /    Acquired\n", cc_output());
        if (no_links)
            fputs("Hard links    /    Unsupported\n", cc_output());
        else if (limit > 1)
            fprintf(cc_output(), "Hard links    /    Reported limit %ld per file\n", limit);
        else
            fputs("Hard links    /    Limit unknown\n", cc_output());
        fprintf(cc_output(), "Extended attributes    /    %s\n",
                budget->no_attrs ? "Unsupported" : readable ? "Read interface available" : "Unknown");
        fputs("Link creation, attribute writes and synchronization are checked during copying.\n",
              cc_output());
    }
    if (no_links)
        return cc_fail(err, "Archive publication requires hard links. Choose a filesystem "
                            "with hard-link support such as ext4, XFS or Btrfs.");
    return 0;
}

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
    struct cc_preflight_review *review = preflight_reply();
    if (review) {
        review->files = budget->files;
        review->reuse = budget->reuse;
        review->staged = budget->staged;
        review->dirs = budget->dirs;
        review->completed = budget->completed;
        review->attrs = budget->attrs;
        review->block = budget->block;
        review->payload = budget->payload;
        review->rounded = budget->rounded;
        review->ledger = book->end;
        review->growth = ledger;
    } else if (cc_active_job) {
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
        fputs("Directory and filesystem metadata costs vary.\n", cc_output());
    }
    if (cc_space(book->root, budget->payload, err)) {
        return -1;
    }
    struct statvfs v;
    if (fstatvfs(book->root, &v) || !v.f_frsize || v.f_frsize != budget->block) {
        return cc_fail(err, "Review destination allocation size again");
    }
    if (review && v.f_bavail <= UINT64_MAX / v.f_frsize) {
        review->available = (uint64_t)v.f_bavail * v.f_frsize;
        review->space_known = true;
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
                    const struct cc_placement *item, bool recorded, const char *proposal,
                    struct cc_error *err)
{
    if (item) {
        const struct cc_origin *origin = item->count ? item->origins : NULL;
        const struct cc_entry *e = &item->origins->entry;
        enum cc_issue_action kind =
            e->kind == CC_FILE && e->key.size ? CC_ISSUE_FILE : CC_ISSUE_OTHER;
        cc_plan_issue(CC_PREFLIGHT, path, problem->message, origin ? origin->uuid : NULL,
                      origin ? e->path : NULL, recorded ? CC_ISSUE_RECORDED : kind, proposal);
    } else {
        /* Inventory duplicates and old ledger operations need not belong
         * to this plan, even when a new placement has the same name. */
        cc_issue(CC_PREFLIGHT, path, problem->message);
    }
    if (!(*count)++) {
        cc_fail(err, "%s", problem->message);
    }
    if (cc_active_job && cc_issue_preview(*count)) {
        fputs("blocked\t", cc_output());
        field(path);
        fputc('\t', cc_output());
        field(problem->message);
        fputc('\n', cc_output());
    }
}

/* The walk just read and hashed the entire file. Accept that evidence
 * only for the same stable object at the same path during this inspection.
 * Reopen by name after the metadata check as an independent identity check. */
static bool current_file(int root, const char *path, const struct cc_entry *e,
                         const struct existing *match, const struct stat *observed,
                         struct cc_error *err)
{
    int fd = cc_open_input(root, path);
    if (fd < 0)
        return false;
    struct stat now, after;
    bool ok = cc_read_guard(fd) && !fstat(fd, &now) && S_ISREG(now.st_mode) &&
              (!observed || cc_unchanged(observed, &now));
    if (ok && match) {
        ok = match->device == now.st_dev && match->inode == now.st_ino &&
             (uint64_t)now.st_size == match->key.size &&
             match->modified.tv_sec == now.CC_MTIME.tv_sec &&
             match->modified.tv_nsec == now.CC_MTIME.tv_nsec &&
             match->changed.tv_sec == now.CC_CTIME.tv_sec &&
             match->changed.tv_nsec == now.CC_CTIME.tv_nsec;
    } else if (ok) {
        ok = !cc_verify_fd(fd, e, err);
    }
    ok = ok && !cc_metadata(fd, e, false, err) && !fstat(fd, &after) &&
         cc_unchanged(&now, &after);
    int check = ok ? cc_open_input(root, path) : -1;
    ok = check >= 0 && !fstat(check, &after) && cc_unchanged(&now, &after);
    if (check >= 0)
        close(check);
    close(fd);
    return ok;
}

static int check_path(struct cc_book *book, const struct cc_placement *p,
                      const struct cc_operation *op, const struct inventory *inv, struct budget *budget,
                      const char **proposal, struct cc_error *err)
{
    const struct cc_entry *e = &p->origins->entry;
    const struct existing *match = NULL;
    if (e->kind == CC_FILE && e->key.size && inv->count) {
        struct existing search = {.key = e->key};
        match = bsearch(&search, inv->files, inv->count, sizeof(*match), compare_file);
        const char *found = match ? (const char *)inv->names.data + match->offset : NULL;
        if (match && strcmp(found, p->dest)) {
            /* Only one unambiguous live match can be offered for a plan edit.
             * A ledger operation is immutable. A suggestion must never turn
             * into a successful preflight or authorize a different output. */
            if (proposal) {
                if (!cc_safe_dest(found))
                    return cc_fail(err, "Existing match has an unsafe output path: %s", found);
                if ((match != inv->files && !compare_file(match - 1, match)) ||
                    (match + 1 != inv->files + inv->count && !compare_file(match, match + 1)))
                    return cc_fail(err, "Multiple existing files match these bytes. "
                                        "Resolve the duplicates before choosing a location.");
                struct cc_error evidence = {0};
                if (!current_file(book->root, found, e, match, NULL, &evidence))
                    return cc_fail(err, "Existing bytes match but identity or selected metadata "
                                        "could not be confirmed at %s", found);
                *proposal = found;
            }
            return cc_fail(err, "Target already contains these bytes at %s", found);
        }
    }
    struct cc_parent parent;
    struct stat s;
    gid_t group;
    struct cc_error naming = {0};
    int rc = cc_target_parent(book->root, p->dest, &parent, &group, &naming);
    if (rc < 0 && *naming.message)
        return cc_fail(err, "%s: %s", naming.message, p->dest);
    if (!rc) {
        rc = fstatat(parent.fd, parent.leaf, &s, AT_SYMLINK_NOFOLLOW);
        if (rc && errno == ENOENT) {
            if (faccessat(parent.fd, ".", W_OK | X_OK, 0)) {
                close(parent.fd);
                return cc_fail(err, "Destination parent is not writable: %s", p->dest);
            }
            rc = 1;
        }
    }
    if (rc == 1) {
        struct stat ancestor;
        if (fstat(parent.fd, &ancestor) || ancestor.st_dev != budget->staging_device) {
            close(parent.fd);
            return cc_fail(err, "This output crosses a filesystem boundary from the archive "
                                "staging area: %s", p->dest);
        }
        if (budget->no_attrs && cc_applied_attributes(e)) {
            close(parent.fd);
            return cc_fail(err, "This target lacks required extended attributes for %s", p->dest);
        }
    }
    if (parent.fd >= 0)
        close(parent.fd);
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
            bool directory_ok =
                fd >= 0 && (cc_pending_directory(fd, op) || !cc_metadata(fd, e, false, err));
            if (fd >= 0) {
                close(fd);
            }
            if (!directory_ok) {
                return cc_fail(err, "Directory metadata conflict: %s", p->dest);
            }
        }
        if (e->kind == CC_FILE) {
            if (op && op->state == CC_INTENT) {
                return cc_fail(err, "Unsettled output requires review: %s", p->dest);
            }
            if (!current_file(book->root, p->dest, e, match, &s, err)) {
                return cc_fail(err, "Target content or metadata conflict: %s", p->dest);
            }
            budget->reuse += !op;
            struct cc_preflight_review *review = preflight_reply();
            if (review && !op && review->examples < sizeof(review->matches) / sizeof(*review->matches)) {
                char *matched = strdup(p->dest);
                if (!matched)
                    return cc_fail(err, "Cannot retain existing output name");
                review->matches[review->examples++] = matched;
            } else if (!review && cc_active_job && !op && budget->reuse <= 100) {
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
    return visit(&inv, fd, path, false, 0, CC_EXACT_NAMES, err);
}

int cc_walk_target(struct cc_book *book, cc_observe_fn observe, void *ctx, struct cc_error *err)
{
    struct inventory inv = {.observe = observe, .context = ctx};
    if (!observe || control_check(book, err) ||
        visit(&inv, book->root, "", book->db >= 0, 0, CC_EXACT_NAMES, err))
        return -1;
    return cc_book_check(book, err);
}

/* cc_check_unique leaves the plan and ledger in tree order. Only the
 * insertion neighbours can occupy a new file path or block a parent. */
static bool conflicts_with_output(const struct cc_placement **list, size_t count,
                                  const char *path)
{
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (cc_transfer_order(list[mid]->dest, path) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    size_t len = strlen(path);
    if (lo < count && !strncmp(list[lo]->dest, path, len) &&
        (!list[lo]->dest[len] || list[lo]->dest[len] == '/'))
        return true;
    if (!lo || list[lo - 1]->origins->entry.kind == CC_DIR)
        return false;
    const char *parent = list[lo - 1]->dest;
    len = strlen(parent);
    return !strncmp(path, parent, len) && path[len] == '/';
}

static int inspect(struct cc_book *book, const struct cc_placement *items, size_t n, size_t *ids,
                   struct inventory *inv, const struct cc_placement **list, struct cc_error *err)
{
    struct statvfs v;
    if (fstatvfs(book->root, &v) || !v.f_frsize || (v.f_flag & ST_RDONLY)) {
        return cc_fail(err, "Cannot inspect available space or destination is read-only");
    }
    struct budget budget = {.block = v.f_frsize};
    if (target_support(book, &budget, err))
        return -1;
    const struct cc_origin *last = NULL;
    size_t local_owners = 0, log_only = 0, folders = 0, problems = 0;
    for (size_t i = 0; i < n; i++) {
        if (!cc_valid_placement(items + i)) {
            return cc_fail(err, "Unsafe path, unverified file or invalid approved placement");
        }
        const struct cc_entry *selected = &items[i].origins->entry;
        if (!items[i].count) {
            folders++;
        } else if (selected->meta_flags & CC_META_LOCAL_OWNER)
            local_owners++;
        if (!cc_metadata_supported(selected)) {
            struct cc_error problem = {0};
            if (!(selected->meta_flags & CC_META_LOCAL_OWNER) && selected->uid != geteuid())
                cc_fail(&problem, "Owner %u differs from the current user %u for %s",
                        selected->uid, (unsigned)geteuid(), items[i].dest);
            else
                cc_fail(&problem, "Unsupported selected mode or extended attributes: %s",
                        items[i].dest);
            blocker(&problems, items[i].dest, &problem, items + i, false, NULL, err);
        }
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
    if (problems) {
        cc_target_conflicts(problems);
        return -1;
    }
    struct cc_preflight_review *review = preflight_reply();
    if (review) {
        review->folders = folders;
        review->local_owners = local_owners;
        review->log_only = log_only;
    }
    if (cc_active_job && !review && folders) {
        fprintf(cc_output(), "%zu new plan folders use local ownership and mode 0700.\n", folders);
    }
    if (cc_active_job && !review && local_owners)
        fprintf(cc_output(), "Local ownership for %zu outputs. Original IDs stay in provenance.\n",
                local_owners);
    if (cc_active_job && !review && log_only)
        fprintf(cc_output(), "Platform attributes kept only in provenance for %zu outputs.\n",
                log_only);
    qsort(list, n, sizeof(*list), cc_placement_order);
    size_t total = n;
    for (size_t i = 0; i < book->count; i++) {
        struct cc_operation *op = book->ops + i;
        const struct cc_placement *p = &op->item;
        const struct cc_placement **match = bsearch(&p, list, n, sizeof(*list), cc_placement_order);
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
    inv->portable.policy = cc_active_job && cc_active_job->portable_names
                               ? CC_PORTABLE_NAMES : cc_restricted_names(book->root);
    /* Name checks use the plan pointers first and ledger-only rows last.
     * cc_check_unique subsequently sorts the merged table in place. */
    if (control_check(book, err) ||
        visit(inv, book->root, "", book->db >= 0, 0, inv->portable.policy, err) ||
        cc_check_names(&inv->portable, items, list, n, total, ids, err)) {
        return -1;
    }
    cc_target_names_clear(&inv->portable);
    if (cc_check_unique(list, total, err) || cc_check_originals(list, total, err)) {
        return -1;
    }
    if (inv->count) {
        qsort(inv->files, inv->count, sizeof(*inv->files), compare_file);
    }
    for (size_t i = 1; i < inv->count; i++) {
        struct existing *file = inv->files + i;
        if (file->key.size && !compare_file(file - 1, file)) {
            struct cc_error problem = {0};
            const char *names = inv->names.data;
            cc_fail(&problem, "Existing duplicates on target: %s and %s",
                    names + file[-1].offset, names + file->offset);
            blocker(&problems, names + file->offset, &problem, NULL, false, NULL, err);
        }
    }
    for (size_t i = 0; i < book->count && !cc_cancelled; i++) {
        struct cc_operation *op = &book->ops[i];
        struct cc_error problem = {0};
        if (check_path(book, &op->item, op, inv, &budget, NULL, &problem)) {
            /* The merged, sorted list retains the plan pointer only for
             * matching approvals. A ledger-only entry points to itself. */
            const struct cc_placement *record = &op->item;
            const struct cc_placement **match =
                bsearch(&record, list, total, sizeof(*list), cc_placement_order);
            const struct cc_placement *linked = match && *match != record ? *match : NULL;
            blocker(&problems, record->dest, &problem, linked, true, NULL, err);
        }
    }
    for (size_t i = 0; i < n && !cc_cancelled; i++) {
        if (!(i % 100))
            cc_progress("Checking planned destination %zu of %zu.\n", i + 1, n);
        struct cc_error problem = {0};
        const char *proposal = NULL;
        const char **offer = cc_active_job && (cc_active_job->issues || problems < 100)
                                 ? &proposal : NULL;
        if (ids[i] == SIZE_MAX &&
            check_path(book, items + i, NULL, inv, &budget, offer, &problem)) {
            if (proposal && conflicts_with_output(list, total, proposal)) {
                cc_fail(&problem, "Existing location conflicts with another output: %s", proposal);
                proposal = NULL;
            }
            blocker(&problems, items[i].dest, &problem, items + i, false, proposal, err);
            if (proposal && cc_issue_preview(problems)) {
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
        cc_target_conflicts(problems);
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
    struct cc_scratch order = {0};
    const struct cc_placement **list = cc_scratch_grow(&order, n + book->count, sizeof(*list));
    if (!list) {
        return cc_fail(err, "Insufficient memory for transfer plan");
    }
    int rc = inspect(book, items, n, ids, &inv, list, err);
    cc_target_names_clear(&inv.portable);
    cc_scratch_clear(&inv.rows);
    cc_scratch_clear(&inv.names);
    cc_scratch_clear(&order);
    return rc;
}
#endif
