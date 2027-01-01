/* Per-tab offline result order. Cached entries contain no borrowed paths,
 * pointers into a project or evidence authorizing a transfer. */
#include "internal.h"
#include "ccurate/scratch.h"
#include "search.h"
#include "selection.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum column { natural, name, source, size, paths, sources, plan, status, mtime };

struct result {
    uint32_t id, at; /* catalog slot, then either a row or a digest group */
};

struct cc_search_index {
    struct cc_scratch storage;
    struct result *rows;
    size_t count, bytes;
    char snapshot[65];
    char arguments[];
};

struct item {
    struct result ref;
    uint64_t key;
};

struct build {
    struct cc_project *p;
    struct cc_search_index *index;
    enum column column;
    bool reverse, search, partial, borrowed_ids;
    char **ids;
    struct cc_catalog **scope;
    uint32_t *slots;
    int n;
    uint32_t *ranks;
    size_t capacity, used, allocated;
    struct cc_scratch items_store, names_store, strings_store;
    struct item *items;
    size_t *names, named;
    char *strings;
};

void cc_search_index_clear(struct cc_search_index *index)
{
    if (index)
        cc_scratch_clear(&index->storage);
    free(index);
}

static void clear_build(struct build *b)
{
    if (!b->borrowed_ids)
        free(b->ids);
    cc_scratch_clear(&b->names_store);
    free(b->scope);
    free(b->slots);
    cc_scratch_clear(&b->strings_store);
    cc_scratch_clear(&b->items_store);
    free(b->ranks);
}

static int cancelled(struct cc_error *err)
{
    return cc_fail(err, "Result ordering cancelled");
}

static int read_order(struct build *b, const char *order, struct cc_error *err)
{
    static const char *const keys[] = {"natural", "name", "source", "size", "paths",
                                       "sources", "plan", "status", "mtime"};
    if (*order == '-') {
        b->reverse = true;
        order++;
    }
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); ++i)
        if (!strcmp(order, keys[i])) {
            b->column = (enum column)i;
            return 0;
        }
    return cc_fail(err, "Unknown result sort column");
}

/* Keep argument boundaries. No two paths, query strings or source scopes
 * compare equal because of a separator in a raw filename. */
static struct cc_search_index *identity(struct cc_project *p, const char *op, int n, char **args,
                                        int offset, struct cc_error *err)
{
    size_t bytes = strlen(op) + 1;
    for (int i = 0; i < n; ++i) {
        size_t length = strlen(args[i]) + 1;
        if (length > SIZE_MAX - sizeof(struct cc_search_index) - bytes) {
            cc_fail(err, "Query too large");
            return NULL;
        }
        bytes += length;
    }
    struct cc_search_index *index = calloc(1, sizeof(*index) + bytes);
    if (!index) {
        cc_fail(err, "Cannot allocate query key");
        return NULL;
    }
    memcpy(index->snapshot, p->snapshot, sizeof(index->snapshot));
    strcpy(index->arguments, op);
    index->bytes = strlen(op) + 1;
    for (int i = 0; i < n; ++i) {
        if (i == offset || i == offset + 1)
            continue;
        strcpy(index->arguments + index->bytes, args[i]);
        index->bytes += strlen(args[i]) + 1;
    }
    return index;
}

static int append(struct build *b, size_t id, uint64_t at, uint64_t key, struct cc_error *err)
{
    if (id > UINT32_MAX || at > UINT32_MAX)
        return cc_fail(err, "Result outside catalog address range");
    struct cc_search_index *index = b->index;
    if (index->count == b->capacity) {
        size_t n = b->capacity + b->capacity / 2 + 1024;
        bool plain = b->column == natural;
        size_t unit = plain ? sizeof(*index->rows) : sizeof(*b->items);
        if (n <= b->capacity || n > SIZE_MAX / unit)
            return cc_fail(err, "Too many results to order");
        void *larger = cc_scratch_grow(plain ? &index->storage : &b->items_store, n, unit);
        if (!larger)
            return cc_fail(
                err, "Cannot allocate result order. Check temporary space or narrow the query");
        if (plain)
            index->rows = larger;
        else
            b->items = larger;
        b->capacity = n;
    }
    struct result ref = {(uint32_t)id, (uint32_t)at};
    if (b->column == natural)
        index->rows[index->count++] = ref;
    else
        b->items[index->count++] = (struct item){ref, key};
    if (!(index->count & 65535) && cc_active_job && cc_active_job->progress)
        cc_progress("Collecting results    /    %zu matches", index->count);
    return 0;
}

