#include "ccurate/embedded.h"
#include "ccurate/report_text.h"
#include "internal.h"
#include "maintenance_internal.h"

#ifndef _WIN32
int cc_open_archive(struct cc_book *book, const char *path, struct cc_error *err)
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
    int rc = cc_open_archive(&book, target, err);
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

bool cc_archive_in_scope(const char *subtree, const char *path)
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
    int rc = cc_open_archive(&book, target, err);
    size_t matched = 0;
    for (size_t i = 0; !rc && audit && i < book.count; i++) {
        struct cc_operation *op = book.ops + i;
        if (cc_cancelled) {
            rc = cc_fail(err, "Archive audit cancelled");
            break;
        }
        if (!cc_archive_in_scope(subtree, op->item.dest)) {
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
    struct cc_maintenance_reply *reply = cc_maintenance();
    if (!rc && reply) {
        reply->target = strdup(target);
        reply->scope = strdup(subtree ? subtree : "");
        if (!reply->target || !reply->scope)
            rc = cc_fail(err, "Cannot retain archive verification scope");
        reply->kind = audit ? CC_MAINT_AUDIT : CC_MAINT_VERIFY;
        memcpy(reply->uuid, book.uuid, sizeof(reply->uuid));
        memcpy(reply->digest, book.digest, sizeof(reply->digest));
        reply->placements = audit ? matched : book.count;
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
    if (e->meta_flags & CC_META_NO_XATTR) {
        fputs(",\"extended_attributes\":\"unsupported\"", out);
    }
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
    int rc = cc_open_archive(&book, target, err);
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
    int rc = cc_open_archive(&book, target, err);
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

#endif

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
