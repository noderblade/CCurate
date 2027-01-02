#include "internal.h"
#include "maintenance_internal.h"

#ifndef _WIN32
#include <time.h>

/* The local schedule is independent of the archive and project. The saved
 * chain tip binds every check to one exact prefix of the append-only book.
 * A later run can adopt new operations without confusing a fork for a resume. */
static const char *const labels[] = {"due", "failed", "skipped", "verified"};
static const char *const reasons[] = {"ok", "pending", "inaccessible", "content", "metadata",
                                      "unstable"};
static const char *const mode_labels[] = {"configured", "due", "all", "path"};

struct observation {
    const char *path;
    uint64_t bytes, success, attempt, serial, last_read;
    enum cc_check_reason reason;
    enum cc_schedule_state result;
};

struct schedule {
    char uuid[37];
    uint64_t days, end, scope_success, scope_read;
    uint8_t digest[32];
    const char *scope;
    struct observation *rows;
    size_t count;
    struct stat original;
    struct cc_schedule_run run;
    uint8_t *image;
};

static uint64_t read64(const uint8_t *p)
{
    uint64_t value = 0;
    for (unsigned i = 8; i;)
        value = (value << 8) | p[--i];
    return value;
}

static void write64(FILE *f, uint64_t value)
{
    for (unsigned i = 0; i < 8; i++) {
        fputc(value & 255, f);
        value >>= 8;
    }
}

static bool in_scope(const char *scope, const char *path)
{
    size_t n = strlen(scope);
    return !n || (!strncmp(scope, path, n) && (!path[n] || path[n] == '/'));
}

/* Header, scope and rows are followed by SHA-256. Paths use a terminating
 * zero byte and preserve raw POSIX names. Check bounds before every field. */
static int decode(struct schedule *s, size_t length)
{
    uint8_t checksum[32];
    if (length < 101 + 66 + 1 + 32 || cc_sha256(s->image, length - 32, checksum) ||
        memcmp(checksum, s->image + length - 32, 32) || memcmp(s->image, "CCAUDIT3", 8))
        return -1;
    const uint8_t *p = s->image + 8, *end = s->image + length - 32;
    memcpy(s->uuid, p, 37);
    if (s->uuid[36] || strspn(s->uuid, "0123456789abcdefABCDEF-") != 36)
        return -1;
    s->days = read64(p + 37);
    s->end = read64(p + 45);
    memcpy(s->digest, p + 53, 32);
    uint64_t count = read64(p + 85);
    p += 93;
    s->run = (struct cc_schedule_run){read64(p), read64(p + 8), read64(p + 16), read64(p + 24),
                               read64(p + 32), read64(p + 40), p[48], p[49] != 0};
    const struct cc_schedule_run *run = &s->run;
    if (run->mode >= CC_SCHEDULE_MODES || p[49] > 1 || run->checked > run->requested ||
        run->failures > run->checked || run->skips > run->checked - run->failures ||
        run->started > INT64_MAX || run->finished > INT64_MAX ||
        (!run->interrupted && run->requested != run->checked)) {
        return -1;
    }
    s->scope_success = read64(p + 50);
    s->scope_read = read64(p + 58);
    if (s->scope_success > INT64_MAX || s->scope_read > INT64_MAX)
        return -1;
    p += 66;
    if (!s->days || s->days > 36500 || s->end < 256 + 84 || s->end > INT64_MAX || !count ||
        count > (uint64_t)(end - p) / 44)
        return -1;
    const uint8_t *nul = memchr(p, 0, end - p);
    s->scope = (const char *)p;
    if (!nul || (*s->scope && !cc_safe_dest(s->scope)))
        return -1;
    p = nul + 1;
    s->count = (size_t)count;
    s->rows = calloc(s->count, sizeof(*s->rows));
    if (!s->rows)
        return -1;
    for (size_t i = 0; i < s->count; i++) {
        if (end - p < 44 || cc_cancelled)
            return -1;
        struct observation *row = s->rows + i;
        row->bytes = read64(p);
        row->success = read64(p + 8);
        row->attempt = read64(p + 16);
        row->serial = read64(p + 24);
        row->last_read = read64(p + 32);
        row->result = p[40];
        row->reason = p[41];
        p += 42;
        nul = memchr(p, 0, end - p);
        row->path = (const char *)p;
        if (!nul || !cc_safe_dest(row->path) || !in_scope(s->scope, row->path) ||
            row->result >= CC_SCHEDULE_STATES || row->success > INT64_MAX || row->attempt > INT64_MAX ||
            row->reason >= CC_CHECK_REASONS || row->last_read > INT64_MAX ||
            (i && row->serial <= row[-1].serial) ||
            (row->result == CC_SCHEDULE_FAILED && row->reason <= CC_CHECK_PENDING) ||
            (row->result == CC_SCHEDULE_SKIPPED && row->reason != CC_CHECK_PENDING) ||
            ((row->result == CC_SCHEDULE_DUE || row->result == CC_SCHEDULE_VERIFIED) && row->reason != CC_CHECK_OK) ||
            (row->result == CC_SCHEDULE_DUE && (row->success || row->attempt || row->last_read)) ||
            (row->result != CC_SCHEDULE_DUE && !row->attempt) ||
            (row->result == CC_SCHEDULE_VERIFIED && row->success != row->attempt))
            return -1;
        p = nul + 1;
    }
    return p == end ? 0 : -1;
}

