#include "usage_groups.h"
#include "usage_index.h"
#include "../compare/members.h"
#include "directory.h"
#include "internal.h"
#include "search.h"
#include "selection.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum dimension {
    extension,
    modified,
    created,
    size_band,
    copies,
    status,
    format_hint,
    by_source,
    by_folder
};
struct usage_table {
    struct cc_usage_bucket *rows;
    uint32_t *head;
    size_t count, capacity;
};

static size_t hash_name(const char *s, size_t capacity)
{
    size_t h = 0;
    for (; *s; ++s)
        h = h * 131 + (unsigned char)*s;
    return h % capacity;
}

/* Index zero means absent, leaving 32 bits per local digest for the first
 * bucket. Keep the labels lossless even when two names hash to the same slot. */
static uint32_t intern(struct usage_table *t, const char *name)
{
    if (t->count == t->capacity) {
        size_t cap = t->capacity ? 2 * t->capacity : 64;
        if (cap > SIZE_MAX / sizeof(*t->rows) || t->count == UINT32_MAX)
            return 0;
        struct cc_usage_bucket *rows = realloc(t->rows, cap * sizeof(*rows));
        if (!rows)
            return 0;
        t->rows = rows;
        uint32_t *head = calloc(cap, sizeof(*head));
        if (!head)
            return 0;
        free(t->head);
        t->head = head;
        t->capacity = cap;
        for (size_t i = 0; i < t->count; ++i) {
            size_t h = hash_name(rows[i].name, cap);
            rows[i].next = head[h];
            head[h] = i + 1;
        }
    }
    size_t h = hash_name(name, t->capacity);
    for (uint32_t i = t->head[h]; i; i = t->rows[i - 1].next)
        if (!strcmp(t->rows[i - 1].name, name))
            return i;
    char *copy = strdup(name);
    if (!copy)
        return 0;
    t->rows[t->count++] = (struct cc_usage_bucket){.name = copy, .next = t->head[h]};
    return t->head[h] = t->count;
}

static const char *classify(enum dimension mode, const struct cc_entry *e, size_t sources,
                            bool covered, const char *uuid, char *buf, char **copy)
{
    if (mode == by_folder) {
        const char *end = strrchr(e->path, '/');
        size_t bytes = end ? (size_t)(end - e->path) : 0;
        size_t id = strlen(uuid);
        *copy = malloc(id + 2 + bytes);
        if (!*copy)
            return NULL;
        memcpy(*copy, uuid, id);
        (*copy)[id] = '/';
        memcpy(*copy + id + 1, e->path, bytes);
        (*copy)[id + 1 + bytes] = 0;
        return *copy;
    }
    if (mode == by_source)
        return uuid;
    if (mode == extension) {
        const char *name = strrchr(e->path, '/');
        name = name ? name + 1 : e->path;
        char *dot = strrchr(name, '.');
        if (!dot || dot == name || !dot[1])
            return "No extension";
        *copy = strdup(dot);
        if (!*copy)
            return NULL;
        for (char *q = *copy; *q; ++q)
            if (*q >= 'A' && *q <= 'Z')
                *q += 'a' - 'A';
        return *copy;
    }
    if (mode == modified || mode == created) {
        int64_t ns = mode == modified ? e->mtime_ns : e->btime_ns;
        time_t seconds = ns / 1000000000 - (ns % 1000000000 < 0);
        struct tm date;
        if ((mode == created && !ns) || !gmtime_r(&seconds, &date))
            return "Unknown date";
        snprintf(buf, 32, "%d", date.tm_year + 1900);
        return buf;
    }
    if (mode == size_band) {
        uint64_t n = e->key.size;
        return !n               ? "Empty"
               : n < 1024       ? "Below 1 KiB"
               : n < 1048576    ? "1 KiB to <1 MiB"
               : n < 1073741824 ? "1 MiB to <1 GiB"
                                : "1 GiB or more";
    }
    if (!e->verified)
        return "Unverified";
    if (mode == format_hint)
        return e->key.size ? cc_format_name(e->format_hint) : "Empty files";
    if (mode == copies) {
        if (!e->key.size)
            return "Empty files";
        snprintf(buf, 32, "%zu source%s", sources, sources == 1 ? "" : "s");
        return buf;
    }
    return covered ? "Verified and planned" : "Verified outside plan";
}

static int by_usage(const void *x, const void *y)
{
    const struct cc_usage_bucket *a = x, *b = y;
    return a->bytes == b->bytes ? strcmp(a->name, b->name) : a->bytes > b->bytes ? -1 : 1;
}

