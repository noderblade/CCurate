#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum dimension { extension, modified, created, size_band, copies, status, format_hint };
struct bucket {
    const char *name;
    uint64_t bytes, files, distinct;
    uint32_t next;
};

struct usage_table {
    struct bucket *rows;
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
        struct bucket *rows = realloc(t->rows, cap * sizeof(*rows));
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
    t->rows[t->count++] = (struct bucket){.name = copy, .next = t->head[h]};
    return t->head[h] = t->count;
}

/* Traverse the sorted SHA-512 tables once, matching the complete keys.
 * The output array is indexed by the current catalog's group references. */
static int source_counts(struct cc_project *p, int id, uint32_t *counts, struct cc_error *err)
{
    struct cursor {
        uint64_t next;
        struct cc_group current;
        bool valid;
    } *r = calloc(p->count, sizeof(*r));
    if (!r)
        return cc_fail(err, "Cannot allocate usage cursors");
    int rc = 0;
    struct cc_source *s = p->sources + id;
    for (uint64_t i = 0; i < s->info->groups && !rc; ++i) {
        struct cc_group g;
        if (!(i % 100000))
            cc_progress("Counting known sources    %" PRIu64 " of %" PRIu64 "\n", i,
                        s->info->groups);
        if (cc_cancelled || cc_group(s->catalog, i, &g, err)) {
            rc = cc_cancelled ? cc_fail(err, "Cancelled") : -1;
            break;
        }
        counts[i] = 1;
        for (size_t j = 0; j < p->count; ++j) {
            if (j == (size_t)id)
                continue;
            struct cc_source *other = p->sources + j;
            struct cursor *c = r + j;
            while ((!c->valid || cc_key_cmp(&c->current.key, &g.key) < 0) &&
                   c->next < other->info->groups) {
                if (cc_cancelled || cc_group(other->catalog, c->next++, &c->current, err)) {
                    rc = cc_cancelled ? cc_fail(err, "Cancelled") : -1;
                    break;
                }
                c->valid = true;
            }
            if (rc)
                break;
            counts[i] += c->valid && !cc_key_cmp(&c->current.key, &g.key);
        }
    }
    free(r);
    return rc;
}

static const char *classify(struct cc_project *p, int id, enum dimension mode, struct cc_entry *e,
                            uint32_t sources, char *buf)
{
    if (mode == extension) {
        const char *name = strrchr(e->path, '/');
        name = name ? name + 1 : e->path;
        char *dot = strrchr(name, '.');
        if (!dot || dot == name || !dot[1])
            return "No extension";
        for (char *q = dot; *q; ++q)
            if (*q >= 'A' && *q <= 'Z')
                *q += 'a' - 'A';
        return dot;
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
        snprintf(buf, 32, "%u source%s", sources, sources == 1 ? "" : "s");
        return buf;
    }
    return cc_covered(p, e, id) ? "Verified and planned" : "Verified outside plan";
}

static int by_usage(const void *x, const void *y)
{
    const struct bucket *a = x, *b = y;
    return a->bytes == b->bytes ? strcmp(a->name, b->name) : a->bytes > b->bytes ? -1 : 1;
}

static int by_pair(const void *x, const void *y)
{
    uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y;
    return a < b ? -1 : a > b;
}

