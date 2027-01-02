#include "internal.h"
#include "maintenance_internal.h"

#ifndef _WIN32

/* Only the ledger supplies expected names. Never infer ownership from a hash.
 * Keep a second index of committed, nonempty keys for exact lookups as we
 * walk. Only untracked paths require copies of their names. */
enum result { missing, verified, pending, content, metadata, type };

struct known {
    const struct cc_operation *op;
    size_t matches;
    enum result result;
    bool seen;
};

struct extra {
    char *path;
    struct known *match;
    uint64_t bytes;
    const char *kind;
};

struct inventory {
    struct known *rows, **keys;
    struct extra *extra;
    size_t count, keys_count, extras, capacity, visited;
};

static const char *name(const struct known *r)
{
    return r->op->item.dest;
}

static const struct cc_entry *entry(const struct known *r)
{
    return &r->op->item.origins->entry;
}

static int by_name(const void *x, const void *y)
{
    return cc_transfer_order(name(x), name(y));
}

static int by_extra(const void *x, const void *y)
{
    const struct extra *a = x, *b = y;
    return cc_transfer_order(a->path, b->path);
}

static int by_key(const void *x, const void *y)
{
    const struct known *const *a = x, *const *b = y;
    return cc_key_cmp(&entry(*a)->key, &entry(*b)->key);
}

static int lookup(const void *key, const void *item)
{
    const struct known *const *row = item;
    return cc_key_cmp(key, &entry(*row)->key);
}

static int prepare(struct inventory *inv, const struct cc_book *book, struct cc_error *err)
{
    inv->count = book->count;
    inv->rows = calloc(book->count ? book->count : 1, sizeof(*inv->rows));
    inv->keys = calloc(book->count ? book->count : 1, sizeof(*inv->keys));
    if (!inv->rows || !inv->keys)
        return cc_fail(err, "Cannot allocate archive inventory");
    for (size_t i = 0; i < book->count; i++)
        inv->rows[i].op = book->ops + i;
    qsort(inv->rows, inv->count, sizeof(*inv->rows), by_name);
    for (size_t i = 0; i < inv->count; i++) {
        struct known *row = inv->rows + i;
        if (row->op->state != CC_COMPLETE)
            row->result = pending;
        else if (entry(row)->kind == CC_FILE && entry(row)->key.size)
            inv->keys[inv->keys_count++] = row;
    }
    qsort(inv->keys, inv->keys_count, sizeof(*inv->keys), by_key);
    return 0;
}

static struct known *find_name(struct inventory *inv, const char *path, bool *parent)
{
    size_t lo = 0, hi = inv->count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int cmp = cc_transfer_order(name(inv->rows + mid), path);
        if (!cmp)
            return inv->rows + mid;
        if (cmp < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < inv->count) {
        const char *next = name(inv->rows + lo);
        size_t len = strlen(path);
        *parent = !strncmp(path, next, len) && next[len] == '/';
    }
    return NULL;
}

static int remember(struct inventory *inv, const char *path, struct known *match, uint64_t bytes,
                    struct cc_error *err)
{
    if (inv->extras == inv->capacity) {
        size_t cap = inv->capacity ? 2 * inv->capacity : 64;
        if (cap <= inv->capacity || cap > SIZE_MAX / sizeof(*inv->extra))
            return cc_fail(err, "Too many untracked paths");
        void *tmp = realloc(inv->extra, cap * sizeof(*inv->extra));
        if (!tmp)
            return cc_fail(err, "Cannot allocate untracked paths");
        inv->extra = tmp;
        inv->capacity = cap;
    }
    char *copy = strdup(path);
    if (!copy)
        return cc_fail(err, "Cannot allocate untracked path");
    inv->extra[inv->extras++] = (struct extra){copy, match, bytes, "untracked"};
    return 0;
}