static int by_pair(const void *x, const void *y)
{
    uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y;
    return a < b ? -1 : a > b;
}

/* A catalog group can contribute to multiple labels. Retain one 32-bit
 * label per group in a participating catalog and only allocate additional
 * (group,label) pairs for aliases that cross a bucket boundary. */
struct projection {
    uint32_t *first;
    uint64_t *pairs;
    size_t used, capacity, at;
};

struct report {
    struct cc_project *p;
    const struct cc_usage_writer *writer;
    struct cc_usage_index *index;
    int id;
    const char *dir, *filter, *child;
    enum dimension mode;
    struct usage_table table;
    struct projection *labels;
    struct cc_group_map *frequency;
    size_t *ids;
    uint64_t probes;
    struct cc_usage_bucket total;
    uint64_t unknown, offset, limit, serial;
    bool extended, eligible, plan;
};

static int remember(struct projection *v, uint64_t groups, uint32_t group, uint32_t label,
                    struct cc_error *err)
{
    if (!v->first)
        v->first = calloc(groups, sizeof(*v->first));
    if (!v->first || group >= groups)
        return cc_fail(err, "Cannot index the usage group");
    if (!v->first[group])
        v->first[group] = label;
    else if (v->first[group] != label) {
        if (v->used == v->capacity) {
            if (v->capacity > SIZE_MAX / 2 / sizeof(*v->pairs))
                return cc_fail(err, "Too many usage aliases");
            size_t cap = v->capacity ? 2 * v->capacity : 64;
            uint64_t *pairs = realloc(v->pairs, cap * sizeof(*pairs));
            if (!pairs)
                return cc_fail(err, "Cannot allocate alias index");
            v->pairs = pairs;
            v->capacity = cap;
        }
        v->pairs[v->used++] = ((uint64_t)group << 32) | label;
    }
    return 0;
}

static void add_path(struct cc_usage_bucket *b, const struct cc_entry *row)
{
    b->files++;
    b->unknown += !row->verified;
    b->empty += row->verified && !row->key.size;
    b->bytes += row->key.size;
    if (!row->verified)
        b->pending += row->key.size;
}

static int measure(void *data, size_t source, const struct cc_entry *row, uint64_t paths,
                   size_t sources, bool covered, struct cc_error *err)
{
    (void)paths;
    struct report *r = data;
    if (row->kind != CC_FILE || (r->id >= 0 && (size_t)r->id != source) ||
        (r->filter && !r->limit) || (*r->dir && !cc_under(r->dir, row->path)) ||
        (r->eligible && (cc_masked(row->row) || cc_rejected(r->p, source, row->path))))
        return 0;
    if (r->child) {
        /* Files filters match the immediate child. Include that child's entire
         * subtree without testing the names of descendants independently. */
        const char *component = row->path + (*r->dir ? strlen(r->dir) + 1 : 0);
        const char *match = strstr(component, r->child);
        if (!match || (size_t)(match - component) + strlen(r->child) > strcspn(component, "/"))
            return 0;
    }
    const struct cc_source *s = r->p->sources + source;
    char buf[32], *copy = NULL;
    const char *name = classify(r->mode, row, sources, covered, s->uuid, buf, &copy);
    if (!name)
        return cc_fail(err, "Cannot copy usage label");
    if (r->writer) {
        if (r->filter && strcmp(r->filter, name)) {
            free(copy);
            return 0;
        }
        if (r->writer->member(r->writer->context, s, row, name, covered)) {
            free(copy);
            return -1;
        }
        if (!r->writer->summary) {
            free(copy);
            return 0;
        }
    } else if (r->filter) {
        if (!strcmp(r->filter, name)) {
            if (r->index) {
                free(copy);
                return cc_usage_index_match(r->index, s->uuid, row->path, row->key.size, err);
            }
            if (r->offset)
                --r->offset;
            else {
                --r->limit;
                fprintf(cc_output(), "match\t%s\t", s->uuid);
                escaped(row->path);
                fprintf(cc_output(), "\t%" PRIu64 "\n", row->key.size);
            }
        }
        free(copy);
        return 0;
    }
    uint32_t label = intern(&r->table, name);
    free(copy);
    if (!label)
        return cc_fail(err, "Cannot allocate usage bucket");
    if (UINT64_MAX - r->total.bytes < row->key.size)
        return cc_fail(err, "Usage exceeds 64-bit totals");
    add_path(&r->total, row);
    add_path(&r->table.rows[label - 1], row);
    r->unknown += !row->verified;
    if (!row->verified || !row->key.size)
        return 0;
    if (r->plan) {
        /* The validated output already contains each nonempty key once. */
        ++r->total.groups;
        ++r->table.rows[label - 1].groups;
        r->total.distinct += row->key.size;
        r->table.rows[label - 1].distinct += row->key.size;
        return 0;
    }
    uint32_t group;
    if (cc_group_ref(s->catalog, row->row, &group, err))
        return -1;
    return remember(r->labels + source, s->info->groups, group, label, err);
}