static int load(struct schedule *s, const char *file, bool create, struct cc_error *err)
{
    int fd = open(file, CC_READ_FLAGS);
    if (fd < 0 && errno == ENOENT && create)
        return 0;
    if (fd < 0)
        return cc_fail(err, "Open an existing audit schedule or create one first");
    FILE *f = fdopen(fd, "rb");
    struct stat after;
    char magic[8];
    bool ok = f && !fstat(fd, &s->original) && S_ISREG(s->original.st_mode) &&
              s->original.st_nlink == 1 && s->original.st_size > 0 &&
              (uint64_t)s->original.st_size <= SIZE_MAX && pread(fd, magic, 8, 0) == 8 &&
              !memcmp(magic, "CCAUDIT3", 8);
    if (ok) {
        size_t length = s->original.st_size;
        s->image = malloc(length);
        ok = s->image && fread(s->image, 1, length, f) == length && !fstat(fd, &after) &&
             cc_unchanged(&after, &s->original) && !decode(s, length);
    }
    if (f)
        fclose(f);
    else
        close(fd);
    return ok ? 0 : cc_fail(err, "Cancelled, invalid or damaged audit schedule");
}

static int encode(const struct schedule *s, char **data, size_t *length)
{
    FILE *f = open_memstream(data, length);
    if (!f)
        return -1;
    fwrite("CCAUDIT3", 1, 8, f);
    fwrite(s->uuid, 1, 37, f);
    write64(f, s->days);
    write64(f, s->end);
    fwrite(s->digest, 1, 32, f);
    write64(f, s->count);
    write64(f, s->run.started);
    write64(f, s->run.finished);
    write64(f, s->run.requested);
    write64(f, s->run.checked);
    write64(f, s->run.failures);
    write64(f, s->run.skips);
    fputc(s->run.mode, f);
    fputc(s->run.interrupted, f);
    write64(f, s->scope_success);
    write64(f, s->scope_read);
    fwrite(s->scope, 1, strlen(s->scope) + 1, f);
    for (size_t i = 0; i < s->count; i++) {
        const struct observation *row = s->rows + i;
        write64(f, row->bytes);
        write64(f, row->success);
        write64(f, row->attempt);
        write64(f, row->serial);
        write64(f, row->last_read);
        fputc(row->result, f);
        fputc(row->reason, f);
        fwrite(row->path, 1, strlen(row->path) + 1, f);
    }
    int bad = ferror(f);
    return fclose(f) || bad ? -1 : 0;
}