static int store_name(struct build *b, const char *path, uint64_t *key, struct cc_error *err)
{
    size_t n = strlen(path) + 1;
    if (n > SIZE_MAX - b->used)
        return cc_fail(err, "Result names exceed addressable memory");
    if (b->used + n > b->allocated) {
        size_t next = b->allocated + b->allocated / 2 + 4096;
        if (next < b->used + n)
            next = b->used + n;
        char *data = cc_scratch_grow(&b->strings_store, next, 1);
        if (!data)
            return cc_fail(err,
                           "Cannot hold matching names. Check temporary space or narrow the query");
        b->strings = data;
        b->allocated = next;
    }
    *key = b->used;
    memcpy(b->strings + b->used, path, n);
    b->used += n;
    return 0;
}

static uint64_t time_key(int64_t t)
{
    return (uint64_t)t ^ (UINT64_C(1) << 63);
}

static uint64_t numeric(const struct build *b, size_t id, const struct cc_entry *e,
                        uint64_t occurrences, size_t disks, bool covered)
{
    switch (b->column) {
    case source:
        return b->ranks[id];
    case size:
        return e->key.size;
    case paths:
        return occurrences;
    case sources:
        return disks;
    case plan:
        return covered;
    case mtime:
        return time_key(e->mtime_ns);
    case status:
        return e->kind == CC_DIR       ? 5
               : e->kind == CC_LINK    ? 2
               : e->kind == CC_SPECIAL ? 1
               : !e->verified          ? 0
               : e->key.size           ? 4
                                       : 3;
    default:
        return 0;
    }
}

static int add_path(void *ctx, size_t id, const struct cc_entry *e, uint64_t occurrences,
                    size_t disks, bool covered, struct cc_error *err)
{
    struct build *b = ctx;
    uint64_t key = numeric(b, id, e, occurrences, disks, covered);
    if (b->column == name && store_name(b, e->path, &key, err))
        return -1;
    return append(b, id, e->row, key, err);
}

static int add_group(void *ctx, size_t id, const struct cc_group *g, uint64_t occurrences,
                     size_t disks, struct cc_error *err)
{
    struct build *b = ctx;
    if (b->column == natural)
        return append(b, id, g->index, 0, err);
    struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = g->key};
    bool covered = b->column == plan && cc_covered(b->p, &e, id);
    uint64_t key = b->column == name || b->column == mtime
                       ? g->key.size
                       : numeric(b, id, &e, occurrences, disks, covered);
    return append(b, id, g->index, key, err);
}

/* Resolve a digest group to the first original path in its source. */
static int representative(const struct cc_source *s, uint32_t at, struct cc_entry *e,
                          struct cc_error *err)
{
    struct cc_group g;
    uint64_t row;
    if (cc_group(s->catalog, at, &g, err) || cc_occurrence(s->catalog, &g, 0, &row, err) ||
        cc_row(s->catalog, row, e, err))
        return cc_fail(err, "Cannot resolve result in %s", s->uuid);
    if (!e->verified || cc_key_cmp(&g.key, &e->key)) {
        cc_entry_clear(e);
        return cc_fail(err, "Invalid original for digest group");
    }
    return 0;
}

static int metadata_key(struct build *b, struct item *item, const struct cc_entry *e,
                        struct cc_error *err)
{
    if (item->key != e->key.size)
        return cc_fail(err, "Inconsistent representative length");
    if (b->column == name) {
        b->names[b->named++] = (size_t)(item - b->items);
        return store_name(b, e->path, &item->key, err);
    }
    item->key = time_key(e->mtime_ns);
    return 0;
}

/* Group postings are strictly ascending by row. For dense results, scanning
 * forward references in row order finds each representative while decoding
 * each metadata frame once. Sparse subsets can use direct posting reads. */