static void add_distinct(struct cc_usage_bucket *b, uint64_t serial, uint64_t bytes, bool outside)
{
    if (b->stamp != serial) {
        b->stamp = serial;
        b->groups++;
        b->outside += outside;
        b->distinct += bytes;
        if (outside)
            b->growth += bytes;
    }
}

/* A new serial represents one verified length and SHA-512. Identical bytes
 * may appear on several disks under the same extension or year. Each label
 * gets at most one contribution, regardless of the number of source paths. */
static int account(void *data, const struct cc_key *key, size_t source, uint64_t group, bool first,
                   size_t count, struct cc_error *err)
{
    (void)count;
    (void)err;
    struct report *r = data;
    if (r->ids)
        source = r->ids[source];
    struct projection *v = r->labels + source;
    if (first)
        ++r->serial;
    if (!v->first || !v->first[group])
        return 0;
    struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = *key};
    bool outside = r->extended && !cc_covered(r->p, &e, source);
    add_distinct(&r->total, r->serial, key->size, outside);
    add_distinct(&r->table.rows[v->first[group] - 1], r->serial, key->size, outside);
    while (v->at < v->used && (v->pairs[v->at] >> 32) == group) {
        uint32_t label = v->pairs[v->at++];
        add_distinct(&r->table.rows[label - 1], r->serial, key->size, outside);
    }
    return 0;
}

static int distinct(struct report *r, struct cc_error *err)
{
    bool any = false;
    for (size_t i = 0; i < r->p->count; ++i) {
        struct projection *v = r->labels + i;
        any |= v->first != NULL;
        if (v->used)
            qsort(v->pairs, v->used, sizeof(*v->pairs), by_pair);
    }
    if (!any)
        return 0;
    if (r->id < 0) {
        /* Only merge catalogs that actually contribute to the projection.
         * A missing reference outside a checked set must not block it. */
        char **ids = calloc(r->p->count + 1, sizeof(*ids));
        r->ids = calloc(r->p->count + 1, sizeof(*r->ids));
        if (!ids || !r->ids) {
            free(ids);
            return cc_fail(err, "Cannot allocate grouped usage scope");
        }
        int n = 0;
        for (size_t i = 0; i < r->p->count; ++i) {
            if (r->labels[i].first) {
                r->ids[n] = i;
                ids[n++] = r->p->sources[i].uuid;
            }
        }
        int rc = cc_visit_scope_members(r->p, n, ids, account, r, err);
        free(ids);
        return rc;
    }
    struct cc_source *s = r->p->sources + r->id;
    for (uint64_t i = 0; i < s->info->groups; ++i) {
        if (cc_cancelled)
            return cc_fail(err, "Cancelled");
        if (!r->labels[r->id].first[i])
            continue;
        struct cc_group g;
        if (cc_group(s->catalog, i, &g, err) || account(r, &g.key, r->id, i, true, 1, err))
            return -1;
    }
    return 0;
}

static int collect(struct report *r, const char *expression, struct cc_error *err)
{
    /* Literal local reports can work even while another catalog is missing.
     * Find predicates and source frequencies always retain project semantics. */
    if (r->id < 0 || (expression && *expression) || r->mode == copies) {
        char local[64];
        if (r->id >= 0 && (!expression || !*expression)) {
            snprintf(local, sizeof(local), "? source:%s", r->p->sources[r->id].uuid);
            expression = local;
        }
        struct cc_search *q = cc_search_open(r->p, expression ? expression : "", err);
        if (!q)
            return -1;
        int rc = cc_search_collect(q, false, r->mode == copies, r->mode == status || r->writer,
                                   measure, r, err);
        cc_search_close(q);
        return rc;
    }
    struct cc_source *s = r->p->sources + r->id;
    for (uint64_t i = 0; i < s->info->rows && (!r->filter || r->limit); ++i) {
        struct cc_entry e;
        if (cc_cancelled)
            return cc_fail(err, "Cancelled");
        if (!(i % 100000))
            cc_progress("Disk usage    %" PRIu64 " of %" PRIu64 "\n", i, s->info->rows);
        bool plan = r->mode == status || r->writer;
        if ((plan ? cc_row : cc_row_meta)(s->catalog, i, &e, err))
            return -1;
        int rc = measure(r, r->id, &e, 0, 0, plan && cc_covered(r->p, &e, r->id), err);
        cc_entry_clear(&e);
        if (rc)
            return rc;
    }
    return 0;
}

