#include "ccurate/embedded.h"
#include "ccurate/report_text.h"
#include "internal.h"

#ifndef _WIN32
#include <sys/file.h>

static int open_archive(struct cc_book *book, const char *path, struct cc_error *err)
{
    if (cc_book_open(book, path, false, err)) {
        return -1;
    }
    return book->db < 0 ? cc_fail(err, "No destination archive at %s", path) : 0;
}

static int key_order(const void *left, const void *right)
{
    return cc_key_cmp(left, right);
}

int cc_archive_evidence(const char *target, const char *expected, struct cc_key **keys,
                        size_t *count, size_t *pending, struct cc_error *err)
{
    struct cc_book book;
    *keys = NULL;
    *count = *pending = 0;
    if (!expected || !*expected) {
        return cc_fail(err, "This project has no bound archive");
    }
    int rc = open_archive(&book, target, err);
    if (!rc && strcmp(expected, book.uuid)) {
        rc = cc_fail(err, "Archive identity differs from this project");
    }
    struct cc_key *found = NULL;
    if (!rc && book.count && !(found = calloc(book.count, sizeof(*found)))) {
        rc = cc_fail(err, "Cannot allocate the archive content index");
    }
    size_t n = 0;
    for (size_t i = 0; !rc && i < book.count; ++i) {
        struct cc_operation *op = book.ops + i;
        const struct cc_entry *entry = &op->item.origins->entry;
        if (cc_cancelled) {
            rc = cc_fail(err, "Archive verification cancelled");
            break;
        }
        if (op->state != CC_COMPLETE) {
            ++*pending;
            continue;
        }
        if (entry->kind != CC_FILE || !entry->key.size) {
            continue;
        }
        if (!(i % 100)) {
            cc_progress("Verifying archive payload %zu of %zu\n", i + 1, book.count);
        }
        if (cc_verify_path(book.root, op->item.dest, entry, false, err)) {
            rc = cc_fail(err, "Cannot verify archived bytes at %s", op->item.dest);
            break;
        }
        found[n++] = entry->key;
    }
    if (!rc && n > 1) {
        qsort(found, n, sizeof(*found), key_order);
    }
    if (!rc && !cc_cancelled && !cc_book_check(&book, err)) {
        *keys = found;
        *count = n;
    } else {
        free(found);
        rc = cc_cancelled ? cc_fail(err, "Archive verification cancelled") : -1;
    }
    cc_book_close(&book);
    return rc;
}

static bool in_scope(const char *subtree, const char *path)
{
    if (!subtree) {
        return true;
    }
    size_t len = strlen(subtree);
    return !strncmp(subtree, path, len) && (!path[len] || path[len] == '/');
}

static int verify(const char *target, bool audit, const char *subtree, struct cc_error *err)
{
    struct cc_book book;
    int rc = open_archive(&book, target, err);
    size_t matched = 0;
    for (size_t i = 0; !rc && audit && i < book.count; i++) {
        struct cc_operation *op = book.ops + i;
        if (cc_cancelled) {
            rc = cc_fail(err, "Archive audit cancelled");
            break;
        }
        if (!in_scope(subtree, op->item.dest)) {
            continue;
        }
        matched++;
        const struct cc_entry *e = &op->item.origins->entry;
        if (op->state != CC_COMPLETE) {
            rc = cc_fail(err, "Valid but pending operation %zu: %s", i, op->item.dest);
        } else if (cc_cancelled || cc_verify_path(book.root, op->item.dest, e, true, err)) {
            rc = cc_fail(err, "Archive payload or metadata check failed at %s", op->item.dest);
        }
    }
    if (!rc && subtree && !matched) {
        rc = cc_fail(err, "No recorded destinations under %s", subtree);
    }
    if (!rc) {
        rc = cc_book_check(&book, err);
    }
    cc_book_close(&book);
    return rc;
}

int cc_archive_verify(const char *target, bool audit, struct cc_error *err)
{
    return verify(target, audit, NULL, err);
}

int cc_audit_scope(const char *target, const char *subtree, struct cc_error *err)
{
    if (!cc_safe_dest(subtree)) {
        return cc_fail(err, "Choose a safe relative archive path to audit");
    }
    return verify(target, true, subtree, err);
}

static const char *outcome(const struct cc_operation *op)
{
    if (op->state == CC_INTENT) {
        return "intent";
    }
    if (op->state == CC_READY) {
        return "ready";
    }
    if (!op->item.count) {
        return "new-folder";
    }
    if (op->item.origins->entry.kind == CC_DIR) {
        return "directory";
    }
    return op->supplier ? "copied" : "reused";
}

