#include "ccurate/statistics_page.h"
#include "ccurate/statistics.h"
#include "internal.h"

#ifndef _WIN32
#include <sys/file.h>
#include <time.h>

static void path_text(const char *text)
{
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p == '%' || *p < 32 || *p >= 127) {
            fprintf(cc_output(), "%%%02X", *p);
        } else {
            fputc(*p, cc_output());
        }
    }
}

static bool current_root(const struct cc_source *s, int dir)
{
    struct cc_root_hint hint = {0};
    return dir >= 0 && !cc_root_observe(dir, &hint) && !memcmp(&s->observed, &hint, sizeof(hint)) &&
           cc_bound(dir, s->binding);
}

/* This is only an openability observation for the selected path. In
 * particular, matching length is never treated as proof of the contents. */
void cc_statistics_availability(const struct cc_source *s, const struct cc_entry *e)
{
    const char *state = s->volume_conflict ? "binding conflict" : "source offline";
    if (s->online && !s->volume_conflict) {
        int dir = open(s->binding, CC_DIR_FLAGS);
        int fd = current_root(s, dir) ? cc_open_input(dir, e->path) : -1;
        struct stat st;
        state = "unavailable";
        if (fd >= 0) {
            if (!fstat(fd, &st) && S_ISREG(st.st_mode) && current_root(s, dir)) {
                state = (uint64_t)st.st_size == e->key.size ? "openable" : "length changed";
            }
            close(fd);
        }
        if (dir >= 0) {
            close(dir);
        }
    }
    struct cc_statistics_page *page = cc_active_job ? cc_active_job->statistics : NULL;
    if (page) {
        page->availability = state;
        page->observed_at = time(NULL);
    } else {
        fprintf(cc_output(), "availability\t%s\t%" PRId64 "\n", state, (int64_t)time(NULL));
    }
}

static int verify_one(const struct cc_source *s, const struct cc_entry *e, struct cc_error *err)
{
    if (!s->online || s->volume_conflict) {
        return cc_fail(err, "Reconnect the matching source to verify this file");
    }
    int dir = open(s->binding, CC_DIR_FLAGS);
    int fd = current_root(s, dir) ? cc_open_input(dir, e->path) : -1;
    struct stat before, after;
    struct cc_key observed;
    bool ok = fd >= 0 && !fstat(fd, &before) && S_ISREG(before.st_mode) &&
              cc_read_guard(fd) &&
              (uint64_t)before.st_size == e->key.size && !cc_hash_fd(fd, &observed, err) &&
              !cc_key_cmp(&observed, &e->key);
    int check = ok ? cc_open_input(dir, e->path) : -1;
    ok = ok && check >= 0 && !fstat(check, &after) && cc_unchanged(&before, &after) &&
         current_root(s, dir) && !cc_cancelled;
    if (check >= 0) {
        close(check);
    }
    if (fd >= 0) {
        close(fd);
    }
    if (dir >= 0) {
        close(dir);
    }
    if (!ok) {
        return cc_fail(err, "Live verification incomplete. Check the mount, lock or changed bytes. "
                            "Refresh this source before relying on its catalog.");
    }
    struct cc_statistics_page *page = cc_active_job ? cc_active_job->statistics : NULL;
    if (page) {
        struct cc_inspection *reply = &page->inspection;
        reply->live_path = strdup(e->path);
        if (!reply->live_path)
            return cc_fail(err, "Cannot retain verified path");
        memcpy(reply->owner, s->uuid, sizeof(reply->owner));
        reply->file.key = e->key;
        page->verified_at = time(NULL);
        page->ready = true;
        return 0;
    }
    char digest[129];
    cc_hex(e->key.sha512, 64, digest);
    fprintf(cc_output(), "verified\t%s\t", s->uuid);
    path_text(e->path);
    fprintf(cc_output(), "\t%" PRId64 "\t%s\t%" PRIu64 "\n", (int64_t)time(NULL), digest,
            e->key.size);
    return 0;
}

static bool same_content(const struct cc_operation *op, const char *uuid, const struct cc_entry *e)
{
    if (!op->item.count || op->item.origins->entry.kind != CC_FILE ||
        cc_key_cmp(&op->item.origins->entry.key, &e->key)) {
        return false;
    }
    if (e->key.size) {
        return true;
    }
    /* An empty file is its own placement, never a digest equivalence class. */
    for (size_t j = 0; j < op->item.count; ++j) {
        const struct cc_origin *o = op->item.origins + j;
        if (!strcmp(o->uuid, uuid) && !strcmp(o->entry.path, e->path)) {
            return true;
        }
    }
    return false;
}

static int record(const struct cc_operation *op, struct cc_statistics_page *page,
                  struct cc_error *err)
{
    const struct cc_origin *supplier = op->supplier ? op->item.origins + op->supplier - 1 : NULL;
    const struct cc_entry *e = &op->item.origins->entry;
    const char *state = op->state == CC_COMPLETE ? "recorded"
                        : op->state == CC_READY  ? "staged"
                                                 : "pending";
    if (page) {
        if (page->length >= CC_STATS_ROWS)
            return cc_fail(err, "Too many placements for this result");
        struct cc_recorded_copy *row = &page->copies[page->length++];
        row->state = state;
        row->path = strdup(op->item.dest);
        row->completed = op->completed;
        row->kind = e->kind;
        row->bytes = e->key.size;
        if (supplier) {
            memcpy(row->supplier, supplier->uuid, sizeof(row->supplier));
            row->supplier_label = strdup(supplier->label);
            row->supplier_path = strdup(supplier->entry.path);
        }
        if (!row->path || (supplier && (!row->supplier_label || !row->supplier_path)))
            return cc_fail(err, "Cannot retain archive placements");
        return 0;
    }
    fprintf(cc_output(), "placement\t%s\t", state);
    path_text(op->item.dest);
    fprintf(cc_output(), "\t%" PRIu64 "\t%s\t%" PRIu64 "\t%s\t", op->completed,
            e->kind == CC_DIR ? "folder" : "file", e->key.size, supplier ? supplier->uuid : "");
    path_text(supplier ? supplier->label : "");
    fputc('\t', cc_output());
    path_text(supplier ? supplier->entry.path : "");
    fputc('\n', cc_output());
    return 0;
}