static int output(const struct report *r, struct cc_error *err)
{
    const struct usage_table *t = &r->table;
    if (t->count)
        qsort(t->rows, t->count, sizeof(*t->rows), by_usage);
    const struct cc_usage_bucket *all = &r->total;
    struct cc_usage_page *page = r->index && cc_active_job->native_usage
                                 ? cc_usage_begin(r->index, CC_USAGE_GROUPS) : NULL;
    if (page) {
        page->total = (struct cc_usage_entry){.bytes = all->bytes, .files = all->files,
            .distinct = all->distinct, .unverified = all->pending, .growth = all->growth};
        page->groups = t->count;
        page->pending = r->unknown;
    } else {
        fprintf(cc_output(), "totals\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%zu\t%" PRIu64, all->bytes,
                all->files, all->distinct, t->count, r->unknown);
        if (r->extended)
            fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64,
                    all->bytes - all->distinct - all->pending, all->growth, all->pending);
        fputc('\n', cc_output());
    }
    /* Keep chart work independent of list size. The tail sums individual
     * bucket weights, not the independently deduplicated scope totals. */
    enum { chart_labels = 60 };
    struct cc_usage_bucket tail = {0};
    for (uint64_t i = r->offset; i < t->count && i - r->offset < r->limit; ++i) {
        const struct cc_usage_bucket *b = t->rows + i;
        if (r->index) {
            if (cc_cancelled)
                return cc_fail(err, "Disk usage cancelled");
            if (cc_usage_index_bucket(r->index, b, r->extended, err))
                return -1;
            if (i >= chart_labels) {
                tail.bytes += b->bytes;
                tail.files += b->files;
                tail.distinct += b->distinct;
                tail.growth += b->growth;
                tail.pending += b->pending;
                continue;
            }
        }
        if (page)
            continue;
        fputs("bucket\t", cc_output());
        escaped(b->name);
        fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64, b->bytes, b->files,
                b->distinct);
        if (r->extended)
            fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64,
                    b->bytes - b->distinct - b->pending, b->growth, b->pending);
        fputc('\n', cc_output());
    }
    if (page && t->count > chart_labels) {
        page->tail = (struct cc_usage_entry){.bytes = tail.bytes, .files = tail.files,
            .distinct = tail.distinct, .unverified = tail.pending, .growth = tail.growth};
        page->remaining = t->count - chart_labels;
    } else if (r->index && t->count > chart_labels)
        fprintf(cc_output(), "remainder\t%zu\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
                t->count - chart_labels, tail.bytes, tail.files, tail.distinct,
                tail.bytes - tail.distinct - tail.pending, tail.growth, tail.pending);
    return 0;
}

static int scoped_member(void *ctx, size_t source, const struct cc_entry *row, struct cc_error *err)
{
    struct report *r = ctx;
    uint64_t paths = 0;
    uint64_t sources = 0;
    if (r->mode == copies && row->verified && row->key.size) {
        /* Small selections use direct probes. For large ones one project
         * merge avoids a lookup on every source for every matching path. */
        if (++r->probes == 4096) {
            r->frequency = calloc(r->p->count + 1, sizeof(*r->frequency));
            if (!r->frequency)
                return cc_fail(err, "Cannot allocate source count index");
            for (size_t i = 0; i < r->p->count; ++i) {
                if (r->id >= 0 && i != (size_t)r->id)
                    continue;
                uint64_t n = r->p->sources[i].info->groups;
                r->frequency[i].sources = calloc(n + 1, sizeof(*r->frequency[i].sources));
                if (!r->frequency[i].sources)
                    return cc_fail(err, "Cannot allocate source frequencies");
            }
            if (cc_group_maps(r->p, r->frequency, NULL, err))
                return -1;
        }
        if (r->frequency) {
            uint32_t ordinal;
            struct cc_source *s = r->p->sources + source;
            if (cc_group_ref(s->catalog, row->row, &ordinal, err) || ordinal >= s->info->groups)
                return cc_fail(err, "Invalid source count group");
            sources = r->frequency[source].sources[ordinal];
        } else if (cc_matches(r->p, &row->key, NULL, &paths, &sources, err))
            return -1;
    }
    return measure(r, source, row, paths, sources, r->plan || cc_covered(r->p, row, source), err);
}

