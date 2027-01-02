#include "ccurate/root.h"
#include "internal.h"
#include "maintenance_internal.h"

#ifndef _WIN32
#include "ccurate/scratch.h"
#include <sys/file.h>

struct restore_entry {
    const struct cc_entry *entry;
    const char *archive_path;
    const char *unavailable;
    const struct restore_entry *ancestor;
    bool skip;
    dev_t device;
    ino_t inode;
};

struct restore_summary {
    size_t files, directories, empty, skipped, omitted, skipped_files;
    uint64_t omitted_bytes;
    size_t missing, conflicts, unsupported, recorded_only, samples;
    uint64_t bytes;
};

static void display_path(FILE *out, const char *text)
{
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p == '%' || *p < 32 || *p >= 127)
            fprintf(out, "%%%02X", *p);
        else
            fputc(*p, out);
    }
}

static int issue(struct restore_summary *t, const struct restore_entry *item, const char *why,
                 struct cc_error *err)
{
    if (!cc_active_job || t->samples >= 32)
        return 0;
    ++t->samples;
    if (cc_maintenance()) {
        struct cc_restore_reply *reply = &cc_maintenance()->restore;
        struct cc_restore_example *e = reply->examples + reply->samples++;
        e->reason = strdup(why);
        e->path = strdup(item->entry->path);
        e->destination = strdup(item->archive_path);
        return !e->reason || !e->path || !e->destination
                   ? cc_fail(err, "Cannot retain restore issues") : 0;
    }
    fprintf(cc_output(), "restore-issue\t%s\t", why);
    display_path(cc_output(), item->entry->path);
    fputc('\t', cc_output());
    display_path(cc_output(), item->archive_path);
    fputc('\n', cc_output());
    return 0;
}

/* Only the metadata applied to the new inode is projected. Keep every
 * recorded owner, ACL and origin intact in the archive and review. */
static struct cc_entry restore_metadata(const struct restore_entry *item)
{
    struct cc_entry e = *item->entry;
    if (cc_active_job && cc_active_job->local_owner)
        e.meta_flags |= CC_META_LOCAL_OWNER;
    return e;
}

static int mapping(const struct cc_entry *e, const char *archive, const char *tag,
                   const char *availability, const char *destination, const char *metadata,
                   struct cc_error *err)
{
    FILE *details = cc_active_job ? cc_active_job->links : NULL;
    if (!details)
        return 0;
    if (cc_maintenance()) {
        enum cc_detail_kind kind = !strcmp(tag, "restore-omitted") ? CC_DETAIL_OMITTED :
                                   e->kind == CC_FILE ? CC_DETAIL_FILE : CC_DETAIL_FOLDER;
        if (!cc_archive_detail_write(details, kind, e->path, archive, NULL,
                                     e->kind == CC_FILE ? e->key.size : 0, e, availability,
                                     destination, metadata))
            return cc_fail(err, "Cannot write restore path details");
        ++cc_maintenance()->links;
        return 0;
    }
    fprintf(details, "%s\t%s\t", tag, e->kind == CC_FILE ? "file" : "folder");
    display_path(details, e->path);
    fputc('\t', details);
    display_path(details, archive);
    fprintf(details, "\t%" PRIu64 "\t%04o\t%u\t%u\t%" PRId64 "\t%s\t%s\t%s\n",
            e->kind == CC_FILE ? e->key.size : 0, e->mode & 07777, e->uid, e->gid,
            e->mtime_ns, availability, destination, metadata);
    return ferror(details) ? cc_fail(err, "Cannot write restore path details") : 0;
}