static void export_origin(FILE *out, const struct cc_operation *op, size_t j, bool retired)
{
    const struct cc_origin *o = op->item.origins + j;
    const struct cc_entry *e = &o->entry;
    char sha[129];
    bool raw = cc_utf8(op->item.dest) && (!op->executed || cc_utf8(op->executed)) &&
               (!op->item.count || (cc_utf8(o->label) && cc_utf8(o->root) && cc_utf8(e->path)));
    cc_hex(e->key.sha512, 64, sha);
    fprintf(out,
            "{\"operation\":%" PRIu64 ",\"status\":\"%s\",\"completed\":%" PRIu64
            ",\"encoding\":\"%s\",\"destination\":",
            op->serial, retired ? "removed" : outcome(op), op->completed, raw ? "utf-8" : "posix-bytes-latin1");
    cc_json_string(out, op->item.dest, raw);
    if (retired || op->executed) {
        fputs(",\"executed_destination\":", out);
        cc_json_string(out, op->executed ? op->executed : op->item.dest, raw);
        fprintf(out, ",\"transfer\":\"%s\"", outcome(op));
    }
    fprintf(out, ",\"sha512\":\"%s\",\"size\":%" PRIu64 ",\"kind\":\"%s\"",
            e->kind == CC_FILE ? sha : "", e->key.size, e->kind == CC_FILE ? "file" : "directory");
    if (!op->item.count) {
        fprintf(out, ",\"uuid\":null,\"label\":null,\"root\":null,\"path\":null,"
                     "\"chosen\":false,\"eligible\":false,\"supplier\":false,"
                     "\"owner_policy\":\"local\",\"mode\":%u,\"origins\":0}\n", e->mode);
        return;
    }
    fprintf(out, ",\"uuid\":\"%s\",\"label\":", o->uuid);
    cc_json_string(out, o->label, raw);
    fputs(",\"root\":", out);
    cc_json_string(out, o->root, raw);
    fputs(",\"path\":", out);
    cc_json_string(out, e->path, raw);
    fprintf(out, ",\"owner_policy\":\"%s\",\"metadata_partial\":%s",
            e->meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric",
            e->meta_flags & CC_META_INCOMPLETE ? "true" : "false");
    fprintf(out, ",\"chosen\":%s,\"eligible\":%s,\"supplier\":%s", j ? "false" : "true",
            o->eligible ? "true" : "false", op->supplier == j + 1 ? "true" : "false");
    fprintf(out,
            ",\"mode\":%u,\"uid\":%u,\"gid\":%u,\"mtime_ns\":%" PRId64 ",\"atime_ns\":%" PRId64
            ",\"ctime_ns\":%" PRId64 ",\"btime_ns\":%" PRId64 ",\"metadata_hex\":\"",
            e->mode, e->uid, e->gid, e->mtime_ns, e->atime_ns, e->ctime_ns, e->btime_ns);
    for (size_t k = 0; k < cc_attribute_size(e); k++) {
        fprintf(out, "%02x", (unsigned)e->metadata[k]);
    }
    if (e->meta_flags & (CC_META_EMBEDDED | CC_META_HEADER_PARTIAL)) {
        fprintf(out, "\",\"embedded_issue\":\"%s\",\"embedded_hex\":\"", cc_header_problem(e));
        for (size_t k = cc_attribute_size(e); k < e->metadata_size; ++k)
            fprintf(out, "%02x", (unsigned)e->metadata[k]);
    }
    fputs("\"}\n", out);
}

int cc_archive_export(const char *target, FILE *out, struct cc_error *err)
{
    struct cc_book book;
    int rc = open_archive(&book, target, err);
    for (size_t i = 0; !rc && i < book.count; i++) {
        const struct cc_operation *op = &book.ops[i];
        size_t rows = op->item.count ? op->item.count : 1;
        for (size_t j = 0; j < rows; j++) {
            export_origin(out, op, j, false);
            if (cc_cancelled || ferror(out)) {
                rc = cc_fail(err, "Archive export interrupted");
                break;
            }
        }
    }
    for (struct cc_event *event = book.events; !rc && event; event = event->next) {
        bool raw = cc_utf8(event->from) && cc_utf8(event->to);
        fprintf(out, "{\"event\":\"%s\",\"time\":%" PRIu64 ",\"encoding\":\"%s\",\"from\":",
                *event->to ? "relocated" : "removed", event->when,
                raw ? "utf-8" : "posix-bytes-latin1");
        cc_json_string(out, event->from, raw);
        fputs(",\"to\":", out);
        cc_json_string(out, event->to, raw);
        fputs("}\n", out);
        for (size_t j = 0; j < event->retired.item.count; ++j) {
            export_origin(out, &event->retired, j, true);
        }
        if (cc_cancelled || ferror(out)) {
            rc = cc_fail(err, "History export interrupted");
        }
    }
    if (!rc && fflush(out)) {
        rc = cc_fail(err, "Cannot flush provenance export");
    }
    if (!rc) {
        rc = cc_book_check(&book, err);
    }
    cc_book_close(&book);
    return rc;
}