static int observe(void *context, int fd, const char *path, const struct stat *st,
                   struct cc_error *err)
{
    struct inventory *inv = context;
    bool parent = false, regular = S_ISREG(st->st_mode);
    struct known *row = find_name(inv, path, &parent), *match = NULL;
    if (parent && !regular)
        return 0;
    if (row && row->seen)
        return cc_fail(err, "Path enumerated twice: %s", path);
    if (++inv->visited == 1 || !(inv->visited % 100))
        cc_progress("Inspecting archive. Checked %zu paths.\n", inv->visited);
    struct cc_key key = {0};
    if (regular) {
        if (cc_hash_fd(fd, &key, err))
            return cc_fail(err, "Cannot hash archive path: %s", path);
        if (key.size && (!row || row->result == pending || entry(row)->kind != CC_FILE ||
                         cc_key_cmp(&key, &entry(row)->key))) {
            struct known **hit = bsearch(&key, inv->keys, inv->keys_count, sizeof(*hit), lookup);
            if (hit) {
                match = *hit;
                match->matches++;
            }
        }
    }
    if (!row)
        return remember(inv, path, match, key.size, err);
    row->seen = true;
    if (row->result == pending)
        return 0;
    const struct cc_entry *e = entry(row);
    struct cc_error problem = {0};
    if (regular != (e->kind == CC_FILE))
        row->result = type;
    else if (regular && cc_key_cmp(&key, &e->key))
        row->result = content;
    else if (cc_metadata(fd, e, false, &problem))
        row->result = metadata;
    else
        row->result = verified;
    return 0;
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

void cc_relocation_paths(const char *phase, const char *from, const char *to)
{
    FILE *out = cc_output();
    fprintf(out, "relocation\t%s\t", phase);
    field(out, from);
    fputc('\t', out);
    field(out, to);
    fputc('\n', out);
}

/* Disallow moving a directory containing anything other than recorded
 * placements and their structural parents. Never follow a symlink. */
static int managed(void *context, int fd, const char *path, const struct stat *st,
                   struct cc_error *err)
{
    (void)fd;
    bool parent = false;
    struct known *item = find_name(context, path, &parent);
    if ((item && item->op->state == CC_COMPLETE &&
         (S_ISDIR(st->st_mode) || st->st_nlink == 1)) ||
        (!item && parent && S_ISDIR(st->st_mode))) {
        return 0;
    }
    return cc_fail(err, "Untracked, pending or multiply linked path in folder: %s", path);
}

int cc_managed_tree(struct cc_book *book, int fd, const char *path, struct cc_error *err)
{
    struct inventory inv = {0};
    int rc = prepare(&inv, book, err);
    if (!rc) {
        rc = cc_visit_folder(fd, path, managed, &inv, err);
    }
    free(inv.rows);
    free(inv.keys);
    return rc;
}

int cc_affected_links(struct cc_book *book, const char *prefix, struct cc_error *err)
{
    FILE *private = cc_active_job ? cc_active_job->links : NULL;
    struct cc_maintenance_reply *reply = cc_maintenance();
    if (reply && !private)
        return cc_fail(err, "Archive mapping review needs a private stream");
    FILE *out = private ? private : cc_output();
    size_t n = prefix ? strlen(prefix) : 0;
    uint64_t count = 0;
    for (size_t i = 0; prefix && i < book->count && !cc_cancelled; ++i) {
        const struct cc_placement *p = &book->ops[i].item;
        if (strncmp(prefix, p->dest, n) || (p->dest[n] && p->dest[n] != '/')) {
            continue;
        }
        for (size_t j = 0; j < p->count; ++j) {
            if (cc_cancelled || ferror(out) || count == UINT64_MAX)
                return cc_fail(err, "Incomplete archive mapping review");
            ++count;
            if (reply) {
                if (!cc_archive_detail_write(out, CC_DETAIL_MAPPING, p->origins[j].entry.path,
                                             p->dest, p->origins[j].uuid, 0, NULL, NULL, NULL, NULL))
                    return cc_fail(err, "Incomplete archive mapping review");
                continue;
            }
            fprintf(out, "link\t%s\t", p->origins[j].uuid);
            field(out, p->origins[j].entry.path);
            fputc('\t', out);
            field(out, p->dest);
            fputc('\n', out);
        }
    }
    if (cc_cancelled || ferror(out) || fflush(out) || cc_book_check(book, err))
        return cc_fail(err, "Incomplete archive mapping review");
    if (reply) {
        reply->links = count;
        reply->has_links = true;
    } else if (private)
        fprintf(cc_output(), "links\t%" PRIu64 "\n", count);
    return 0;
}

static bool finding(FILE *out, const char *kind, const char *path, const char *original,
                    uint64_t bytes)
{
    struct cc_maintenance_reply *reply = cc_maintenance();
    if (reply) {
        if (!cc_archive_detail_write(out, CC_DETAIL_FINDING, path, original, kind, bytes,
                                     NULL, NULL, NULL, NULL))
            return false;
        ++reply->inspection.count;
        return true;
    }
    fprintf(out, "finding\t%s\t", kind);
    field(out, path);
    fputc('\t', out);
    field(out, original);
    fprintf(out, "\t%" PRIu64 "\n", bytes);
    return !ferror(out);
}

static int report(struct inventory *inv, const struct cc_book *book, uint64_t offset,
                  uint64_t limit, struct cc_error *err)
{
    static const char *const labels[] = {"missing", "verified", "pending",
                                         "content", "metadata", "type"};
    size_t counts[type + 1] = {0}, candidates = 0, ambiguous = 0;
    for (size_t i = 0; i < inv->count; i++)
        counts[inv->rows[i].result]++;
    if (inv->extras)
        qsort(inv->extra, inv->extras, sizeof(*inv->extra), by_extra);
    for (size_t i = 0; i < inv->extras; i++) {
        struct extra *item = inv->extra + i;
        const struct known *match = item->match;
        if (!match)
            continue;
        if (match->result == verified || match->result == metadata)
            item->kind = "duplicate";
        else if (match->result == missing && match->matches == 1) {
            item->kind = "candidate";
            candidates++;
        } else {
            item->kind = "ambiguous";
            ambiguous++;
        }
    }
    if (cc_cancelled || cc_book_check(book, err))
        return cc_fail(err, "Archive inspection interrupted or destination changed");
    size_t changed = counts[content] + counts[metadata] + counts[type];
    FILE *out = cc_output();
    struct cc_maintenance_reply *reply = cc_maintenance();
    if (reply) {
        if (!cc_active_job->output)
            return cc_fail(err, "Archive inspection needs a private stream");
        reply->kind = CC_MAINT_INSPECT;
        memcpy(reply->uuid, book->uuid, sizeof(reply->uuid));
        reply->inspection.verified = counts[verified];
        reply->inspection.missing = counts[missing];
        reply->inspection.changed = changed;
        reply->inspection.extras = inv->extras;
        reply->inspection.candidates = candidates;
        reply->inspection.ambiguous = ambiguous;
        reply->inspection.pending = counts[pending];
    } else
        fprintf(out, "inventory\t%s\t%zu\t%zu\t%zu\t%zu\t%zu\t%zu\t%zu\n", book->uuid,
                counts[verified], counts[missing], changed, inv->extras, candidates, ambiguous,
                counts[pending]);
    for (size_t i = 0; i < inv->count && limit; i++) {
        const struct known *row = inv->rows + i;
        if (row->result == verified)
            continue;
        if (offset) {
            offset--;
            continue;
        }
        const struct cc_entry *e = entry(row);
        if (cc_cancelled || !finding(out, labels[row->result], name(row), "",
                                     e->kind == CC_FILE ? e->key.size : 0))
            return cc_fail(err, "Cannot complete archive inventory report");
        limit--;
    }
    for (size_t i = offset; i < inv->extras && limit; i++, limit--) {
        const struct extra *item = inv->extra + i;
        if (cc_cancelled || !finding(out, item->kind, item->path,
                                     item->match ? name(item->match) : "", item->bytes))
            return cc_fail(err, "Cannot complete archive inventory report");
    }
    if (fflush(out) || ferror(out) || cc_cancelled)
        return cc_fail(err, "Cannot complete archive inventory report");
    if (counts[verified] != inv->count || inv->extras) {
        cc_fail(err, "Archive requires review. No files or records changed");
        return 2;
    }
    return 0;
}

int cc_archive_inspect(const char *target, uint64_t offset, uint64_t limit, struct cc_error *err)
{
    struct cc_book book;
    struct inventory inv = {0};
    int rc = -1;
    if (cc_book_open(&book, target, false, err))
        goto done;
    if (book.db < 0) {
        cc_fail(err, "Choose a destination with an existing archive");
        goto done;
    }
    if (!prepare(&inv, &book, err) && !cc_walk_target(&book, observe, &inv, err))
        rc = report(&inv, &book, offset, limit, err);
done:
    for (size_t i = 0; i < inv.extras; i++)
        free(inv.extra[i].path);
    free(inv.extra);
    free(inv.keys);
    free(inv.rows);
    cc_book_close(&book);
    return rc;
}
#else
int cc_archive_inspect(const char *target, uint64_t offset, uint64_t limit, struct cc_error *err)
{
    (void)target;
    (void)offset;
    (void)limit;
    return cc_fail(err, "Windows archive inventory unavailable");
}
#endif