static int group_keys(struct build *b, struct cc_error *err)
{
    size_t total = b->index->count;
    if (!total)
        return 0;
    struct cc_scratch table = {0};
    size_t *matches = calloc(b->p->count, sizeof(*matches));
    size_t **positions = calloc(b->p->count, sizeof(*positions));
    int rc = -1;
    if (!positions || !matches)
        goto oom;
    for (size_t i = 0; i < total; ++i)
        ++matches[b->items[i].ref.id];
    /* A single dense store keeps several small catalogs from accumulating
     * independent heap tables over the spill threshold. */
    size_t groups = 0;
    for (size_t id = 0; id < b->p->count; ++id) {
        const struct cc_info *info = b->p->sources[id].info;
        if (!matches[id] || matches[id] < info->rows / 64)
            continue;
        if (info->groups > SIZE_MAX - groups)
            goto oom;
        groups += info->groups;
    }
    if (groups) {
        size_t *next = cc_scratch_table(&table, groups, sizeof(*next));
        if (!next)
            goto oom;
        for (size_t id = 0; id < b->p->count; ++id) {
            const struct cc_info *info = b->p->sources[id].info;
            if (matches[id] && matches[id] >= info->rows / 64) {
                positions[id] = next;
                next += info->groups;
            }
        }
    }
    for (size_t i = 0; i < total; ++i) {
        if (cc_cancelled)
            goto stop;
        struct result r = b->items[i].ref;
        if (positions[r.id])
            positions[r.id][r.at] = i + 1;
        else {
            struct cc_entry e = {0};
            if (representative(b->p->sources + r.id, r.at, &e, err))
                goto done;
            int failed = metadata_key(b, b->items + i, &e, err);
            cc_entry_clear(&e);
            if (failed)
                goto done;
        }
    }
    for (size_t id = 0; id < b->p->count; ++id) {
        if (!positions[id])
            continue;
        const struct cc_source *s = b->p->sources + id;
        for (uint64_t row = 0; row < s->info->rows && matches[id]; ++row) {
            if (cc_cancelled)
                goto stop;
            if (!(row & 65535) && cc_active_job && cc_active_job->progress)
                cc_progress("Checking originals    /    %zu of %zu catalogs    /    %" PRIu64
                            " rows",
                            id + 1, b->p->count, row);
            struct cc_entry e = {0};
            if (cc_row_meta(s->catalog, row, &e, err))
                goto done;
            int failed = 0;
            if (e.verified && e.key.size) {
                uint32_t at;
                failed = cc_group_ref(s->catalog, row, &at, err);
                if (!failed && positions[id][at]) {
                    failed = metadata_key(b, b->items + positions[id][at] - 1, &e, err);
                    positions[id][at] = 0;
                    --matches[id];
                }
            }
            cc_entry_clear(&e);
            if (failed)
                goto done;
        }
        if (matches[id]) {
            cc_fail(err, "Missing original in %s", s->uuid);
            goto done;
        }
    }
    rc = 0;
    goto done;
stop:
    cancelled(err);
    goto done;
oom:
    cc_fail(err, "Cannot allocate original path lookup");
done:
    cc_scratch_clear(&table);
    free(positions);
    free(matches);
    return rc;
}

/* A directory's siblings are byte-ordered. A recursive walk across parent
 * ranges, aliases and catalog boundaries need not be. Check every adjacent
 * pair of full paths and merge only the runs that really are ordered.
 * Input numbers are natural ranks (digest order or search encounter order).
 * Reverse their tie-break before reversing the final output, so descending
 * also keeps equal names in their original order. */
static bool before(const struct build *b, size_t i, size_t j)
{
    int cmp = strcmp(b->strings + b->items[i].key, b->strings + b->items[j].key);
    return cmp ? cmp < 0 : b->reverse ? i > j : i < j;
}