static const char *const columns[] = {
    "archive_uuid", "revision", "operation", "status",       "completed_unix",
    "destination",  "kind",     "sha512",    "size_bytes",   "uuid",
    "label",        "root",     "path",      "chosen",       "eligible",
    "supplier",     "mode",     "uid",       "gid",          "mtime_ns",
    "atime_ns",     "ctime_ns", "btime_ns",  "owner_policy", "metadata_partial",
    "metadata_hex"};

static void row(FILE *out, bool html, bool header, const char *const *values,
                const struct cc_entry *entry)
{
    if (html) {
        fputs("<tr>", out);
    }
    const size_t count = sizeof(columns) / sizeof(*columns);
    for (size_t i = 0; i < count; i++) {
        if (html) {
            fputs(header ? "<th scope=\"col\">" : "<td>", out);
        } else {
            fputs(i ? ",\"" : "\"", out);
        }
        if (i == count - 1 && entry) {
            for (size_t k = 0; k < entry->metadata_size; k++) {
                fprintf(out, "%02x", (unsigned)entry->metadata[k]);
            }
        } else {
            cc_table_field(out, values[i], html, !header && (i == 5 || (i >= 10 && i <= 12)));
        }
        if (html) {
            fputs(header ? "</th>" : "</td>", out);
        } else {
            fputc('"', out);
        }
    }
    fputs(html ? "</tr>\n" : "\r\n", out);
}

static void table_origin(FILE *out, const struct cc_book *book, bool html, size_t i, size_t j)
{
    const struct cc_operation *op = book->ops + i;
    const struct cc_origin *o = op->item.origins + j;
    const struct cc_entry *e = &o->entry;
    char revision[32], operation[32], completed[32], size[32], sha[129];
    char mode[32], uid[32], gid[32], mtime[32], atime[32], ctime[32], btime[32];
    snprintf(revision, sizeof(revision), "%" PRIu64, book->sequence);
    snprintf(operation, sizeof(operation), "%zu", i);
    snprintf(completed, sizeof(completed), "%" PRIu64, op->completed);
    snprintf(size, sizeof(size), "%" PRIu64, e->key.size);
    cc_hex(e->key.sha512, 64, sha);
    snprintf(mode, sizeof(mode), "%u", e->mode);
    snprintf(uid, sizeof(uid), "%u", e->uid);
    snprintf(gid, sizeof(gid), "%u", e->gid);
    snprintf(mtime, sizeof(mtime), "%" PRId64, e->mtime_ns);
    snprintf(atime, sizeof(atime), "%" PRId64, e->atime_ns);
    snprintf(ctime, sizeof(ctime), "%" PRId64, e->ctime_ns);
    snprintf(btime, sizeof(btime), "%" PRId64, e->btime_ns);
    const char *values[] = {book->uuid,
                            revision,
                            operation,
                            outcome(op),
                            completed,
                            op->item.dest,
                            e->kind == CC_FILE ? "file" : "directory",
                            e->kind == CC_FILE ? sha : "",
                            size,
                            o->uuid,
                            op->item.count ? o->label : "",
                            op->item.count ? o->root : "",
                            op->item.count ? e->path : "",
                            op->item.count && !j ? "true" : "false",
                            o->eligible ? "true" : "false",
                            op->supplier == j + 1 ? "true" : "false",
                            mode,
                            op->item.count ? uid : "",
                            op->item.count ? gid : "",
                            op->item.count ? mtime : "",
                            op->item.count ? atime : "",
                            op->item.count ? ctime : "",
                            op->item.count ? btime : "",
                            e->meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric",
                            e->meta_flags & CC_META_INCOMPLETE ? "true" : "false",
                            ""};
    _Static_assert(sizeof(values) == sizeof(columns), "report field count");
    row(out, html, false, values, e);
}