static int save(const struct schedule *s, const char *file, const struct cc_book *book,
                bool observations, struct cc_error *err)
{
    char *data = NULL, *temp = NULL, *dir = strdup(file);
    size_t length = 0;
    uint8_t digest[32];
    int rc = -1;
    if (!dir || !strrchr(dir, '/') || asprintf(&temp, "%s.new.XXXXXX", file) < 0 ||
        encode(s, &data, &length) || cc_sha256(data, length, digest))
        goto done;
    strrchr(dir, '/')[1] = 0;
    int parent = open(dir, CC_DIR_FLAGS);
    if (parent < 0)
        goto done;
    int fd = mkstemp(temp);
    if (fd >= 0) {
        FILE *f = fdopen(fd, "wb");
        bool ok = f && fwrite(data, 1, length, f) == length && fwrite(digest, 1, 32, f) == 32 &&
                  !fflush(f) && !cc_sync(fd);
        if (f) {
            if (fclose(f))
                ok = false;
        } else
            close(fd);
        if (ok && (observations || !cc_cancelled) && !cc_book_check(book, err)) {
            struct stat now;
            if (s->image) {
                if (!lstat(file, &now) && cc_unchanged(&now, &s->original))
                    rc = rename(temp, file);
            } else
                rc = link(temp, file);
        }
        if (rc || !s->image)
            unlink(temp);
        if (!rc)
            rc = cc_sync(parent);
    }
    close(parent);
done:
    free(data);
    free(temp);
    free(dir);
    return rc ? cc_fail(err, "Cannot safely publish the audit schedule. Reopen to check it") : 0;
}

static uint64_t next_due(const struct schedule *s, const struct observation *row)
{
    return row->result == CC_SCHEDULE_VERIFIED ? row->success + s->days * 86400 : 0;
}

static enum cc_schedule_state status(const struct schedule *s, const struct observation *row,
                                uint64_t now)
{
    if (row->result == CC_SCHEDULE_VERIFIED && (now < row->success || now >= next_due(s, row)))
        return CC_SCHEDULE_DUE;
    return row->result;
}

static void field(FILE *out, const char *path)
{
    while (*path) {
        unsigned char ch = *path++;
        if (ch < 32 || ch >= 127 || ch == '%')
            fprintf(out, "%%%02X", ch);
        else
            fputc(ch, out);
    }
}

static bool matches(const char *filter, enum cc_schedule_state result)
{
    return !filter || !strcmp(filter, "all") || !strcmp(labels[result], filter) ||
           (!strcmp(filter, "attention") && result != CC_SCHEDULE_VERIFIED) ||
           (!strcmp(filter, "upcoming") && result == CC_SCHEDULE_VERIFIED);
}

static int deadline_order(const void *left, const void *right)
{
    const struct observation *a = left, *b = right;
    /* All rows in the schedule share one interval. */
    if (a->success != b->success)
        return a->success < b->success ? -1 : 1;
    return (a->serial > b->serial) - (a->serial < b->serial);
}