static int sort_names(struct build *b, struct cc_error *err)
{
    size_t count = b->index->count;
    struct cc_scratch merge = {0}, ranges = {0};
    size_t *in = b->names, *work = NULL, *runs = NULL;
    size_t n = 0, cap = 0;
    int rc = -1;
    if (!b->search && b->named != count)
        return cc_fail(err, "Incomplete original name order");
    for (size_t i = 0; i < count; ++i) {
        if (!(i & 4095) && cc_cancelled)
            goto stop;
        if (b->search)
            in[i] = i;
        if (i && before(b, in[i - 1], in[i]))
            continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 128;
            size_t *larger = cc_scratch_grow(&ranges, cap, sizeof(*runs));
            if (!larger)
                goto oom;
            runs = larger;
        }
        runs[n++] = i;
    }
    if (n > 1 && !(work = cc_scratch_grow(&merge, count, sizeof(*work))))
        goto oom;
    size_t *out = work;
    while (n > 1) {
        if (count >= 65536 && cc_active_job && cc_active_job->progress)
            cc_progress("Ordering %zu names    /    merging %zu sorted ranges", count, n);
        for (size_t i = 0; i < n; i += 2) {
            size_t left = runs[i], mid = i + 1 < n ? runs[i + 1] : count;
            size_t right = mid, last = i + 2 < n ? runs[i + 2] : count;
            runs[i / 2] = left;
            for (size_t j = left; j < last; ++j) {
                if (!(j & 4095) && cc_cancelled)
                    goto stop;
                bool first = right == last || (left < mid && before(b, in[left], in[right]));
                out[j] = first ? in[left++] : in[right++];
            }
        }
        n = (n + 1) / 2;
        size_t *tmp = in;
        in = out;
        out = tmp;
    }
    cc_scratch_clear(&ranges);
    cc_scratch_clear(&b->strings_store);
    b->strings = NULL;
    b->index->rows = cc_scratch_grow(&b->index->storage, count, sizeof(*b->index->rows));
    if (!b->index->rows)
        goto oom;
    for (size_t i = 0; i < count; ++i) {
        if (!(i & 4095) && cc_cancelled)
            goto stop;
        b->index->rows[b->reverse ? count - 1 - i : i] = b->items[in[i]].ref;
    }
    rc = 0;
    goto done;
stop:
    cancelled(err);
    goto done;
oom:
    cc_fail(err, "Cannot allocate name order. Check temporary space or narrow the query");
done:
    cc_scratch_clear(&ranges);
    cc_scratch_clear(&merge);
    return rc;
}

static int sort_numbers(struct build *b, struct item *work, struct cc_error *err)
{
    size_t count = b->index->count;
    struct item *in = b->items, *out = work;
    uint64_t varying = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!(i & 4095) && cc_cancelled)
            return cancelled(err);
        if (b->reverse)
            in[i].key = ~in[i].key;
        varying |= in[i].key ^ in[0].key;
    }
    unsigned pass = 0, passes = 0;
    for (uint64_t bytes = varying; bytes; bytes >>= 8)
        passes += !!(bytes & 255);
    for (unsigned shift = 0; varying; varying >>= 8, shift += 8) {
        if (!(varying & 255))
            continue;
        if (count >= 65536 && cc_active_job && cc_active_job->progress)
            cc_progress("Ordering %zu results    /    pass %u of %u", count, ++pass, passes);
        size_t next[256] = {0};
        for (size_t i = 0; i < count; ++i) {
            if (!(i & 4095) && cc_cancelled)
                return cancelled(err);
            ++next[(in[i].key >> shift) & 255];
        }
        size_t pos = 0;
        for (size_t i = 0; i < 256; ++i) {
            size_t n = next[i];
            next[i] = pos;
            pos += n;
        }
        for (size_t i = 0; i < count; ++i) {
            if (!(i & 4095) && cc_cancelled)
                return cancelled(err);
            out[next[(in[i].key >> shift) & 255]++] = in[i];
        }
        struct item *tmp = in;
        in = out;
        out = tmp;
    }
    if (in != b->items)
        memcpy(b->items, in, count * sizeof(*in));
    return 0;
}