int cc_archive_report(const char *target, FILE *out, const char *format, struct cc_error *err)
{
    if (!format || !out) {
        return cc_fail(err, "Missing archive report format or stream");
    }
    if (!strcmp(format, "jsonl")) {
        return cc_archive_export(target, out, err);
    }
    bool html = !strcmp(format, "html");
    if (!html && strcmp(format, "csv")) {
        return cc_fail(err, "Expected jsonl, csv or html");
    }
    struct cc_book book;
    int rc = open_archive(&book, target, err);
    if (!rc) {
        if (html) {
            fputs("<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
                  "<title>CCurate archive provenance</title>"
                  "<style>body{font:15px system-ui;color:#162338;background:#f7f9fc;margin:2em}"
                  "table{border-collapse:collapse;font:13px monospace;background:white}"
                  "th{background:#173658;color:white;position:sticky;top:0}"
                  "th,td{padding:9px 13px;border:1px solid #d6deea;white-space:pre}"
                  "tbody tr:nth-child(even){background:#eff4fa}</style>"
                  "<h1>Archive provenance</h1>",
                  out);
            fprintf(out, "<p>Archive %s · Revision %" PRIu64 " · %zu operations</p>", book.uuid,
                    book.sequence, book.count);
            fputs("<p>One row per origin. Repeated operations refer to a single destination. "
                  "Recorded results do not confirm current file integrity.</p>"
                  "<table><thead>",
                  out);
        }
        row(out, html, true, columns, NULL);
        if (html) {
            fputs("</thead><tbody>", out);
        }
    }
    for (size_t i = 0; !rc && i < book.count; i++) {
        size_t rows = book.ops[i].item.count ? book.ops[i].item.count : 1;
        for (size_t j = 0; j < rows; j++) {
            table_origin(out, &book, html, i, j);
            if (cc_cancelled || ferror(out)) {
                rc = cc_fail(err, "Archive report interrupted");
                break;
            }
        }
    }
    if (!rc && html) {
        fputs("</tbody></table></html>\n", out);
    }
    if (!rc && (fflush(out) || ferror(out))) {
        rc = cc_fail(err, "Cannot flush archive report");
    }
    if (!rc) {
        rc = cc_book_check(&book, err);
    }
    cc_book_close(&book);
    return rc;
}

struct restore_entry {
    const struct cc_entry *entry;
    const char *archive_path;
};

static int compare_entry(const void *a, const void *b)
{
    const struct restore_entry *x = a, *y = b;
    return strcmp(x->entry->path, y->entry->path);
}

static int plan_restore(struct cc_book *book, const char *uuid, const char *subtree, int dest,
                        const char *to, struct restore_entry **entries, size_t *n,
                        struct cc_error *err)
{
    uint64_t need = 0;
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
        bool verified = false;
        for (size_t j = 0; j < op->item.count; j++) {
            const struct cc_origin *o = op->item.origins + j;
            const struct cc_entry *e = &o->entry;
            if (cc_cancelled) {
                return cc_fail(err, "Restore check cancelled");
            }
            if (strcmp(o->uuid, uuid) || !in_scope(subtree, e->path)) {
                continue;
            }
            if (op->state != CC_COMPLETE) {
                return cc_fail(err, "Cannot restore uncommitted placement: %s", op->item.dest);
            }
            if (!verified && cc_verify_path(book->root, op->item.dest, e, false, err)) {
                return -1;
            }
            verified = true;
            if (cc_cancelled || !cc_safe_dest(e->path) || !cc_metadata_supported(e)) {
                return cc_fail(err, "Restore cancelled or metadata needs review: %s", e->path);
            }
            struct cc_parent parent;
            gid_t group;
            int rc = cc_restore_parent(dest, e->path, &parent, &group);
            if (!rc) {
                struct stat s;
                bool missing =
                    fstatat(parent.fd, parent.leaf, &s, AT_SYMLINK_NOFOLLOW) && errno == ENOENT;
                close(parent.fd);
                if (!missing) {
                    return cc_fail(err, "Refusing to overwrite restore path: %s", e->path);
                }
            } else if (rc < 0) {
                return cc_fail(err, "Invalid restore parent: %s", e->path);
            }
            if (!(e->meta_flags & CC_META_LOCAL_OWNER) && group != e->gid) {
                return cc_fail(err, "Restore group ownership needs review: %s", e->path);
            }
            if (e->kind == CC_FILE) {
                if (need > UINT64_MAX - e->key.size) {
                    return cc_fail(err, "Restore size overflows");
                }
                need += e->key.size;
            }
            if (*n == cap) {
                if (cap > SIZE_MAX / 2 / sizeof(**entries)) {
                    return cc_fail(err, "Too many original paths to restore");
                }
                cap = cap ? cap * 2 : 32;
                void *tmp = realloc(*entries, cap * sizeof(**entries));
                if (!tmp) {
                    return cc_fail(err, "Insufficient memory for restore preview");
                }
                *entries = tmp;
            }
            (*entries)[(*n)++] = (struct restore_entry){e, op->item.dest};
        }
    }
    if (!*n) {
        return cc_fail(err, "No recorded origins for source %s under %s", uuid,
                       subtree ? subtree : "/");
    }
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
        }
        free(parent);
    }
    if (cc_space(dest, need, err) || cc_book_check(book, err)) {
        return -1;
    }
    return cc_bound(dest, to) ? 0 : cc_fail(err, "Restore destination disconnected");
}