int cc_usage_groups(struct cc_project *p, int id, const char *dir, const char *mode_name,
                    uint64_t offset, uint64_t limit, const char *filter, struct cc_error *err)
{
    const char *names[] = {"extension", "year",   "created", "size",
                           "copies",    "status", "format",  NULL};
    enum dimension mode = 0;
    while (names[mode] && strcmp(names[mode], mode_name))
        ++mode;
    if (!names[mode])
        return cc_fail(err, "Invalid disk usage grouping");
    if (mode == copies && p->missing)
        return cc_fail(err, "Locate all catalogs before counting sources");
    struct cc_source *s = p->sources + id;
    struct usage_table table = {0};
    uint64_t groups = s->info->groups, *aliases = NULL;
    uint64_t files = 0, bytes = 0, distinct = 0, unknown = 0;
    size_t used = 0, cap = 0;
    uint32_t *first = !filter ? calloc(groups + 1, sizeof(*first)) : NULL;
    uint32_t *counts = mode == copies ? calloc(groups + 1, sizeof(*counts)) : NULL;
    int rc = 0;
    if ((!filter && !first) || (mode == copies && !counts))
        rc = cc_fail(err, "Cannot allocate usage index");
    if (!rc && counts)
        rc = source_counts(p, id, counts, err);
    for (uint64_t i = 0; !rc && i < s->info->rows && (!filter || limit); ++i) {
        struct cc_entry e;
        if (cc_cancelled || (mode == status ? cc_row : cc_row_meta)(s->catalog, i, &e, err)) {
            rc = cc_cancelled ? cc_fail(err, "Cancelled") : -1;
            break;
        }
        if (!(i % 100000))
            cc_progress("Disk usage    %" PRIu64 " of %" PRIu64 "\n", i, s->info->rows);
        if (e.kind == CC_FILE && (!*dir || cc_under(dir, e.path))) {
            uint32_t group = 0;
            bool keyed = e.verified && e.key.size;
            if (keyed && (!filter || counts) && cc_group_ref(s->catalog, i, &group, err)) {
                cc_entry_clear(&e);
                rc = -1;
                break;
            }
            char buf[32];
            char *path = filter && mode == extension ? strdup(e.path) : NULL;
            const char *name = classify(p, id, mode, &e, counts ? counts[group] : 0, buf);
            if (filter) {
                if (!path && mode == extension)
                    rc = cc_fail(err, "Cannot copy path");
                else if (!strcmp(filter, name)) {
                    if (offset)
                        --offset;
                    else {
                        --limit;
                        fprintf(cc_output(), "match\t%s\t", s->uuid);
                        escaped(path ? path : e.path);
                        fprintf(cc_output(), "\t%" PRIu64 "\n", e.key.size);
                    }
                }
                free(path);
            } else {
                uint32_t k = intern(&table, name);
                if (!k) {
                    cc_entry_clear(&e);
                    rc = cc_fail(err, "Cannot allocate usage bucket");
                    break;
                }
                struct bucket *b = table.rows + k - 1;
                b->files++;
                b->bytes += e.key.size;
                files++;
                bytes += e.key.size;
                unknown += !e.verified;
                if (keyed && !first[group]) {
                    first[group] = k;
                    b->distinct += e.key.size;
                    distinct += e.key.size;
                } else if (keyed && first[group] != k) {
                    if (used == cap) {
                        size_t next = cap ? cap * 2 : 64;
                        uint64_t *a = realloc(aliases, next * sizeof(*a));
                        if (!a) {
                            cc_entry_clear(&e);
                            rc = cc_fail(err, "Cannot allocate alias index");
                            break;
                        }
                        aliases = a;
                        cap = next;
                    }
                    aliases[used++] = ((uint64_t)group << 32) | k;
                }
            }
        }
        cc_entry_clear(&e);
    }
    /* Digest identity can span arbitrary labels. Account once per additional
     * label without inflating the distinct total for this folder. */
    if (!rc && used) {
        qsort(aliases, used, sizeof(*aliases), by_pair);
        for (size_t i = 0; i < used; ++i) {
            if (i && aliases[i] == aliases[i - 1])
                continue;
            struct cc_group g;
            if (cc_cancelled || cc_group(s->catalog, aliases[i] >> 32, &g, err)) {
                rc = cc_cancelled ? cc_fail(err, "Cancelled") : -1;
                break;
            }
            table.rows[(uint32_t)aliases[i] - 1].distinct += g.key.size;
        }
    }
    if (!rc && !filter) {
        if (table.count)
            qsort(table.rows, table.count, sizeof(*table.rows), by_usage);
        fprintf(cc_output(), "totals\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%zu\t%" PRIu64 "\n",
                bytes, files, distinct, table.count, unknown);
        for (uint64_t i = offset; i < table.count && i - offset < limit; ++i) {
            struct bucket *b = table.rows + i;
            fputs("bucket\t", cc_output());
            escaped(b->name);
            fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n", b->bytes, b->files,
                    b->distinct);
        }
    }
    for (size_t i = 0; i < table.count; ++i)
        free((char *)table.rows[i].name);
    free(table.rows);
    free(table.head);
    free(aliases);
    free(counts);
    free(first);
    return rc;
}