static int finish(struct build *b, struct cc_error *err)
{
    struct cc_search_index *index = b->index;
    if (!index->count)
        return 0;
    if (b->column == natural)
        return 0;
    if (b->column == name) {
        b->names = cc_scratch_grow(&b->names_store, index->count, sizeof(*b->names));
        if (!b->names)
            return cc_fail(err, "Cannot allocate name order");
    }
    if (!b->search && (b->column == name || b->column == mtime) && group_keys(b, err))
        return -1;
    if (cc_active_job && cc_active_job->progress)
        cc_progress("Sorting %zu results", index->count);
    if (b->column == name) {
        int rc = sort_names(b, err);
        cc_scratch_clear(&b->names_store);
        b->names = NULL;
        cc_scratch_clear(&b->items_store);
        b->items = NULL;
        return rc;
    }
    struct cc_scratch merge = {0};
    struct item *work = cc_scratch_grow(&merge, index->count, sizeof(*work));
    if (!work)
        return cc_fail(err,
                       "Cannot allocate sort workspace. Check temporary space or narrow the query");
    int rc = sort_numbers(b, work, err);
    cc_scratch_clear(&merge);
    if (rc)
        return -1;
    index->rows = cc_scratch_grow(&index->storage, index->count, sizeof(*index->rows));
    if (!index->rows)
        return cc_fail(err, "Cannot allocate sorted result");
    for (size_t i = 0; i < index->count; ++i) {
        if (!(i & 4095) && cc_cancelled)
            return cancelled(err);
        index->rows[i] = b->items[i].ref;
    }
    cc_scratch_clear(&b->items_store);
    b->items = NULL;
    return 0;
}

static int add_scope(struct build *b, const char *op, int n, char **args, struct cc_error *err)
{
    struct cc_project *p = b->p;
    if (!strcmp(op, "groups")) {
        b->borrowed_ids = true;
        b->ids = args + 6;
        b->n = n - 6;
        if (!b->n)
            return 0;
        if ((size_t)b->n > p->count)
            return cc_fail(err, "Invalid source scope");
        b->scope = calloc(b->n, sizeof(*b->scope));
        if (cc_active_job && cc_active_job->visible_sources) {
            b->slots = calloc(b->n, sizeof(*b->slots));
            if (!b->slots) {
                return cc_fail(err, "Cannot allocate the visible source list");
            }
        }
        if (!b->scope)
            return cc_fail(err, "Cannot allocate source scope");
        for (int i = 0; i < b->n; ++i) {
            int id = cc_source_id(p, b->ids[i]);
            if (id < 0 || !p->sources[id].catalog)
                return cc_fail(err, "Catalog missing from result scope");
            b->scope[i] = p->sources[id].catalog;
            if (b->slots) {
                b->slots[i] = (uint32_t)id;
            }
        }
    } else if (!strcmp(op, "pair") || !strcmp(op, "single")) {
        b->partial = p->missing;
        if (!strcmp(op, "single") && p->missing)
            return cc_fail(err, "Cannot establish full coverage until all catalogs are located");
        b->ids = calloc(p->count + 2, sizeof(*b->ids));
        if (!b->ids)
            return cc_fail(err, "Cannot allocate scope");
        for (int i = 0; i < n - 3; ++i) {
            int id = cc_source_id(p, args[i]);
            if (id < 0 || !p->sources[id].catalog || (i && !strcmp(args[0], args[i])))
                return cc_fail(err, "Choose distinct sources with available catalogs");
            b->ids[b->n++] = args[i];
        }
        for (size_t i = 0; i < p->count; ++i) {
            struct cc_source *s = p->sources + i;
            if (s->catalog && strcmp(s->uuid, args[0]) && (n == 4 || strcmp(s->uuid, args[1])))
                b->ids[b->n++] = s->uuid;
        }
    }
    return 0;
}

/* The same source order determines both the displayed representative and
 * the path selected by a whole-result action. No sort vector is necessary. */
int cc_match_groups(struct cc_project *p, int n, char **args, cc_group_fn visit, void *ctx,
                    struct cc_error *err)
{
    if (n >= 3 && !strcmp(args[0], "groups"))
        return cc_visit_groups(p, n - 3, args + 3, args[1], args[2], visit, ctx, err);
    if (n == 1 && !strcmp(args[0], "content"))
        return cc_visit_groups(p, 0, NULL, NULL, NULL, visit, ctx, err);
    if (!((n == 3 && !strcmp(args[0], "pair")) || (n == 2 && !strcmp(args[0], "single"))))
        return cc_fail(err, "Invalid selected result scope");
    struct build b = {.p = p};
    int rc = add_scope(&b, args[0], n + 2, args + 1, err);
    if (!rc)
        rc = cc_visit_groups(p, b.n, b.ids, args[0], NULL, visit, ctx, err);
    free(b.ids);
    return rc;
}