static int inspect_original(struct restore_summary *t, int dest, struct restore_entry *item,
                            struct cc_error *err)
{
    struct cc_entry projected = restore_metadata(item);
    const struct cc_entry *e = &projected;
    if (cc_cancelled)
        return cc_fail(err, "Restore check cancelled");
    if (e->kind == CC_FILE) {
        if (t->bytes > UINT64_MAX - e->key.size)
            return cc_fail(err, "Restore size overflows");
        t->bytes += e->key.size;
        ++t->files;
        t->empty += !e->key.size;
    } else {
        ++t->directories;
    }
    size_t conflicts = t->conflicts, unsupported = t->unsupported;
    size_t recorded = t->recorded_only;
    if (item->ancestor && item->ancestor->skip)
        item->unavailable = "Parent directory excluded from restore";
    if (item->unavailable) {
        ++t->missing;
        if (issue(t, item, item->unavailable, err))
            return -1;
    }
    struct cc_parent parent;
    gid_t group = 0;
    struct cc_error naming = {0};
    int rc = cc_safe_dest(e->path)
                 ? cc_restore_parent(dest, e->path, &parent, &group, &naming)
                 : -1;
    if (!rc) {
        struct stat st;
        if (!fstatat(parent.fd, parent.leaf, &st, AT_SYMLINK_NOFOLLOW) || errno != ENOENT ||
            faccessat(parent.fd, ".", W_OK | X_OK, 0))
            rc = -1;
        close(parent.fd);
    }
    if (rc < 0) {
        ++t->conflicts;
        if (issue(t, item, *naming.message ? naming.message : "Existing or unsafe restore path", err))
            return -1;
    }
    if (!cc_metadata_supported(e) ||
        (rc >= 0 && !(e->meta_flags & CC_META_LOCAL_OWNER) && group != e->gid)) {
        ++t->unsupported;
        if (issue(t, item, "Metadata or ownership needs review", err))
            return -1;
    } else if (cc_log_only(e) || e->meta_flags & CC_META_LOCAL_OWNER) {
        ++t->recorded_only;
    }
    if (cc_active_job && cc_active_job->available_only &&
        (item->unavailable || t->unsupported != unsupported || t->conflicts != conflicts)) {
        item->skip = true;
        ++t->skipped;
        if (e->kind == CC_FILE) {
            ++t->skipped_files;
            t->bytes -= e->key.size;
        }
    }
    /* A private review stream carries every original, even when the
     * summary only retains a bounded sample of problems. */
    return mapping(e, item->archive_path, "restore-path",
                   item->unavailable ? item->unavailable : "available",
                   *naming.message ? naming.message : t->conflicts != conflicts ? "conflict" : "clear",
                   t->unsupported != unsupported ? "unsupported"
                   : t->recorded_only != recorded ? "recorded-only" : "supported", err);
}

static int compare_entry(const void *a, const void *b)
{
    const struct restore_entry *x = a, *y = b;
    return strcmp(x->entry->path, y->entry->path);
}

