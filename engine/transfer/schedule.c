#include "internal.h"

#ifndef _WIN32
#include <time.h>

/* The local schedule is independent of the archive and project. The saved
 * chain tip binds every check to one exact prefix of the append-only book.
 * A later run can adopt new operations without confusing a fork for a resume. */
enum check_result { due, failed, skipped, verified, results };

struct observation {
    const char *path;
    uint64_t bytes, success, attempt;
    enum check_result result;
};

struct schedule {
    char uuid[37];
    uint64_t days, end;
    uint8_t digest[32];
    const char *scope;
    struct observation *rows;
    size_t count;
    struct stat original;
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
    if (length < 101 + 1 + 32 || cc_sha256(s->image, length - 32, checksum) ||
        memcmp(checksum, s->image + length - 32, 32) || memcmp(s->image, "CCAUDIT1", 8))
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
    if (!s->days || s->days > 36500 || s->end < 256 + 84 || s->end > INT64_MAX || !count ||
        count > (uint64_t)(end - p) / 27)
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
        if (end - p < 27 || cc_cancelled)
            return -1;
        struct observation *row = s->rows + i;
        row->bytes = read64(p);
        row->success = read64(p + 8);
        row->attempt = read64(p + 16);
        row->result = p[24];
        p += 25;
        nul = memchr(p, 0, end - p);
        row->path = (const char *)p;
        if (!nul || !cc_safe_dest(row->path) || !in_scope(s->scope, row->path) ||
            row->result >= results || row->success > INT64_MAX || row->attempt > INT64_MAX ||
            (row->result == due && (row->success || row->attempt)) ||
            (row->result != due && !row->attempt) ||
            (row->result == verified && row->success != row->attempt))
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
              !memcmp(magic, "CCAUDIT1", 8);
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
    fwrite("CCAUDIT1", 1, 8, f);
    fwrite(s->uuid, 1, 37, f);
    write64(f, s->days);
    write64(f, s->end);
    fwrite(s->digest, 1, 32, f);
    write64(f, s->count);
    fwrite(s->scope, 1, strlen(s->scope) + 1, f);
    for (size_t i = 0; i < s->count && !cc_cancelled; i++) {
        const struct observation *row = s->rows + i;
        write64(f, row->bytes);
        write64(f, row->success);
        write64(f, row->attempt);
        fputc(row->result, f);
        fwrite(row->path, 1, strlen(row->path) + 1, f);
    }
    int bad = ferror(f);
    return fclose(f) || bad || cc_cancelled ? -1 : 0;
}

static int save(const struct schedule *s, const char *file, struct cc_error *err)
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
        if (ok && !cc_cancelled) {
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
    return row->result == verified ? row->success + s->days * 86400 : 0;
}