static int report(const struct schedule *s, const struct cc_check_request *query,
                  struct cc_error *err)
{
    uint64_t offset = query->offset, limit = query->limit;
    const char *filter = query->filter;
    uint64_t totals[CC_SCHEDULE_STATES] = {0};
    uint64_t now = time(NULL);
    uint64_t selected = 0, earliest = 0, oldest = 0, checked = 0;
    for (size_t i = 0; i < s->count; i++) {
        const struct observation *row = s->rows + i;
        enum cc_schedule_state state = status(s, row, now);
        ++totals[state];
        selected += matches(filter, state);
        if (state == CC_SCHEDULE_VERIFIED && (!earliest || next_due(s, row) < earliest)) {
            earliest = next_due(s, row);
        }
        if (row->success) {
            ++checked;
            if (!oldest || row->success < oldest) {
                oldest = row->success;
            }
        }
    }
    FILE *out = cc_output();
    struct cc_maintenance_reply *reply = cc_maintenance();
    if (reply) {
        struct cc_schedule_page *page = &reply->schedule;
        reply->scope = strdup(s->scope);
        if (!reply->scope)
            return cc_fail(err, "Cannot retain audit schedule scope");
        memcpy(reply->uuid, s->uuid, sizeof(reply->uuid));
        memcpy(reply->digest, s->digest, sizeof(reply->digest));
        /* The schedule checksum also covers individual item timestamps
         * and outcomes. Header counts alone cannot identify a new run. */
        memcpy(page->version.publication, s->image + s->original.st_size - 32, 32);
        memcpy(page->version.totals, totals, sizeof(totals));
        page->run = s->run;
        page->days = s->days;
        page->count = s->count;
        page->selected = selected;
        page->earliest = earliest;
        page->checked = checked;
        page->oldest = oldest;
        page->scope_success = s->scope_success;
        page->scope_read = s->scope_read;
        reply->offset = offset;
        uint64_t available = offset < selected ? selected - offset : 0;
        size_t rows = available < limit ? available : limit;
        if (rows && !(page->rows = calloc(rows, sizeof(*page->rows))))
            return cc_fail(err, "Cannot retain audit schedule rows");
    } else {
        fprintf(out, "schedule\t%s\t%" PRIu64 "\t", s->uuid, s->days);
        field(out, s->scope);
        fprintf(out, "\t%zu", s->count);
        for (size_t i = 0; i < CC_SCHEDULE_STATES; i++)
            fprintf(out, "\t%" PRIu64, totals[i]);
        fputc('\n', out);
        if (filter) {
            const struct cc_schedule_run *run = &s->run;
            fprintf(out, "run\t%s\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                         "\t%" PRIu64 "\t%" PRIu64 "\t%u\t%" PRIu64 "\t%" PRIu64
                         "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
                    mode_labels[run->mode], run->started, run->finished, run->requested,
                    run->checked, run->failures, run->skips, (unsigned)run->interrupted,
                    selected, earliest, checked, oldest, s->scope_success, s->scope_read);
        }
    }
    /* The durable image was already published in serial order. Only the
     * disposable report may reorder observations to show the next deadlines. */
    if (filter && !strcmp(filter, "upcoming") && limit && selected > 1)
        qsort(s->rows, s->count, sizeof(*s->rows), deadline_order);
    for (uint64_t i = 0; i < s->count && limit; ++i) {
        const struct observation *row = s->rows + i;
        if (!matches(filter, status(s, row, now))) {
            continue;
        }
        if (offset) {
            --offset;
            continue;
        }
        --limit;
        if (reply) {
            struct cc_schedule_row *r = reply->schedule.rows + reply->schedule.length++;
            r->path = strdup(row->path);
            if (!r->path)
                return cc_fail(err, "Cannot retain audit path");
            r->state = status(s, row, now);
            r->reason = row->reason;
            r->success = row->success;
            r->attempt = row->attempt;
            r->serial = row->serial;
            r->last_read = row->last_read;
            r->deadline = next_due(s, row);
            r->bytes = row->bytes;
            continue;
        }
        fputs("check\t", out);
        field(out, row->path);
        fprintf(out, "\t%s\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64,
                labels[status(s, row, now)], row->success, row->attempt, next_due(s, row),
                row->bytes);
        if (filter) {
            fprintf(out, "\t%s\t%" PRIu64 "\t%" PRIu64, reasons[row->reason],
                    row->last_read, row->serial);
        }
        fputc('\n', out);
    }
    if (reply) {
        reply->kind = CC_MAINT_SCHEDULE;
        return 0;
    }
    return fflush(out) || ferror(out) ? cc_fail(err, "Cannot write audit status") : 0;
}