static int source_ranks(struct build *b, struct cc_error *err)
{
    if (b->column == source) {
        b->ranks = calloc(b->p->count + 1, sizeof(*b->ranks));
        if (!b->ranks)
            return cc_fail(err, "Cannot allocate source order");
        for (size_t i = 0; i < b->p->count; ++i) {
            const struct cc_info *info = b->p->sources[i].info;
            if (!info)
                continue;
            for (size_t j = 0; j < b->p->count; ++j) {
                const struct cc_info *other = b->p->sources[j].info;
                if (other && strcmp(info->label, other->label) > 0)
                    b->ranks[i]++;
            }
        }
    }
    return 0;
}

static int collect(struct build *b, const char *op, char **args, struct cc_error *err)
{
    if (source_ranks(b, err))
        return -1;
    if (b->search) {
        struct cc_search *q = cc_search_browse(b->p, args[0], true, err);
        if (!q)
            return -1;
        int rc = cc_search_collect(q, b->column == paths, b->column == sources, b->column == plan,
                                   add_path, b, err);
        cc_search_close(q);
        return rc;
    }
    bool groups = !strcmp(op, "groups");
    return cc_visit_groups(b->p, b->n, b->ids, groups ? args[0] : op, groups ? args[1] : NULL,
                           add_group, b, err);
}

/* The default order can seek directly in the posting lists. An explicit
 * sort compares all occurrences before selecting a page, including paths
 * on the same source. Only row references survive each catalog read. */
static int origins(struct build *b, const struct cc_entry *file, uint64_t offset, uint64_t limit,
                   cc_location_fn match, struct cc_error *err)
{
    struct cc_project *p = b->p;
    for (size_t i = 0; i < p->count && limit; ++i) {
        const struct cc_source *s = &p->sources[i];
        if (!s->catalog)
            continue;
        struct cc_group g;
        int rc = cc_find(s->catalog, &file->key, &g, err);
        if (rc < 0)
            return -1;
        if (rc)
            continue;
        if (offset >= g.count) {
            offset -= g.count;
            continue;
        }
        for (uint64_t nth = offset; nth < g.count && limit; ++nth, --limit) {
            struct cc_entry e = {0};
            uint64_t row;
            if (cc_cancelled)
                return cc_fail(err, "Origin lookup cancelled");
            if (cc_occurrence(s->catalog, &g, nth, &row, err) || cc_row(s->catalog, row, &e, err) ||
                !e.verified || cc_key_cmp(&file->key, &e.key)) {
                cc_entry_clear(&e);
                return cc_fail(err, "Inconsistent origin list");
            }
            int result = b->column == natural ? match(s->uuid, &e, err)
                                              : add_path(b, i, &e, 0, 0, false, err);
            if (result) {
                cc_entry_clear(&e);
                return -1;
            }
            cc_entry_clear(&e);
        }
        offset = 0;
    }
    return 0;
}