static int archive_rows(const char *target, const char *source, const struct cc_entry *e,
                        bool audit, uint64_t offset, const char *expected, struct cc_error *err)
{
    struct cc_statistics_page *page = cc_active_job ? cc_active_job->statistics : NULL;
    struct cc_book book;
    int rc = cc_book_snapshot(&book, target, err);
    if (rc) {
        cc_book_close(&book);
        return rc;
    }
    if (expected && strcmp(book.uuid, expected)) {
        cc_book_close(&book);
        return cc_fail(err, "Reconnect the archive bound to this project");
    }
    if (audit && book.root < 0) {
        cc_book_close(&book);
        return cc_fail(err, "Connect the actual archive root to verify a physical file");
    }
    uint64_t count = 0, bytes = 0, pending = 0, names = 0, folders = 0;
    const struct cc_operation *match = NULL;
    for (size_t i = 0; i < book.count; ++i) {
        const struct cc_operation *op = book.ops + i;
        if (cc_cancelled) {
            rc = cc_fail(err, "Statistics cancelled");
            break;
        }
        if (e && !same_content(op, source, e)) {
            continue;
        }
        if (count >= offset && count - offset < CC_STATS_ROWS && record(op, page, err)) {
            rc = -1;
            break;
        }
        ++count;
        if (op->state != CC_COMPLETE) {
            ++pending;
            continue;
        }
        const struct cc_entry *actual = &op->item.origins->entry;
        if (actual->kind == CC_DIR) {
            ++folders;
        } else if (UINT64_MAX - bytes < actual->key.size) {
            rc = cc_fail(err, "Archive length exceeds 64-bit totals");
            break;
        } else {
            bytes += actual->key.size;
        }
        names += op->item.count;
        match = op;
    }
    if (!rc && audit) {
        if (!match || count != 1 || pending ||
            cc_verify_path(book.root, match->item.dest, &match->item.origins->entry, true, err) ||
            !cc_bound(book.root, target) || cc_cancelled) {
            rc = cc_fail(err, "No unique completed copy with verified bytes and metadata");
        }
    }
    if (!rc) {
        rc = cc_snapshot_check(&book, err);
    }
    if (!rc && page) {
        struct cc_stat_ledger *ledger = &page->ledger;
        memcpy(ledger->uuid, book.uuid, sizeof(ledger->uuid));
        memcpy(ledger->digest, book.digest, sizeof(ledger->digest));
        ledger->connected = book.root >= 0;
        ledger->count = count;
        ledger->bytes = bytes;
        ledger->pending = pending;
        ledger->names = names;
        ledger->folders = folders;
        ledger->verified = audit ? time(NULL) : 0;
        page->total = count;
        page->offset = offset;
        page->ready = true;
    } else if (!rc) {
        fprintf(cc_output(),
                "ledger\t%s\t%s\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                "\t%" PRId64 "\n",
                book.uuid, book.root < 0 ? "detached" : "connected", count, bytes, pending, names,
                folders, audit ? (int64_t)time(NULL) : 0);
    }
    cc_book_close(&book);
    return rc;
}

int cc_statistics_evidence(struct cc_project *p, int n, char **args, struct cc_error *err)
{
    uint64_t offset = 0;
    bool archive = !strcmp(args[0], "archive") && n == 3;
    bool bound = n >= 5 && !strcmp(args[n - 1], "--bound");
    if (bound)
        --n;
    if (archive || (n == 5 && !strcmp(args[0], "ledger"))) {
        char *end;
        const char *start = args[n - 1];
        errno = 0;
        offset = strtoull(start, &end, 10);
        if (errno || *end || *start < '0' || *start > '9')
            return cc_fail(err, "Invalid archive offset");
        if (archive)
            return archive_rows(args[1], NULL, NULL, false, offset, NULL, err);
        --n;
    }
    bool check = !strcmp(args[0], "verify");
    bool audit = !strcmp(args[0], "audit-file");
    if (bound && !*p->archive)
        return cc_fail(err, "No archive is bound to this project");
    if (n != (check ? 3 : 4) || (!check && !audit && strcmp(args[0], "ledger"))) {
        return cc_fail(err, "Select a file, check and destination");
    }
    int id = cc_source_id(p, args[1]);
    struct cc_entry e = {0};
    if (id < 0 || !p->sources[id].catalog || !cc_valid_path(args[2]) ||
        cc_lookup(p->sources[id].catalog, args[2], &e, err) || e.kind != CC_FILE || !e.verified) {
        cc_entry_clear(&e);
        return cc_fail(err, "Select a regular file with a current catalog checksum");
    }
    int rc = check ? verify_one(p->sources + id, &e, err)
                   : archive_rows(args[3], args[1], &e, audit, offset, bound ? p->archive : NULL, err);
    cc_entry_clear(&e);
    return rc;
}
#endif