static int extend(struct schedule *s, struct cc_book *book, const char *file, uint64_t days,
                  const char *scope, struct cc_error *err)
{
    if (book->db < 0 || !book->count || cc_overlap(book->path, file))
        return cc_fail(err, "Choose an existing archive and keep the schedule outside it");
    for (size_t i = 0; i < book->nsources; i++)
        if (cc_overlap(book->sources[i].root, file))
            return cc_fail(err, "Keep the audit schedule outside original source folders");
    if (s->image) {
        uint8_t prior[32];
        if (strcmp(s->uuid, book->uuid) || book->end < s->end ||
            pread(book->db, prior, 32, (off_t)(s->end - 32)) != 32 || memcmp(prior, s->digest, 32))
            return cc_fail(err, "Different archive or ledger history. Reconnect the original");
        if (days && strcmp(s->scope, scope ? scope : ""))
            return cc_fail(err, "Use a separate schedule file for a different scope");
    } else {
        memcpy(s->uuid, book->uuid, 37);
        s->scope = scope ? scope : "";
    }
    if (days) {
        s->days = days;
    }
    size_t count = 0;
    for (size_t i = 0; i < book->count; i++) {
        count += in_scope(s->scope, book->ops[i].item.dest);
    }
    if (!count || count > SIZE_MAX / sizeof(*s->rows)) {
        return cc_fail(err, "Unknown or inconsistent audit scope");
    }
    /* Ledger serials survive physical mapping changes. Merge them in order,
     * and retain only observations whose names have not been touched since
     * the prior publication. Moving away and back still requires a check. */
    struct observation *rows = calloc(count, sizeof(*rows));
    if (!rows) {
        return cc_fail(err, "Cannot allocate audit state");
    }
    const struct cc_event *events = book->events;
    while (events && events->end <= s->end) {
        events = events->next;
    }
    size_t j = 0, prior = 0, retained = 0;
    for (size_t i = 0; i < book->count; i++) {
        const struct cc_operation *op = book->ops + i;
        const struct cc_placement *p = &op->item;
        if (!in_scope(s->scope, p->dest)) {
            continue;
        }
        if (cc_cancelled) {
            free(rows);
            return cc_fail(err, "Schedule update cancelled");
        }
        const struct cc_entry *e = &p->origins->entry;
        uint64_t bytes = e->kind == CC_FILE ? e->key.size : 0;
        struct observation *row = rows + j++;
        row->path = p->dest;
        row->serial = op->serial;
        row->bytes = bytes;
        while (prior < s->count && s->rows[prior].serial < op->serial) {
            ++prior;
        }
        if (prior < s->count && s->rows[prior].serial == op->serial) {
            const struct observation *previous = &s->rows[prior++];
            bool moved = false;
            for (const struct cc_event *ev = events; ev; ev = ev->next) {
                if (in_scope(ev->from, previous->path)) {
                    moved = true;
                    break;
                }
            }
            if (!moved) {
                if (strcmp(previous->path, p->dest) || previous->bytes != bytes) {
                    free(rows);
                    return cc_fail(err, "Archive and saved schedule do not agree");
                }
                *row = *previous;
                ++retained;
            }
        }
    }
    /* Never attribute a complete pass to a changed set of placements. */
    if (retained != s->count || retained != count)
        s->scope_success = s->scope_read = 0;
    free(s->rows);
    s->rows = rows;
    s->count = count;
    memcpy(s->digest, book->digest, 32);
    s->end = book->end;
    return 0;
}

static bool selected_for_run(const struct cc_check_request *query, const struct schedule *s,
                             const struct observation *row)
{
    if (query->path) {
        return !strcmp(query->path, row->path);
    }
    return query->all || status(s, row, s->run.started) != CC_SCHEDULE_VERIFIED;
}