int cc_order_locations(struct cc_project *p, int id, const struct cc_entry *file, uint64_t offset,
                       uint64_t limit, const char *order,
                       cc_location_fn match, struct cc_error *err)
{
    struct build b = {.p = p, .search = true};
    if (read_order(&b, order, err))
        return -1;
    if (b.column != name && b.column != source && b.column != mtime &&
        (b.column != natural || b.reverse))
        return cc_fail(err, "Choose natural, name, source or mtime for locations");
    if (!file->verified || !file->key.size || !limit) {
        if (!offset && limit)
            return match(p->sources[id].uuid, file, err);
        return 0;
    }
    if (b.column == natural)
        return origins(&b, file, offset, limit, match, err);
    b.index = calloc(1, sizeof(*b.index));
    if (!b.index)
        return cc_fail(err, "Cannot allocate location index");
    int rc = -1;
    if (source_ranks(&b, err) || origins(&b, file, 0, UINT64_MAX, match, err) || finish(&b, err))
        goto done;
    for (uint64_t i = offset; i < b.index->count && i - offset < limit; ++i) {
        const struct result *ref = b.index->rows + i;
        struct cc_source *s = p->sources + ref->id;
        struct cc_entry e = {0};
        if (cc_cancelled) {
            cancelled(err);
            goto done;
        }
        if (cc_row(s->catalog, ref->at, &e, err) || !e.verified || cc_key_cmp(&file->key, &e.key)) {
            cc_entry_clear(&e);
            cc_fail(err, "Inconsistent origin list");
            goto done;
        }
        int result = match(s->uuid, &e, err);
        cc_entry_clear(&e);
        if (result)
            goto done;
    }
    rc = 0;
done:
    clear_build(&b);
    cc_search_index_clear(b.index);
    return rc;
}

static int emit(const struct build *b, const struct result *r, struct cc_error *err)
{
    static const char *const kinds[] = {"", "file", "dir", "link", "special"};
    struct cc_source *s = b->p->sources + r->id;
    struct cc_entry e = {0};
    int rc = b->search ? cc_row(s->catalog, r->at, &e, err) : representative(s, r->at, &e, err);
    if (rc)
        return rc < 0 ? rc : cc_fail(err, "Invalid cached result");
    uint64_t occurrences = e.verified, disks = e.verified;
    struct cc_row_sources row = {0};
    bool labels = cc_active_job && cc_active_job->visible_sources;
    if (e.verified && e.key.size) {
        occurrences = disks = 0;
        if (!b->scope) {
            if (cc_matching_sources(b->p, &e.key, &occurrences, &disks, labels ? &row : NULL,
                                    err)) {
                cc_entry_clear(&e);
                return -1;
            }
        } else {
            for (int i = 0; i < b->n; ++i) {
                struct cc_group g;
                int absent = cc_find(b->scope[i], &e.key, &g, err);
                if (absent < 0) {
                    cc_entry_clear(&e);
                    return -1;
                }
                if (!absent) {
                    if (b->slots && row.count < CC_ROW_SOURCES) {
                        row.index[row.count++] = b->slots[i];
                    }
                    occurrences += g.count;
                    ++disks;
                }
            }
        }
        if (!disks) {
            cc_entry_clear(&e);
            return cc_fail(err, "No matching catalog in result scope");
        }
    } else if (e.verified) {
        row.index[row.count++] = r->id;
    }
    if (labels) {
        cc_active_job->visible_sources(cc_active_job->context, &row);
    }
    if (cc_active_job && cc_active_job->listing) {
        rc =
            cc_listing_add(cc_active_job->listing, b->p, r->id, &e, occurrences, disks, false, err);
        cc_entry_clear(&e);
        return rc;
    }
    fprintf(cc_output(), "match\t%s\t", s->uuid);
    escaped(e.path);
    fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%d\t%d\t%s\t%" PRId64 "\n",
            e.key.size, occurrences, disks, cc_covered(b->p, &e, r->id), e.verified, kinds[e.kind],
            e.mtime_ns);
    cc_entry_clear(&e);
    return 0;
}

/* Only an explicit reorder asks for the selected row. Match its exact
 * source and path, never a basename or another alias of the same bytes.
 * Search the compact references without decoding unrelated rows. */