static enum check_result status(const struct schedule *s, const struct observation *row,
                                uint64_t now)
{
    if (row->result == verified && (now < row->success || now >= next_due(s, row)))
        return due;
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

static int report(const struct schedule *s, uint64_t offset, uint64_t limit, struct cc_error *err)
{
    static const char *const labels[] = {"due", "failed", "skipped", "verified"};
    uint64_t totals[results] = {0};
    uint64_t now = time(NULL);
    for (size_t i = 0; i < s->count; i++)
        totals[status(s, s->rows + i, now)]++;
    FILE *out = cc_output();
    fprintf(out, "schedule\t%s\t%" PRIu64 "\t", s->uuid, s->days);
    field(out, s->scope);
    fprintf(out, "\t%zu", s->count);
    for (size_t i = 0; i < results; i++)
        fprintf(out, "\t%" PRIu64, totals[i]);
    fputc('\n', out);
    for (uint64_t i = offset; i < s->count && limit; i++, limit--) {
        const struct observation *row = s->rows + i;
        fputs("check\t", out);
        field(out, row->path);
        fprintf(out, "\t%s\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
                labels[status(s, row, now)], row->success, row->attempt, next_due(s, row),
                row->bytes);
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
    if (book->last_event && book->last_event->end > s->end) {
        /* A retired or remapped path cannot inherit a prior success. */
        s->count = 0;
    }
    if (days)
        s->days = days;
    memcpy(s->digest, book->digest, 32);
    s->end = book->end;
    size_t count = 0;
    for (size_t i = 0; i < book->count; i++)
        count += in_scope(s->scope, book->ops[i].item.dest);
    if (!count || count < s->count || count > SIZE_MAX / sizeof(*s->rows))
        return cc_fail(err, "Unknown or inconsistent audit scope");
    struct observation *rows = realloc(s->rows, count * sizeof(*rows));
    if (!rows)
        return cc_fail(err, "Cannot allocate audit state");
    s->rows = rows;
    size_t j = 0;
    for (size_t i = 0; i < book->count; i++) {
        const struct cc_placement *p = &book->ops[i].item;
        if (!in_scope(s->scope, p->dest))
            continue;
        const struct cc_entry *e = &p->origins->entry;
        uint64_t bytes = e->kind == CC_FILE ? e->key.size : 0;
        if (j < s->count) {
            if (strcmp(rows[j].path, p->dest) || rows[j].bytes != bytes)
                return cc_fail(err, "Archive and saved schedule do not agree");
        } else
            rows[j] = (struct observation){.path = p->dest, .bytes = bytes};
        j++;
    }
    s->count = count;
    return 0;
}

static int run_checks(struct schedule *s, struct cc_book *book, bool all, struct cc_error *err)
{
    size_t j = 0, failed_count = 0, skipped_count = 0;
    for (size_t i = 0; i < book->count; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Audit cancelled. Prior state retained");
        const struct cc_operation *op = book->ops + i;
        if (!in_scope(s->scope, op->item.dest))
            continue;
        struct observation *row = s->rows + j++;
        if (!all && status(s, row, (uint64_t)time(NULL)) == verified)
            continue;
        if (j == 1 || j == s->count || !(j % 100))
            cc_progress("Checking %zu of %zu recorded outputs.\n", j, s->count);
        struct cc_error problem = {0};
        if (op->state != CC_COMPLETE) {
            row->result = skipped;
            skipped_count++;
        } else if (cc_verify_path(book->root, row->path, &op->item.origins->entry, true,
                                  &problem)) {
            row->result = failed;
            if (++failed_count <= 20)
                cc_progress("Failed check for %s. %s\n", row->path, problem.message);
        } else
            row->result = verified;
        time_t now = time(NULL);
        if (now <= 0)
            return cc_fail(err, "Cannot timestamp this audit");
        row->attempt = (uint64_t)now;
        if (row->result == verified)
            row->success = row->attempt;
    }
    if (cc_cancelled)
        return cc_fail(err, "Audit cancelled. Prior state retained");
    if (failed_count || skipped_count) {
        cc_fail(err, "Audit needs review. %zu failed and %zu skipped", failed_count, skipped_count);
        return 2;
    }
    return 0;
}

int cc_schedule(const char *file, const char *target, uint64_t days, const char *scope, bool all,
                uint64_t offset, uint64_t limit, struct cc_error *err)
{
    if (!file || days > 36500 || (scope && !cc_safe_dest(scope)))
        return cc_fail(err, "Invalid local audit schedule or scope");
    struct schedule s = {0};
    struct cc_book book = {.root = -1, .db = -1, .control = -1};
    int rc = load(&s, file, target && days, err);
    if (!rc && target) {
        if (cc_book_open(&book, target, false, err) || extend(&s, &book, file, days, scope, err))
            rc = -1;
        if (!rc && !days)
            rc = run_checks(&s, &book, all, err);
        if (rc >= 0 && (cc_book_check(&book, err) || save(&s, file, err)))
            rc = -1;
    }
    if (rc >= 0 && report(&s, offset, limit, err))
        rc = -1;
    cc_book_close(&book);
    free(s.rows);
    free(s.image);
    return rc;
}
#else
int cc_schedule(const char *file, const char *target, uint64_t days, const char *scope, bool all,
                uint64_t offset, uint64_t limit, struct cc_error *err)
{
    (void)file;
    (void)target;
    (void)days;
    (void)scope;
    (void)all;
    (void)offset;
    (void)limit;
    return cc_fail(err, "Windows archive verification unavailable");
}
#endif