static int run_checks(struct schedule *s, struct cc_book *book,
                      const struct cc_check_request *query, struct cc_error *err)
{
    time_t start = time(NULL);
    if (start <= 0) {
        return cc_fail(err, "Cannot timestamp this audit");
    }
    struct cc_schedule_run *run = &s->run;
    *run = (struct cc_schedule_run){.started = (uint64_t)start,
                             .mode = query->path ? CC_SCHEDULE_ONE_PATH : query->all ? CC_SCHEDULE_COMPLETE_SCOPE : CC_SCHEDULE_DUE_ONLY};
    for (size_t i = 0; i < s->count; i++) {
        run->requested += selected_for_run(query, s, s->rows + i);
    }
    if (query->path && run->requested != 1) {
        return cc_fail(err, "Choose an exact recorded output in this schedule");
    }
    size_t j = 0;
    bool has_files = false, read_all = true;
    for (size_t i = 0; i < book->count && !cc_cancelled; i++) {
        const struct cc_operation *op = book->ops + i;
        if (!in_scope(s->scope, op->item.dest)) {
            continue;
        }
        struct observation *row = s->rows + j++;
        if (!selected_for_run(query, s, row)) {
            continue;
        }
        if (!run->checked || run->checked + 1 == run->requested || !((run->checked + 1) % 100)) {
            cc_progress("Checking %" PRIu64 " of %" PRIu64 " recorded outputs.\n",
                        run->checked + 1, run->requested);
        }
        struct cc_error problem = {0};
        const struct cc_entry *entry = &op->item.origins->entry;
        enum cc_check_reason reason = CC_CHECK_PENDING;
        enum cc_schedule_state result = CC_SCHEDULE_SKIPPED;
        if (op->state == CC_COMPLETE) {
            result = cc_verify_observation(book->root, row->path, entry, true, &reason,
                                           &problem) ? CC_SCHEDULE_FAILED : CC_SCHEDULE_VERIFIED;
        }
        if (cc_cancelled) {
            break; /* The interrupted read cannot change this row. */
        }
        time_t now = time(NULL);
        if (now <= 0) {
            return cc_fail(err, "Cannot timestamp this audit");
        }
        row->attempt = (uint64_t)now;
        row->reason = reason;
        row->result = result;
        if (result == CC_SCHEDULE_VERIFIED) {
            row->success = row->attempt;
        } else if (result == CC_SCHEDULE_SKIPPED) {
            ++run->skips;
        } else if (++run->failures <= 20) {
            cc_progress("Failed check for %s. %s\n", row->path, problem.message);
        }
        if (entry->kind == CC_FILE) {
            has_files = true;
            if (result == CC_SCHEDULE_VERIFIED || reason == CC_CHECK_METADATA)
                row->last_read = row->attempt;
            else
                read_all = false;
        }
        ++run->checked;
    }
    time_t finished = time(NULL);
    if (finished <= 0) {
        return cc_fail(err, "Cannot timestamp this audit");
    }
    run->finished = (uint64_t)finished;
    if (cc_cancelled && run->checked < run->requested) {
        run->interrupted = true;
        if (!run->checked) {
            return cc_fail(err, "Audit cancelled. Prior state retained");
        }
        cc_fail(err, "Audit interrupted after %" PRIu64 " of %" PRIu64
                     " outputs. Review partial results and retry outstanding work",
                run->checked, run->requested);
        return 2;
    }
    if (run->checked == s->count) {
        if (!run->failures && !run->skips)
            s->scope_success = run->finished;
        if (has_files && read_all)
            s->scope_read = run->finished;
    }
    if (run->failures || run->skips) {
        cc_fail(err, "Audit needs review. %" PRIu64 " failed and %" PRIu64 " skipped",
                run->failures, run->skips);
        return 2;
    }
    return 0;
}

int cc_schedule(const struct cc_check_request *query, struct cc_error *err)
{
    if (!query || !query->file || query->days > 36500 ||
        (query->scope && (!query->days || !cc_safe_dest(query->scope))) ||
        (query->path && (!query->target || query->days || !cc_safe_dest(query->path)))) {
        return cc_fail(err, "Invalid local audit schedule, path or scope");
    }
    if (query->filter) {
        bool valid = false;
        for (size_t i = 0; i < CC_SCHEDULE_STATES; ++i) {
            valid |= matches(query->filter, i);
        }
        if (!valid) {
            return cc_fail(err, "Choose all, upcoming, due, failed, skipped, verified or attention");
        }
    }
    struct schedule s = {0};
    struct cc_book book = {.root = -1, .db = -1, .control = -1};
    int rc = load(&s, query->file, query->target && query->days, err);
    if (!rc && query->target) {
        if (cc_book_open(&book, query->target, false, err) ||
            extend(&s, &book, query->file, query->days, query->scope, err)) {
            rc = -1;
        }
        if (!rc && !query->days) {
            rc = run_checks(&s, &book, query, err);
        }
        if (rc >= 0 && (cc_book_check(&book, err) ||
                        save(&s, query->file, &book, !query->days && s.run.checked, err))) {
            rc = -1;
        }
    }
    if (rc >= 0 && query->target && cc_maintenance()) {
        /* GTK always rereads the durable schedule after a write, including
         * partial or interrupted runs. Do not construct a second report. */
        cc_maintenance()->kind = CC_MAINT_SAVED;
        memcpy(cc_maintenance()->uuid, s.uuid, sizeof(s.uuid));
    } else if (rc >= 0 && report(&s, query, err)) {
        rc = -1;
    }
    cc_book_close(&book);
    free(s.rows);
    free(s.image);
    return rc;
}
#else
int cc_schedule(const struct cc_check_request *query, struct cc_error *err)
{
    (void)query;
    return cc_fail(err, "Windows archive verification unavailable");
}
#endif