static int retain_result(const struct build *b, uint64_t limit, uint64_t *start,
                         struct cc_error *err)
{
    const struct cc_job *job = cc_active_job;
    if (!limit || !job || !job->focus_source || !job->focus || !cc_valid_path(job->focus))
        return 0;
    int id = cc_source_id(b->p, job->focus_source);
    if (id < 0 || !b->p->sources[id].catalog)
        return 0;
    struct cc_catalog *catalog = b->p->sources[id].catalog;
    struct cc_entry entry;
    int rc = cc_lookup(catalog, job->focus, &entry, err);
    if (rc)
        return rc < 0 ? rc : 0;
    uint64_t at = entry.row;
    if (!b->search) {
        struct cc_group group;
        rc = entry.verified && entry.key.size ? cc_find(catalog, &entry.key, &group, err) : 1;
        if (!rc) {
            uint64_t first;
            rc = cc_occurrence(catalog, &group, 0, &first, err);
            if (!rc && first != at)
                rc = 1;
            at = group.index;
        }
    }
    cc_entry_clear(&entry);
    if (rc)
        return rc < 0 ? rc : 0;
    uint64_t total = b->index->count;
    if (b->index->rows) {
        uint64_t i = 0;
        for (; i < total; ++i) {
            if (!(i % 4096) && cc_cancelled)
                return cancelled(err);
            const struct result *ref = b->index->rows + i;
            if (ref->id == (uint32_t)id && ref->at == at)
                break;
        }
        at = i;
    }
    if (at < total) {
        if (b->column == natural && b->reverse)
            at = total - 1 - at;
        *start = at - at % limit;
    }
    return 0;
}

int cc_ordered(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err)
{
    bool groups = !strcmp(op, "groups");
    int off = groups ? 2 : n - 2;
    const char *order = args[groups ? 5 : off - 1];
    uint64_t start, limit;
    if (cc_decimal(args[off], &start) || cc_decimal(args[off + 1], &limit))
        return cc_fail(err, "Specify a valid result offset and limit");
    if (cc_cancelled)
        return cancelled(err);
    struct build b = {.p = p, .search = !strcmp(op, "search")};
    b.partial = b.search && p->missing;
    if (read_order(&b, order, err))
        return -1;
    /* Constant keys keep the original order in either direction. */
    if ((b.column == plan && !p->n) || (b.column == status && !b.search) ||
        (b.column == source && p->count == 1) ||
        (b.column == sources && !b.search && p->count == 1)) {
        b.column = natural;
        b.reverse = false;
    }
    int rc = -1;
    struct cc_directory_cache *cache = cc_active_job ? cc_active_job->directory : NULL;
    struct cc_search_index *last = cache ? cache->results : NULL;
    if (add_scope(&b, op, n, args, err))
        goto done;
    b.index = identity(p, op, n, args, off, err);
    if (!b.index)
        goto done;
    if (last && *p->snapshot && !strcmp(p->snapshot, last->snapshot) &&
        b.index->bytes == last->bytes &&
        !memcmp(b.index->arguments, last->arguments, last->bytes)) {
        cc_search_index_clear(b.index);
        b.index = last;
        ++cache->hits;
    } else {
        if (cache)
            cc_directory_clear(cache);
        /* A lone catalog's digest index already is the complete natural
         * order. Even the last page needs no traversal or result vector. */
        if (!strcmp(op, "content") && p->count == 1 && p->sources[0].catalog &&
            b.column == natural) {
            b.index->count = p->sources[0].info->groups;
        } else if (collect(&b, op, args, err) || finish(&b, err))
            goto done;
        if (cc_cancelled) {
            cancelled(err);
            goto done;
        }
        if (cache) {
            cache->results = b.index;
            ++cache->builds;
        }
    }
    uint64_t total = b.index->count;
    if (retain_result(&b, limit, &start, err))
        goto done;
    if (limit && start >= total)
        start = total ? (total - 1) / limit * limit : 0;
    if (cc_active_job && cc_active_job->listing) {
        struct cc_listing *list = cc_active_job->listing;
        list->matches = list->total = total;
        list->offset = start;
        list->partial = b.partial;
        list->ready = true;
    } else {
        fprintf(cc_output(), "page\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "%s\n", total, total, start,
                b.partial ? "\tpartial-coverage" : "");
    }
    for (uint64_t i = start; i < total && i - start < limit; ++i) {
        if (cc_cancelled) {
            cancelled(err);
            goto done;
        }
        uint64_t at = b.column == natural && b.reverse ? total - 1 - i : i;
        struct result direct = {0, (uint32_t)at};
        if (emit(&b, b.index->rows ? b.index->rows + at : &direct, err))
            goto done;
    }
    rc = ferror(cc_output()) ? cc_fail(err, "Result output failed") : 0;
done:
    if (!cache || b.index != cache->results)
        cc_search_index_clear(b.index);
    clear_build(&b);
    return rc;
}