static int restore_file(struct cc_book *book, int root, const char *to, struct cc_parent *parent,
                        const struct restore_entry *item, struct cc_error *err)
{
    const struct cc_entry *e = item->entry;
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
        cc_metadata(fd, e, true, err) || cc_sync(fd) ||
        !cc_under_parent(root, e->path, parent->fd) || !cc_bound(root, to) ||
        cc_book_check(book, err) || linkat(parent->fd, temp, parent->fd, parent->leaf, 0) ||
        cc_sync(parent->fd)) {
        cc_fail(err, "Cannot safely restore %s", e->path);
    } else {
        int final = cc_open_input(root, e->path);
        if (final >= 0 && cc_same_object(fd, final) && !cc_verify_fd(final, e, err)) {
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
    struct restore_entry *items = NULL;
    size_t count = 0;
    int rc = open_archive(&book, target, err);
    int root = !rc && to ? open(to, CC_DIR_FLAGS) : -1;
    if (!rc && (!uuid || root < 0 || flock(root, LOCK_NB | (execute ? LOCK_EX : LOCK_SH)))) {
        rc = cc_fail(err, "Restore directory missing, inaccessible or busy");
    }
    if (!rc) {
        rc = plan_restore(&book, uuid, subtree, root, to, &items, &count, err);
    }
    /* Ascending order creates explicit directories before children. Leave
     * them private until the reverse-order metadata pass. */
    for (size_t i = 0; !rc && execute && i < count; i++) {
        const struct cc_entry *e = items[i].entry;
        struct cc_parent parent;
        if (cc_cancelled || !cc_bound(root, to) || cc_book_check(&book, err) ||
            cc_walk_parent(root, e->path, true, &parent)) {
            rc = cc_fail(err, "Restore interrupted at %s", e->path);
            break;
        }
        if (e->kind == CC_DIR) {
            if (mkdirat(parent.fd, parent.leaf, 0700) || cc_sync(parent.fd)) {
                rc = cc_fail(err, "Cannot restore directory: %s", e->path);
            }
        } else {
            rc = restore_file(&book, root, to, &parent, items + i, err);
        }
        close(parent.fd);
    }
    while (!rc && execute && count) {
        const struct cc_entry *e = items[--count].entry;
        if (e->kind == CC_DIR) {
            int fd = cc_open_input(root, e->path);
            if (fd < 0 || !cc_bound(root, to) || cc_verify_fd(fd, e, err) ||
                cc_metadata(fd, e, true, err) || cc_sync(fd)) {
                rc = cc_fail(err, "Cannot confirm directory metadata: %s", e->path);
            }
            if (fd >= 0) {
                close(fd);
            }
        }
    }
    if (root >= 0) {
        close(root);
    }
    free(items);
    cc_book_close(&book);
    return rc;
}

#else
int cc_archive_verify(const char *target, bool audit, struct cc_error *err)
{
    (void)target;
    (void)audit;
    return cc_fail(err, "Windows archive verification unavailable");
}

int cc_audit_scope(const char *target, const char *subtree, struct cc_error *err)
{
    (void)subtree;
    return cc_archive_verify(target, true, err);
}

int cc_archive_export(const char *target, FILE *out, struct cc_error *err)
{
    (void)target;
    (void)out;
    return cc_fail(err, "Windows archive export unavailable");
}

int cc_archive_report(const char *target, FILE *out, const char *format, struct cc_error *err)
{
    (void)format;
    return cc_archive_export(target, out, err);
}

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

int cc_archive_identity(const char *target, char uuid[37], struct cc_error *err)
{
    uuid[0] = 0;
#ifndef _WIN32
    struct cc_book book;
    int rc = cc_book_open(&book, target, false, err);
    if (!rc) {
        rc = cc_book_check(&book, err);
    }
    if (!rc && book.db < 0) {
        rc = 1;
    } else if (!rc) {
        memcpy(uuid, book.uuid, 37);
    }
    cc_book_close(&book);
    return rc;
#else
    (void)target;
    return cc_fail(err, "Windows destination binding has not been verified");
#endif
}