static int plan_restore(struct cc_book *book, const char *uuid, const char *subtree, int dest,
                        const char *to, struct cc_scratch *scratch, struct restore_entry **entries,
                        size_t *n,
                        struct cc_error *err)
{
    struct restore_summary t = {0};
    bool all = cc_active_job && cc_active_job->all_originals;
    size_t cap = 0;
    if (cc_overlap(book->path, to) || cc_same_object(book->root, dest)) {
        return cc_fail(err, "Restore requires a separate directory outside the archive");
    }
    for (size_t i = 0; i < book->nsources; i++) {
        if (cc_overlap(book->sources[i].root, to)) {
            return cc_fail(err, "Restore destination overlaps the original source");
        }
    }
    for (size_t i = 0; i < book->count; i++) {
        const struct cc_operation *op = book->ops + i;
        if (!(i % 100))
            cc_progress("Checking restore scope. Archive item %zu of %zu.\n", i + 1, book->count);
        bool checked = false;
        const char *unavailable = NULL;
        for (size_t j = 0; j < op->item.count; j++) {
            const struct cc_origin *o = op->item.origins + j;
            const struct cc_entry *e = &o->entry;
            if (cc_cancelled) {
                return cc_fail(err, "Restore check cancelled");
            }
            if (strcmp(o->uuid, uuid) || !cc_archive_in_scope(subtree, e->path)) {
                continue;
            }
            /* The archive records explicit rejection in eligibility.
             * A disconnected accepted supplier still belongs to the tree. */
            if (!all && !o->eligible) {
                if (e->key.size > UINT64_MAX - t.omitted_bytes)
                    return cc_fail(err, "Omitted original sizes overflow");
                ++t.omitted;
                t.omitted_bytes += e->key.size;
                if (mapping(e, op->item.dest, "restore-omitted", "rejected name",
                            "omitted", "recorded", err))
                    return -1;
                continue;
            }
            if (!checked) {
                struct cc_error problem = {0};
                if (op->state != CC_COMPLETE)
                    unavailable = "Incomplete archive placement";
                else if (cc_verify_path(book->root, op->item.dest, e, false, &problem))
                    unavailable = "Missing, changed or unreadable archive payload";
                checked = true;
            }
            if (*n == cap) {
                if (cap > SIZE_MAX / 2 / sizeof(**entries)) {
                    return cc_fail(err, "Too many original paths to restore");
                }
                cap = cap ? cap * 2 : 32;
                void *tmp = cc_scratch_grow(scratch, cap, sizeof(**entries));
                if (!tmp) {
                    return cc_fail(err, "Insufficient memory for restore preview");
                }
                *entries = tmp;
            }
            (*entries)[(*n)++] = (struct restore_entry){
                .entry = e, .archive_path = op->item.dest, .unavailable = unavailable};
        }
    }
    if (!*n && !t.omitted) {
        return cc_fail(err, "No recorded origins for source %s under %s", uuid,
                       subtree ? subtree : "/");
    }
    if (*n > 1)
        qsort(*entries, *n, sizeof(**entries), compare_entry);
    /* All selected outputs have been checked. The same empty marker or
     * directory can legitimately represent one original more than once.
     * Coalesce only identical recorded facts within this one source UUID. */
    size_t kept = 0;
    for (size_t i = 0; i < *n; i++) {
        const struct cc_entry *e = (*entries)[i].entry;
        if (kept && !strcmp(e->path, (*entries)[kept - 1].entry->path)) {
            if ((e->kind == CC_FILE && e->key.size) ||
                !cc_same_record(e, (*entries)[kept - 1].entry))
                return cc_fail(err, "Conflicting original names: %s", e->path);
            if ((*entries)[i].unavailable)
                (*entries)[kept - 1] = (*entries)[i];
            continue;
        }
        (*entries)[kept++] = (*entries)[i];
    }
    *n = kept;
    for (size_t i = 0; i < *n; i++) {
        const char *path = (*entries)[i].entry->path;
        char *parent = strdup(path);
        if (!parent) {
            return cc_fail(err, "Insufficient memory for restore preview");
        }
        for (char *p = parent; *p; p++) {
            if (*p != '/') {
                continue;
            }
            *p = 0;
            struct cc_entry e = {.path = parent};
            struct restore_entry key = {.entry = &e};
            struct restore_entry *hit = bsearch(&key, *entries, *n, sizeof(key), compare_entry);
            *p = '/';
            if (hit && hit->entry->kind != CC_DIR) {
                free(parent);
                return cc_fail(err, "File shadows original directory: %s", path);
            }
            if (hit)
                (*entries)[i].ancestor = hit;
        }
        free(parent);
        if (inspect_original(&t, dest, *entries + i, err))
            return -1;
    }
    if (cc_active_job && cc_active_job->links && fflush(cc_active_job->links))
        return cc_fail(err, "Cannot finish restore path details");
    if (cc_book_check(book, err) || !cc_bound(dest, to))
        return cc_fail(err, "Archive or restore destination changed during review");
    if (cc_maintenance()) {
        struct cc_maintenance_reply *reply = cc_maintenance();
        reply->kind = CC_MAINT_RESTORE;
        memcpy(reply->uuid, book->uuid, sizeof(reply->uuid));
        reply->has_links = cc_active_job->links != NULL;
        struct cc_restore_reply *r = &reply->restore;
        r->all = all;
        r->available_only = cc_active_job->available_only;
        r->local_owner = cc_active_job->local_owner;
        r->files = t.files;
        r->directories = t.directories;
        r->empty = t.empty;
        r->bytes = t.bytes;
        r->missing = t.missing;
        r->conflicts = t.conflicts;
        r->unsupported = t.unsupported;
        r->recorded_only = t.recorded_only;
        r->skipped = t.skipped;
        r->skipped_files = t.skipped_files;
        r->omitted = t.omitted;
        r->omitted_bytes = t.omitted_bytes;
    } else if (cc_active_job) {
        fprintf(cc_output(), "restore-summary\t%zu\t%zu\t%zu\t%" PRIu64
                "\t%zu\t%zu\t%zu\t%zu\t%zu\n", t.files, t.directories, t.empty, t.bytes,
                t.missing, t.conflicts, t.unsupported, t.recorded_only, t.samples);
        fprintf(cc_output(), "restore-retention\t%s\t%zu\t%zu\t%" PRIu64 "\t%zu\t%" PRIu64 "\n",
                all ? "all" : "retained", t.files - t.skipped_files,
                t.directories - (t.skipped - t.skipped_files), t.bytes, t.omitted, t.omitted_bytes);
    }
    if (!*n)
        return cc_fail(err, "All names in this scope were rejected. Review all original names "
                            "to include them");
    if (cc_active_job && !cc_maintenance() &&
        (cc_active_job->available_only || cc_active_job->local_owner))
        fprintf(cc_output(), "restore-policy\t%zu\t%zu\t%s\n", *n - t.skipped, t.skipped,
                cc_active_job->local_owner ? "local" : "recorded");
    if (t.skipped == *n)
        return cc_fail(err, "No eligible paths to restore");
    if (cc_space(dest, t.bytes, err))
        return -1;
    if (!t.skipped && (t.missing || t.conflicts || t.unsupported))
        return cc_fail(err, "Restore blocked. %zu unavailable, %zu conflicting, "
                       "%zu unsupported. No paths written", t.missing, t.conflicts, t.unsupported);
    return 0;
}