static int run_usage(struct cc_project *p, int id, const char *dir, const char *mode_name,
                     uint64_t offset, uint64_t limit, const char *filter, const char *expression,
                     bool eligible, const char *child, const struct cc_usage_writer *writer, int n,
                     char **args, struct cc_error *err)
{
    const char *names[] = {"extension", "year",   "created", "size",   "copies",
                           "status",    "format", "source",  "folder", NULL};
    enum dimension mode = 0;
    while (names[mode] && strcmp(names[mode], mode_name))
        ++mode;
    if (!names[mode])
        return cc_fail(err, "Invalid disk usage grouping");
    if (eligible && cc_check_directory_mask(p, id, err))
        return -1;
    if (mode == copies && p->missing)
        return cc_fail(err, "Locate all catalogs before counting sources");
    struct report r = {.p = p,
                       .id = id,
                       .dir = dir,
                       .mode = mode,
                       .offset = offset,
                       .limit = limit,
                       .filter = filter,
                       .extended = expression != NULL || n,
                       .plan = n && !strcmp(args[0], "plan"),
                       .eligible = eligible,
                       .child = child,
                       .writer = writer};
    r.labels = calloc(p->count + 1, sizeof(*r.labels));
    if (!r.labels)
        return cc_fail(err, "Cannot allocate usage index");
    if (!writer && cc_active_job && (cc_active_job->index_usage || cc_active_job->native_usage)) {
        r.index = cc_usage_index_new(err);
        if (!r.index) {
            free(r.labels);
            return -1;
        }
        r.offset = 0;
        r.limit = UINT64_MAX;
    }
    int rc =
        n ? cc_usage_walk(p, id, dir, eligible, n, args, scoped_member, &r, cc_usage_matches, err)
          : collect(&r, expression, err);
    if (!rc && (writer ? writer->summary != NULL : !filter))
        rc = distinct(&r, err);
    if (!rc && writer && writer->summary) {
        if (r.table.count)
            qsort(r.table.rows, r.table.count, sizeof(*r.table.rows), by_usage);
        for (size_t i = 0; !rc && i < r.table.count; ++i)
            rc = writer->summary(writer->context, r.table.rows + i);
        if (!rc)
            rc = writer->summary(writer->context, &r.total);
    } else if (!rc && !writer && !filter)
        rc = output(&r, err);
    if (!rc && r.index && filter && cc_active_job->native_usage)
        cc_usage_begin(r.index, CC_USAGE_MEMBERS);
    if (!rc && r.index)
        cc_active_job->usage_index = r.index;
    else if (r.index)
        cc_usage_index_free(r.index);
    for (size_t i = 0; i < r.table.count; ++i)
        free((char *)r.table.rows[i].name);
    free(r.table.rows);
    free(r.table.head);
    for (size_t i = 0; i < p->count; ++i) {
        if (r.frequency)
            free(r.frequency[i].sources);
        free(r.labels[i].first);
        free(r.labels[i].pairs);
    }
    free(r.ids);
    free(r.frequency);
    free(r.labels);
    return rc;
}

int cc_usage_groups(struct cc_project *p, int id, const char *dir, const char *mode,
                    uint64_t offset, uint64_t limit, const char *filter, const char *expression,
                    bool eligible, const char *child, struct cc_error *err)
{
    return run_usage(p, id, dir, mode, offset, limit, filter, expression, eligible, child, NULL, 0,
                     NULL, err);
}

int cc_usage_export(struct cc_project *p, int id, const char *dir, const char *mode,
                    const char *filter, const char *expression, bool eligible, const char *child,
                    const struct cc_usage_writer *writer, struct cc_error *err)
{
    return run_usage(p, id, dir, mode, 0, UINT64_MAX, filter, expression, eligible, child, writer,
                     0, NULL, err);
}

int cc_usage_scoped(struct cc_project *p, int id, const char *dir, const char *mode,
                    uint64_t offset, uint64_t limit, const char *filter, bool eligible, int n,
                    char **args, const struct cc_usage_writer *writer, struct cc_error *err)
{
    if (!n)
        return cc_fail(err, "Specify a Disk Usage scope");
    return run_usage(p, id, dir, mode, offset, limit, filter, NULL, eligible, NULL, writer, n, args,
                     err);
}
