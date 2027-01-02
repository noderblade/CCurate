#include "internal.h"

#ifndef _WIN32
#include "../project/queue.h"

/* Join expected and recorded paths before walking the live archive. A live
 * entry is checked on the same descriptor bracketed by the walker's stability
 * checks. Unseen rows are resolved only after a complete enumeration. */
struct migration_row {
    const struct cc_placement *plan;
    const struct cc_operation *op;
    bool seen;
};

struct migration {
    struct migration_row *rows;
    size_t count;
    struct cc_migration total;
    struct cc_error first;
};

static const char *destination(const struct migration_row *row)
{
    return row->plan ? row->plan->dest : row->op->item.dest;
}

static int order(const void *x, const void *y)
{
    return cc_transfer_order(destination(x), destination(y));
}

static struct migration_row *find_row(struct migration *m, const char *path, bool *parent)
{
    size_t lo = 0, hi = m->count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int cmp = cc_transfer_order(destination(m->rows + mid), path);
        if (!cmp)
            return m->rows + mid;
        if (cmp < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (parent && lo < m->count) {
        const char *next = destination(m->rows + lo);
        size_t len = strlen(path);
        *parent = !strncmp(path, next, len) && next[len] == '/';
    }
    return NULL;
}

static uint64_t payload(const struct cc_placement *item)
{
    const struct cc_entry *e = &item->origins->entry;
    return e->kind == CC_FILE ? e->key.size : 0;
}

static void discrepancy(struct migration *m, const char *path, const char *reason)
{
    cc_issue(CC_MIGRATION, path, reason);
    if (!m->first.message[0])
        cc_fail(&m->first, "%s: %s", reason, path);
    /* Bound diagnostic output, never the number of paths checked. */
    const struct cc_migration *t = &m->total;
    if (t->missing + t->pending + t->unexpected + t->mismatch <= 20)
        cc_progress("%s: %s\n", reason, path);
}

static int unexpected(struct migration *m, const char *path, uint64_t size, struct cc_error *err)
{
    if (size > UINT64_MAX - m->total.unexpected_bytes)
        return cc_fail(err, "Unexpected bytes exceed the reporting range");
    m->total.unexpected++;
    m->total.unexpected_bytes += size;
    discrepancy(m, path, "Outside the approved plan");
    return 0;
}

static int observe(void *ctx, int fd, const char *path, const struct stat *st, struct cc_error *err)
{
    struct migration *m = ctx;
    bool parent = false;
    struct migration_row *row = find_row(m, path, &parent);
    if (row && row->seen)
        return cc_fail(err, "Archive entry enumerated twice: %s", path);
    if (row)
        row->seen = true;
    if (!row || !row->plan) {
        if (parent && S_ISDIR(st->st_mode))
            return 0;
        return unexpected(m, path, S_ISREG(st->st_mode) ? (uint64_t)st->st_size : 0, err);
    }
    const struct cc_placement *item = row->plan;
    const struct cc_entry *e = &item->origins->entry;
    uint64_t bytes = payload(item);
    const char *reason = NULL;
    if (row->op && !cc_same_approval(item, &row->op->item)) {
        reason = "Different recorded approval";
    } else if ((e->kind == CC_DIR) != !!S_ISDIR(st->st_mode)) {
        reason = "Different object type";
    } else if (!row->op || row->op->state != CC_COMPLETE) {
        m->total.pending++;
        m->total.pending_bytes += bytes;
        discrepancy(m, path, "Uncommitted output");
        return 0;
    } else {
        if (e->kind == CC_FILE) {
            struct cc_key key;
            if (cc_hash_fd(fd, &key, err))
                return cc_fail(err, "Cannot read archive file: %s", path);
            if (cc_key_cmp(&key, &e->key))
                reason = "Different content";
        }
        struct cc_error problem = {0};
        if (!reason && cc_metadata(fd, e, false, &problem))
            reason = "Different or unreadable metadata";
    }
    if (reason) {
        m->total.mismatch++;
        m->total.mismatch_bytes += bytes;
        discrepancy(m, path, reason);
    } else {
        m->total.verified++;
        m->total.verified_bytes += bytes;
        if (m->total.verified == 1 || !(m->total.verified % 100))
            cc_progress("Verified %" PRIu64 " of %" PRIu64 " placements.\n", m->total.verified,
                        m->total.expected);
    }
    return 0;
}

static int join_rows(struct migration *m, const struct cc_book *book,
                     const struct cc_placement *items, size_t n, bool verify, struct cc_error *err)
{
    if (n > SIZE_MAX - book->count)
        return cc_fail(err, "Too many placements");
    m->rows = calloc(n + book->count, sizeof(*m->rows));
    const struct cc_placement **list = calloc(n, sizeof(*list));
    if (!m->rows || !list) {
        free(list);
        return cc_fail(err, "Cannot allocate migration comparison");
    }
    for (size_t i = 0; i < n; i++) {
        const struct cc_placement *item = items + i;
        if (cc_cancelled || !cc_valid_placement(item) ||
            payload(item) > UINT64_MAX - m->total.expected_bytes) {
            free(list);
            return cc_fail(err, "Migration check cancelled or invalid plan");
        }
        m->total.expected_bytes += payload(item);
        list[i] = item;
    }
    if (cc_check_unique(list, n, err) || (verify && cc_check_originals(list, n, err))) {
        free(list);
        return -1;
    }
    for (size_t i = 0; i < n; i++)
        m->rows[i].plan = list[i];
    free(list);
    m->count = n;
    m->total.expected = n;
    size_t count = n;
    for (size_t i = 0; i < book->count; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Migration comparison cancelled");
        const struct cc_operation *op = book->ops + i;
        struct migration_row *row = find_row(m, op->item.dest, NULL);
        if (!row)
            row = m->rows + count++;
        row->op = op;
    }
    if (count != n)
        qsort(m->rows, count, sizeof(*m->rows), order);
    m->count = count;
    return 0;
}

static int reconcile(struct migration *m, struct cc_book *book, struct cc_error *err)
{
    if (cc_walk_target(book, observe, m, err))
        return -1;
    for (size_t i = 0; i < m->count; i++) {
        const struct migration_row *row = m->rows + i;
        if (cc_cancelled)
            return cc_fail(err, "Migration verification cancelled");
        if (row->seen)
            continue;
        const char *path = destination(row);
        if (!row->plan) {
            if (unexpected(m, path, payload(&row->op->item), err))
                return -1;
        } else if (row->op && !cc_same_approval(row->plan, &row->op->item)) {
            m->total.mismatch++;
            m->total.mismatch_bytes += payload(row->plan);
            discrepancy(m, path, "Different recorded approval");
        } else if (row->op && row->op->state == CC_COMPLETE) {
            m->total.missing++;
            m->total.missing_bytes += payload(row->plan);
            discrepancy(m, path, "Recorded output missing");
        } else {
            m->total.pending++;
            m->total.pending_bytes += payload(row->plan);
            discrepancy(m, path, "Waiting for publication");
        }
    }
    if (cc_book_check(book, err))
        return -1;
    if (m->first.message[0]) {
        cc_fail(err, "Migration incomplete. %s", m->first.message);
        return 2;
    }
    return 0;
}

static int open_job(struct cc_book *book, const char *target, const char *expected, int target_fd,
                    struct cc_error *err)
{
    if (cc_book_open(book, target, false, err))
        return -1;
    if (book->db < 0 || !expected || !*expected || strcmp(expected, book->uuid) || target_fd < -1 ||
        (target_fd >= 0 && !cc_same_object(book->root, target_fd)))
        return cc_fail(err, "Reconnect the approved destination archive");
    return 0;
}

int cc_verify_migration(const char *target, const struct cc_placement *items, size_t n,
                        const char *expected, int target_fd, struct cc_migration *report,
                        struct cc_error *err)
{
    if (report)
        *report = (struct cc_migration){0};
    if (!report || !items || !n || !expected || !*expected || target_fd < -1)
        return cc_fail(err, "Verification requires an approved plan and a bound archive");
    struct cc_book book;
    struct migration m = {0};
    int rc = open_job(&book, target, expected, target_fd, err);
    if (!rc)
        rc = join_rows(&m, &book, items, n, true, err);
    if (!rc)
        rc = reconcile(&m, &book, err);
    if (rc >= 0)
        *report = m.total;
    free(m.rows);
    cc_book_close(&book);
    return rc;
}

enum status_kind { recorded, pending_new, pending_intent, pending_ready, conflict, extra };

static enum status_kind job_state(const struct migration_row *row)
{
    if (!row->plan)
        return extra;
    if (!row->op)
        return pending_new;
    if (!cc_same_approval(row->plan, &row->op->item))
        return conflict;
    if (row->op->state == CC_COMPLETE)
        return recorded;
    return row->op->state == CC_INTENT ? pending_intent : pending_ready;
}

struct supplier {
    const char *uuid;
    const struct cc_placement *last;
    uint64_t count, bytes;
};

struct source_totals {
    struct supplier *items;
    size_t count;
};

/* A source with thousands of identical aliases still counts just once
 * towards a given output. Different sources can supply overlapping bytes. */
static int suppliers(struct source_totals *sources, const struct cc_placement *item,
                     enum status_kind state, FILE *out, struct cc_queue_row *entry,
                     struct cc_error *err)
{
    if (item->origins->entry.kind == CC_DIR || (state != pending_new && state != pending_intent))
        return 0;
    bool comma = false;
    for (size_t i = 0; i < item->count; i++) {
        const struct cc_origin *o = item->origins + i;
        if (cc_cancelled)
            return cc_fail(err, "Supplier summary cancelled");
        if (!o->eligible)
            continue;
        size_t j = 0;
        while (j < sources->count && strcmp(o->uuid, sources->items[j].uuid))
            j++;
        if (j == sources->count) {
            if (out || entry || j >= SIZE_MAX / sizeof(*sources->items))
                return cc_fail(err, "Invalid supplier count");
            struct supplier *items = realloc(sources->items, (j + 1) * sizeof(*items));
            if (!items)
                return cc_fail(err, "Cannot allocate supplier summary");
            sources->items = items;
            items[sources->count++] = (struct supplier){.uuid = o->uuid};
        }
        struct supplier *s = sources->items + j;
        if (s->last == item)
            continue;
        s->last = item;
        if (entry) {
            if (cc_queue_eligible(entry, o->uuid, err))
                return -1;
        } else if (out) {
            fprintf(out, "%s%s", comma ? "," : "", o->uuid);
            comma = true;
        } else {
            s->count++;
            s->bytes += payload(item);
        }
    }
    return 0;
}

static int status_report(const struct migration *m, struct source_totals *sources, uint64_t offset,
                         uint64_t limit, FILE *out, struct cc_error *err)
{
    struct cc_migration t = {0};
    for (size_t i = 0; i < m->count; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Job status cancelled");
        const struct migration_row *row = m->rows + i;
        enum status_kind state = job_state(row);
        if (state == extra) {
            uint64_t size = payload(&row->op->item);
            if (size > UINT64_MAX - t.unexpected_bytes)
                return cc_fail(err, "Out-of-plan bytes exceed the reporting range");
            t.unexpected++;
            t.unexpected_bytes += size;
        } else if (state == conflict) {
            t.mismatch++;
            t.mismatch_bytes += payload(row->plan);
        } else if (state != recorded) {
            if (suppliers(sources, row->plan, state, NULL, NULL, err))
                return -1;
            t.pending++;
            t.pending_bytes += payload(row->plan);
        }
    }

    /* Recorded here means a matching COMPLETE record. Only verify-migration
     * is permitted to report current payloads as verified. */
    struct cc_queue_reply *reply = cc_active_job ? cc_active_job->queue : NULL;
    if (reply) {
        if (cc_queue_begin(reply, t.pending + t.mismatch, offset, limit, sources->count, err))
            return -1;
        reply->states[0] = (struct cc_queue_total){m->total.expected, m->total.expected_bytes};
        reply->states[1] = (struct cc_queue_total){
            m->total.expected - t.pending - t.mismatch,
            m->total.expected_bytes - t.pending_bytes - t.mismatch_bytes};
        reply->states[2] = (struct cc_queue_total){t.pending, t.pending_bytes};
        reply->states[3] = (struct cc_queue_total){t.mismatch, t.mismatch_bytes};
        reply->states[4] = (struct cc_queue_total){t.unexpected, t.unexpected_bytes};
        reply->has_states = true;
    } else {
        fprintf(out,
                "job\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
                m->total.expected, m->total.expected_bytes, m->total.expected - t.pending - t.mismatch,
                m->total.expected_bytes - t.pending_bytes - t.mismatch_bytes, t.pending,
                t.pending_bytes, t.mismatch, t.mismatch_bytes, t.unexpected, t.unexpected_bytes);
    }
    for (size_t i = 0; i < sources->count; i++) {
        struct supplier *s = sources->items + i;
        s->last = NULL;
        if (reply) {
            memcpy(reply->suppliers[i].uuid, s->uuid, 37);
            reply->suppliers[i].total = (struct cc_queue_total){s->count, s->bytes};
        } else {
            fprintf(out, "supplier\t%s\t%" PRIu64 "\t%" PRIu64 "\n", s->uuid, s->count, s->bytes);
        }
    }
    static const char *const names[] = {"recorded", "new", "intent", "ready", "conflict", "extra"};
    for (size_t i = 0; i < m->count && limit; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Job status cancelled");
        const struct migration_row *row = m->rows + i;
        enum status_kind state = job_state(row);
        if (state == recorded || state == extra)
            continue;
        if (offset) {
            offset--;
            continue;
        }
        if (reply) {
            struct cc_queue_row *entry = &reply->rows[reply->length++];
            entry->dest = strdup(row->plan->dest);
            if (!entry->dest)
                return cc_fail(err, "Cannot retain queue path");
            entry->bytes = payload(row->plan);
            entry->reason = state == pending_new ? "Pending"
                            : state == pending_intent ? "Started, awaiting verification"
                            : state == pending_ready ? "Staged, verify publication"
                                                     : "Approval conflict";
            if (suppliers(sources, row->plan, state, NULL, entry, err))
                return -1;
            --limit;
            continue;
        }
        fputs("pending\t", out);
        const unsigned char *p = (const unsigned char *)row->plan->dest;
        for (; *p; p++) {
            if (*p < 32 || *p >= 127 || *p == '%')
                fprintf(out, "%%%02X", *p);
            else
                fputc(*p, out);
        }
        fprintf(out, "\t%" PRIu64 "\t%s\t", payload(row->plan), names[state]);
        if (suppliers(sources, row->plan, state, out, NULL, err))
            return -1;
        fputc('\n', out);
        limit--;
    }
    return !reply && (fflush(out) || ferror(out)) ? cc_fail(err, "Cannot write job status") : 0;
}

int cc_migration_status(const char *target, const struct cc_placement *items, size_t n,
                        const char *expected, int target_fd, uint64_t offset, uint64_t limit,
                        FILE *out, struct cc_error *err)
{
    if (!items || !n || !out)
        return cc_fail(err, "Job status requires an approved plan");
    struct cc_book book;
    struct migration m = {0};
    struct source_totals sources = {0};
    int rc = open_job(&book, target, expected, target_fd, err);
    if (!rc)
        rc = join_rows(&m, &book, items, n, false, err);
    if (!rc)
        rc = status_report(&m, &sources, offset, limit, out, err);
    if (!rc)
        rc = cc_book_check(&book, err);
    if (!rc && cc_active_job && cc_active_job->queue) {
        struct cc_queue_reply *reply = cc_active_job->queue;
        reply->connected = true;
        memcpy(reply->archive, book.uuid, 37);
        memcpy(reply->publication, book.digest, 32);
        reply->generation = book.sequence;
    }
    free(sources.items);
    free(m.rows);
    cc_book_close(&book);
    return rc;
}

#else
int cc_verify_migration(const char *target, const struct cc_placement *items, size_t n,
                        const char *expected, int target_fd, struct cc_migration *report,
                        struct cc_error *err)
{
    (void)target;
    (void)items;
    (void)n;
    (void)expected;
    (void)target_fd;
    (void)report;
    return cc_fail(err, "Windows migration verification unavailable");
}
int cc_migration_status(const char *target, const struct cc_placement *items, size_t n,
                        const char *expected, int target_fd, uint64_t offset, uint64_t limit,
                        FILE *out, struct cc_error *err)
{
    (void)offset;
    (void)limit;
    (void)out;
    return cc_verify_migration(target, items, n, expected, target_fd, NULL, err);
}
#endif