/* A GUI check keeps the exact destination open. CLI checks can also return
 * a change detector when a high-resolution root observation is available.
 * Neither permits skipping the second, complete preflight. */
static int review_restore(const struct cc_book *book, int root, const char *to, const char *uuid,
                          const char *scope, bool execute, const struct restore_entry *items,
                          size_t count, struct cc_error *err)
{
    if (!cc_active_job)
        return 0;
    struct cc_review *pin = cc_active_job->target;
    const char *expected = cc_active_job->review_token;
    if (execute && !pin && (!expected || !*expected)) {
        if (cc_active_job->available_only || cc_active_job->local_owner ||
            cc_active_job->all_originals)
            return cc_fail(err, "Review the restore policy and provide --review TOKEN");
        return 0;
    }
    struct cc_root_hint hint = {0};
    struct stat dest;
    bool strong = !cc_root_observe(root, &hint) && cc_root_compare(&hint, &hint) == CC_ROOT_MATCH;
    if (!strong && !pin)
        return execute ? cc_fail(err, "Restore root cannot be matched to the review") : 0;
    if (fstat(root, &dest))
        return cc_fail(err, "Restore root unavailable");
    char ledger[65], token[65];
    uint8_t identity[32];
    if (cc_book_review(book, identity, err))
        return -1;
    cc_hex(identity, sizeof(identity), ledger);
    /* Stable path order plus the archive digest identifies each position.
     * A formerly blocked file becoming eligible also requires a fresh review. */
    char subset[65];
    unsigned char *eligible = malloc(count);
    if (!eligible)
        return cc_fail(err, "Cannot reserve restore review");
    for (size_t i = 0; i < count; ++i)
        eligible[i] = !items[i].skip;
    int failed = cc_sha256(eligible, count, identity);
    free(eligible);
    if (failed)
        return cc_fail(err, "Cannot bind restore review");
    cc_hex(identity, sizeof(identity), subset);
    char *archive = realpath(book->path, NULL);
    char *output = realpath(to, NULL);
    char *selection = NULL;
    const char *path = scope ? scope : "";
    int n = !archive || !output ? -1 :
        asprintf(&selection, "restore4\n%d%d%d:%ju:%ju:%s\n%s\n%s\n%s\n%s\n%" PRId64 "\n%ju\n"
                 "%zu:%s%zu:%s%zu:%s", cc_active_job->available_only, cc_active_job->local_owner,
                 cc_active_job->all_originals, (uintmax_t)geteuid(), (uintmax_t)getegid(), subset, book->uuid, ledger, uuid,
                 hint.volume, hint.birth_ns,
                 (uintmax_t)dest.st_ino, strlen(archive), archive, strlen(output), output,
                 strlen(path), path);
    free(archive);
    free(output);
    uint8_t digest[32];
    int rc = n < 0 || cc_sha256(selection, (size_t)n, digest);
    free(selection);
    if (rc || !cc_bound(root, to))
        return cc_fail(err, "Cannot validate the restore selection");
    cc_hex(digest, sizeof(digest), token);
    if (execute) {
        if ((pin && (!cc_same_object(pin->fd, root) || strcmp(pin->uuid, book->uuid) ||
                     strcmp(pin->snapshot, token))) ||
            (expected && *expected && strcmp(expected, token)))
            return cc_fail(err, "The restore selection changed. Check the original paths again");
    } else if (pin) {
        if (pin->fd >= 0 || (pin->fd = openat(root, ".", CC_DIR_FLAGS)) < 0)
            return cc_fail(err, "Cannot pin the checked restore destination");
        memcpy(pin->snapshot, token, sizeof(token));
        memcpy(pin->uuid, book->uuid, sizeof(book->uuid));
    } else if (cc_maintenance()) {
        memcpy(cc_maintenance()->token, token, sizeof(token));
    } else {
        fprintf(cc_output(), "review\t%s\n", token);
    }
    return 0;
}

/* The closest explicit ancestor was created earlier in this run. Anchor
 * all further traversal to that same directory, including implicit parents.
 * Device and inode observations never leave this operation. */
static int restore_parent(int root, const struct restore_entry *item, struct cc_parent *parent)
{
    const struct restore_entry *ancestor = item->ancestor;
    const char *path = item->entry->path;
    if (!ancestor)
        return cc_walk_parent(root, path, true, parent);
    int fd = cc_open_input(root, ancestor->entry->path);
    if (fd < 0)
        return -1;
    struct stat current;
    int rc = -1;
    if (!fstat(fd, &current) && S_ISDIR(current.st_mode) &&
        current.st_dev == ancestor->device && current.st_ino == ancestor->inode) {
        const char *suffix = path + strlen(ancestor->entry->path) + 1;
        rc = cc_walk_parent(fd, suffix, true, parent);
    }
    close(fd);
    return rc;
}

static int restore_file(struct cc_book *book, int root, const char *to, struct cc_parent *parent,
                        const struct restore_entry *item, struct cc_error *err)
{
    struct cc_entry projected = restore_metadata(item);
    const struct cc_entry *e = &projected;
    char temp[37];
    int src = cc_open_input(book->root, item->archive_path);
    if (src < 0) {
        return cc_fail(err, "Archive payload inaccessible: %s", item->archive_path);
    }
    int fd = cc_stage(parent->fd, temp, err);
    if (fd < 0) {
        close(src);
        return -1;
    }
    int rc = -1;
    bool changed;
    if (cc_stream(src, fd, e, &changed, err) || cc_sync(fd) || cc_verify_fd(fd, e, err) ||
        cc_metadata(fd, e, true, err) || cc_sync(fd) || cc_cancelled ||
        !cc_under_parent(root, e->path, parent->fd) || !cc_bound(root, to) ||
        cc_book_check(book, err) || linkat(parent->fd, temp, parent->fd, parent->leaf, 0) ||
        cc_sync(parent->fd)) {
        cc_fail(err, "Cannot safely restore %s", e->path);
    } else {
        int final = cc_open_input(root, e->path);
        if (final >= 0 && cc_same_object(fd, final) && !cc_verify_fd(final, e, err) &&
            !cc_metadata(final, e, false, err) && cc_bound(root, to) && !cc_book_check(book, err)) {
            rc = 0;
        } else {
            cc_fail(err, "Uncertain restore outcome at %s", e->path);
        }
        if (final >= 0) {
            close(final);
        }
    }
    if (cc_discard(parent->fd, temp, fd)) {
        rc = cc_fail(err, "Restore staging cleanup needs review for %s", e->path);
    }
    close(src);
    close(fd);
    return rc;
}

static int restore(const char *target, const char *uuid, const char *subtree, const char *to,
                   bool execute, struct cc_error *err)
{
    struct cc_book book;
    struct cc_scratch scratch = {0};
    struct restore_entry *items = NULL;
    size_t count = 0;
    int rc = cc_open_archive(&book, target, err);
    int root = !rc && to ? open(to, CC_DIR_FLAGS) : -1;
    if (!rc && (!uuid || root < 0 || flock(root, LOCK_NB | (execute ? LOCK_EX : LOCK_SH)))) {
        rc = cc_fail(err, "Restore directory missing, inaccessible or busy");
    }
    if (!rc)
        rc = plan_restore(&book, uuid, subtree, root, to, &scratch, &items, &count, err);
    if (!rc)
        rc = review_restore(&book, root, to, uuid, subtree, execute, items, count, err);
    /* Ascending order creates explicit directories before children. Leave
     * them private until the reverse-order metadata pass. */
    for (size_t i = 0; !rc && execute && i < count; i++) {
        if (items[i].skip)
            continue;
        const struct cc_entry *e = items[i].entry;
        if (!(i % 100))
            cc_progress("Restoring original path %zu of %zu.\n", i + 1, count);
        struct cc_parent parent;
        if (cc_cancelled || !cc_bound(root, to) || cc_book_check(&book, err) ||
            restore_parent(root, items + i, &parent)) {
            rc = cc_fail(err, "Restore interrupted at %s", e->path);
            break;
        }
        if (e->kind == CC_DIR) {
            struct stat made;
            if (!cc_under_parent(root, e->path, parent.fd) ||
                mkdirat(parent.fd, parent.leaf, 0700) ||
                fstatat(parent.fd, parent.leaf, &made, AT_SYMLINK_NOFOLLOW) ||
                !S_ISDIR(made.st_mode) || made.st_uid != geteuid() || (made.st_mode & 0077) ||
                cc_sync(parent.fd)) {
                rc = cc_fail(err, "Cannot restore directory: %s", e->path);
            } else {
                items[i].device = made.st_dev;
                items[i].inode = made.st_ino;
            }
        } else {
            rc = restore_file(&book, root, to, &parent, items + i, err);
        }
        close(parent.fd);
    }
    while (!rc && execute && count) {
        if (items[--count].skip)
            continue;
        struct cc_entry projected = restore_metadata(items + count);
        const struct cc_entry *e = &projected;
        if (e->kind == CC_DIR) {
            int fd = cc_open_input(root, e->path);
            struct stat current;
            if (cc_cancelled || fd < 0 || fstat(fd, &current) ||
                current.st_dev != items[count].device || current.st_ino != items[count].inode ||
                !cc_bound(root, to) || cc_book_check(&book, err) || cc_verify_fd(fd, e, err) ||
                cc_metadata(fd, e, true, err) || cc_sync(fd)) {
                rc = cc_fail(err, "Cannot confirm directory metadata: %s", e->path);
            }
            if (fd >= 0) {
                close(fd);
            }
        }
    }
    if (!rc && execute && (cc_cancelled || !cc_bound(root, to) || cc_book_check(&book, err)))
        rc = cc_fail(err, "Restore interrupted. Check the files already published");
    if (root >= 0) {
        close(root);
    }
    cc_scratch_clear(&scratch);
    cc_book_close(&book);
    return rc;
}

#else
static int restore(const char *target, const char *uuid, const char *subtree, const char *to,
                   bool execute, struct cc_error *err)
{
    (void)target;
    (void)uuid;
    (void)subtree;
    (void)to;
    (void)execute;
    return cc_fail(err, "Windows restore guarantees have not been verified");
}
#endif

int cc_restore_check(const char *target, const char *uuid, const char *to, struct cc_error *err)
{
    return restore(target, uuid, NULL, to, false, err);
}

int cc_restore(const char *target, const char *uuid, const char *to, struct cc_error *err)
{
    return restore(target, uuid, NULL, to, true, err);
}

int cc_restore_scope(const char *target, const char *uuid, const char *subtree, const char *to,
                     bool execute, struct cc_error *err)
{
    if (!subtree || !cc_valid_path(subtree)) {
        return cc_fail(err, "Choose a safe relative source path to restore");
    }
    return restore(target, uuid, subtree, to, execute, err);
}
