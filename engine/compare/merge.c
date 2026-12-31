#include "ccurate/project.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

struct cursor {
    struct cc_source *s;
    struct cc_group current;
    uint64_t next, remaining, ordinal;
    bool valid;
};
struct total {
    uint64_t groups, bytes;
};

static int merge_next(struct cursor *c, struct cc_error *err)
{
    c->valid = c->next < c->s->info->groups;
    return c->valid ? cc_group(c->s->catalog, c->next++, &c->current, err) : 0;
}
static void add(struct total *sum, uint64_t size)
{
    sum->groups++;
    sum->bytes += size;
}
static void print_total(struct total t)
{
    fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\n", t.groups, t.bytes);
}

/* The histogram grows with the number of different multiplicities, even
 * when a single file has millions of occurrences. */
struct frequency {
    uint64_t value;
    struct total sum;
};
static int record(struct frequency **array, size_t *n, size_t *cap, uint64_t value, uint64_t size)
{
    size_t lo = 0, hi = *n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if ((*array)[mid].value < value)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == *n || (*array)[lo].value != value) {
        if (*n == *cap) {
            if (*cap > SIZE_MAX / 2 / sizeof(**array))
                return -1;
            size_t next = *cap ? *cap * 2 : 16;
            struct frequency *v = realloc(*array, next * sizeof(*v));
            if (!v)
                return -1;
            *array = v;
            *cap = next;
        }
        struct frequency *v = *array;
        memmove(v + lo + 1, v + lo, (*n - lo) * sizeof(*v));
        v[lo] = (struct frequency){.value = value};
        (*n)++;
    }
    add(&(*array)[lo].sum, size);
    return 0;
}

/* This optional, single-owner cache is for analysis only. It never contains
 * row numbers or source paths and cannot authorize a copy. Scope order and
 * the complete publication identity of every catalog must still match. */
struct identity {
    char uuid[37], token[37];
    uint64_t unresolved;
};
/* A dense membership histogram costs at most 1 MiB and makes pagination
 * independent of the number of files. Wider scopes retain normal comparisons. */
enum { set_bits = 16 };

struct cc_summary {
    struct total *pairs, *buckets, *sets, all, outside, only;
    struct frequency *paths;
    size_t length, count;
    uint64_t unresolved;
    char snapshot[65];
    struct identity sources[];
};

void cc_compare_clear(struct cc_compare_cache *cache)
{
    struct cc_summary *s = cache->last;
    if (!s)
        return;
    free(s->paths);
    free(s->pairs);
    free(s->buckets);
    free(s->sets);
    free(s);
    cache->last = NULL;
}

static bool same_scope(const struct cc_summary *s, struct cursor *c, size_t count)
{
    if (!s || s->count != count)
        return false;
    for (size_t i = 0; i < count; ++i)
        if (strcmp(s->sources[i].uuid, c[i].s->uuid) ||
            strcmp(s->sources[i].token, c[i].s->info->token))
            return false;
    return true;
}

/* A changed plan can reuse catalog totals. Resolve its distinct, nonempty
 * keys against the full selected catalogs, including keys originating on
 * a source outside the selection. Large edits use the ordinary merge. */
static int coverage(struct cc_project *p, struct cc_summary *s, struct cursor *c,
                    struct cc_error *err)
{
    if (*p->snapshot && !strcmp(p->snapshot, s->snapshot))
        return 0;
    if (p->n > 8192)
        return 1;
    struct total outside = s->all, only = s->count ? s->buckets[1] : (struct total){0};
    for (size_t i = 0; i < p->n; i++) {
        const struct cc_selection *item = p->items + i;
        if (cc_cancelled)
            return cc_fail(err, "Cancelled");
        if (item->kind != CC_FILE || !item->key.size)
            continue;
        size_t hits = 0;
        for (size_t j = 0; j < s->count && hits < 2; j++) {
            struct cc_group g;
            int found = cc_find(c[j].s->catalog, &item->key, &g, err);
            if (found < 0)
                return -1;
            if (!found)
                hits++;
        }
        if (!hits)
            continue;
        if (!outside.groups || outside.bytes < item->key.size ||
            (hits == 1 && (!only.groups || only.bytes < item->key.size)))
            return 1;
        outside.groups--;
        outside.bytes -= item->key.size;
        if (hits == 1) {
            only.groups--;
            only.bytes -= item->key.size;
        }
    }
    s->outside = outside;
    s->only = only;
    memcpy(s->snapshot, p->snapshot, sizeof(s->snapshot));
    return 0;
}

/* The caller fixes the ordered scope for the entire query. Match source
 * membership using only current, full-length keys from the merge. */
struct group_filter {
    cc_group_fn visit;
    bool pair, single, explorer;
    uint64_t value;
    bool paths, minimum, contains, extra, except, unplanned;
    size_t first;
    bool *required;
};

static bool included(const struct group_filter *filter, const size_t *members, size_t count,
                     uint64_t occurrences)
{
    if (!filter)
        return true;
    if (filter->pair)
        return count >= 2 && members[0] == 0 && members[1] == 1;
    if (filter->single)
        return count == 1 && members[0] == 0;
    if (filter->contains || filter->extra || filter->except) {
        size_t hits = 0;
        bool first = false;
        for (size_t i = 0; i < count; ++i) {
            hits += filter->required[members[i]];
            first |= members[i] == filter->first;
        }
        if (filter->except) {
            return first && hits == 1;
        }
        return hits == filter->value && (!filter->extra || count > hits);
    }
    uint64_t v = filter->paths ? occurrences : count;
    if (filter->minimum)
        return v >= filter->value;
    if (v != filter->value)
        return false;
    if (filter->required)
        for (size_t i = 0; i < count; ++i)
            if (!filter->required[members[i]])
                return false;
    return true;
}

struct annotation {
    struct cc_group_map *maps;
    bool marked_only;
};

/* Collect multiplicities or count a union of marked groups. The group
 * numbers only address their own catalogs after full-key comparison. */
static bool annotate(const struct annotation *a, const struct cursor *c, struct cc_project *p,
                     const struct cc_key *key, const size_t *members, size_t count, uint64_t paths)
{
    bool found = false;
    for (size_t j = 0; j < count; j++) {
        size_t id = members[j];
        uint64_t i = c[id].ordinal;
        const struct cc_group_map *m = a->maps + id;
        if (m->sources)
            m->sources[i] = count;
        if (m->paths)
            m->paths[i] = paths;
        if (m->covered) {
            struct cc_entry entry = {.kind = CC_FILE, .verified = true, .key = *key};
            if (cc_covered(p, &entry, id))
                m->covered[i / 8] |= 1u << (i % 8);
        }
        if (m->marked && (m->marked[i / 8] & (1u << (i % 8))))
            found = true;
    }
    return found && a->marked_only;
}

/* Exact merge over independent streams. A cursor only advances if it
 * contributed to this key. Unrelated local row positions never line up. */
static int merge(struct cc_project *p, int n, char **ids, uint64_t offset, uint64_t limit,
                 cc_match_fn visit, void *context, bool capacity, const struct group_filter *filter,
                 struct cc_totals *totals, struct cc_error *err)
{
    bool listing = visit || (filter && filter->visit);
    size_t count = n ? (size_t)n : p->count;
    if (count > p->count || count > 4096)
        return cc_fail(err, "Invalid comparison size");
    struct cursor *c = calloc(count + 1, sizeof(*c));
    struct cc_compare_cache *cache =
        cc_active_job && !listing && !totals ? cc_active_job->comparisons : NULL;
    struct cc_summary *prior = cache ? cache->last : NULL;
    bool reused = false;
    struct total *pairs = NULL, *buckets = NULL, *sets = NULL;
    struct total all = {0}, outside = {0}, only = {0};
    struct frequency *paths = NULL;
    size_t cap = 0;
    size_t length = 0, *members = calloc(count + 1, sizeof(*members));
    uint64_t pending = 0, unresolved = 0, examined = 0;
    int rc = -1;
    if (!c || !members)
        goto oom;
    for (size_t i = 0; i < count; i++) {
        int id = n ? cc_source_id(p, ids[i]) : (int)i;
        if (id < 0 || !p->sources[id].catalog) {
            cc_fail(err, "Comparison incomplete: locate missing catalog first");
            goto done;
        }
        c[i].s = p->sources + id;
        for (size_t j = 0; j < i; j++)
            if (c[i].s == c[j].s) {
                cc_fail(err, "Source selected twice");
                goto done;
            }
        pending += c[i].s->info->unverified;
        c[i].remaining = c[i].s->info->logical_bytes;
    }
    if (cc_cancelled) {
        cc_fail(err, "Cancelled");
        goto done;
    }
    if (same_scope(prior, c, count)) {
        int result = coverage(p, prior, c, err);
        if (result < 0)
            goto done;
        if (!result) {
            cache->hits++;
            reused = true;
            all = prior->all;
            unresolved = prior->unresolved;
            outside = prior->outside;
            only = prior->only;
            pairs = prior->pairs;
            buckets = prior->buckets;
            sets = prior->sets;
            paths = prior->paths;
            length = prior->length;
            for (size_t i = 0; i < count; ++i)
                c[i].remaining = prior->sources[i].unresolved;
            goto emit;
        }
    }
    if (!listing && !totals) {
        pairs = calloc(count * count + 1, sizeof(*pairs));
        buckets = calloc(count + 1, sizeof(*buckets));
        if (count <= set_bits && (cache || limit)) {
            sets = calloc(1u << count, sizeof(*sets));
            if (!sets) {
                goto oom;
            }
        }
        if (!pairs || !buckets)
            goto oom;
    }
    for (size_t i = 0; i < count; i++)
        if (merge_next(c + i, err))
            goto done;
    for (;;) {
        if (cc_cancelled) {
            cc_fail(err, "Cancelled");
            goto done;
        }
        struct cc_key *min = NULL;
        for (size_t i = 0; i < count; i++)
            if (c[i].valid && (!min || cc_key_cmp(&c[i].current.key, min) < 0))
                min = &c[i].current.key;
        if (!min || (listing && !limit))
            break;
        if (cc_active_job && cc_active_job->progress &&
            ((filter && filter->visit) || totals) && !(++examined & 65535))
            cc_progress("Comparing content    /    %" PRIu64 " distinct groups", examined);
        struct cc_group first = {0};
        struct cc_key key = *min;
        uint64_t occurrences = 0;
        size_t k = 0;
        for (size_t i = 0; i < count; i++) {
            if (!c[i].valid || memcmp(c[i].current.key.sha512, key.sha512, 64))
                continue;
            if (c[i].current.key.size != key.size) {
                cc_fail(err, "Length mismatch for the same SHA-512");
                goto done;
            }
            if (!k && listing)
                first = c[i].current;
            /* Unverified files have a length but no digest group. Subtract
             * every verified occurrence, including local repeats, before
             * computing the upper bound. Never count duplicates as unknown. */
            if (c[i].s->info->unverified) {
                if (key.size && c[i].current.count > c[i].remaining / key.size) {
                    cc_fail(err, "Verified occurrences exceed the source inventory");
                    goto done;
                }
                c[i].remaining -= c[i].current.count * key.size;
            }
            occurrences += c[i].current.count;
            if (!listing && !totals)
                for (size_t j = 0; j < k; j++)
                    add(pairs + members[j] * count + i, key.size);
            c[i].ordinal = c[i].current.index;
            members[k++] = i;
            if (merge_next(c + i, err))
                goto done;
        }
        if (listing) {
            if (!included(filter, members, k, occurrences))
                continue;
            struct cc_source *s = c[members[0]].s;
            if (filter && (filter->single || filter->unplanned)) {
                struct cc_entry candidate = {.kind = CC_FILE, .verified = true, .key = key};
                if (cc_covered(p, &candidate, s - p->sources)) {
                    continue;
                }
            }
            if (offset) {
                offset--;
                continue;
            }
            if (filter && filter->visit) {
                if (filter->visit(context, s - p->sources, &first, occurrences, k, err))
                    goto done;
                --limit;
                continue;
            }
            uint64_t row;
            struct cc_entry e = {0};
            if (cc_occurrence(s->catalog, &first, 0, &row, err) || cc_row(s->catalog, row, &e, err))
                goto done;
            int stop = visit(s->uuid, &e, occurrences, k, context);
            cc_entry_clear(&e);
            if (stop)
                goto done;
            --limit;
            continue;
        }
        if (totals && context && !annotate(context, c, p, &key, members, k, occurrences))
            continue;
        if (UINT64_MAX - all.bytes < key.size) {
            cc_fail(err, "Scope exceeds 64-bit totals");
            goto done;
        }
        add(&all, key.size);
        if (totals) {
            struct cc_entry item = {.key = key, .verified = true, .kind = CC_FILE};
            if (!cc_covered(p, &item, 0))
                add(&outside, key.size);
            continue;
        }
        if (sets) {
            unsigned mask = 0;
            for (size_t j = 0; j < k; ++j) {
                mask |= 1u << members[j];
            }
            add(sets + mask, key.size);
        }
        add(buckets + k, key.size);
        if (record(&paths, &length, &cap, occurrences, key.size))
            goto oom;
        struct cc_entry e = {.key = key, .verified = true, .kind = CC_FILE};
        if (!cc_covered(p, &e, 0)) {
            add(&outside, key.size);
            if (k == 1)
                add(&only, key.size);
        }
        if (k > 1)
            for (size_t j = 0; j < k; j++)
                add(&pairs[members[j] * (count + 1)], key.size);
    }
    if (totals) {
        *totals = (struct cc_totals){all.groups, all.bytes, all.groups - outside.groups,
                                     all.bytes - outside.bytes};
        rc = 0;
        goto done;
    }
    if (listing) {
        rc = 0;
        goto done;
    }
    for (size_t i = 0; i < count; i++) {
        if (!c[i].s->info->unverified)
            continue;
        if (UINT64_MAX - all.bytes - unresolved < c[i].remaining) {
            cc_fail(err, "Capacity range exceeds 64-bit totals");
            goto done;
        }
        unresolved += c[i].remaining;
    }
    if (cache) {
        cache->merges++;
        if (count <= 128 && length <= 65536) {
            struct cc_summary *next = calloc(1, sizeof(*next) + count * sizeof(*next->sources));
            if (next) {
                next->all = all;
                next->unresolved = unresolved;
                next->outside = outside;
                next->only = only;
                next->pairs = pairs;
                next->buckets = buckets;
                next->sets = sets;
                next->paths = paths;
                next->length = length;
                next->count = count;
                memcpy(next->snapshot, p->snapshot, sizeof(next->snapshot));
                for (size_t i = 0; i < count; i++) {
                    next->sources[i].unresolved = c[i].remaining;
                    snprintf(next->sources[i].uuid, 37, "%s", c[i].s->uuid);
                    memcpy(next->sources[i].token, c[i].s->info->token, 37);
                }
                cc_compare_clear(cache);
                cache->last = next;
                reused = true;
            }
        }
    }
emit:
    fprintf(cc_output(), "total");
    print_total(all);
    for (size_t i = 0; i < count; i++)
        for (size_t j = i + 1; j < count; j++) {
            fprintf(cc_output(), "pair\t%s\t%s", c[i].s->uuid, c[j].s->uuid);
            struct total pair = pairs[i * count + j];
            if (limit && sets) {
                fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64, pair.groups, pair.bytes);
                print_total(sets[(1u << i) | (1u << j)]);
            } else {
                print_total(pair);
            }
        }
    for (size_t i = 1; i <= count; i++) {
        fprintf(cc_output(), "bucket\t%zu", i);
        print_total(buckets[i]);
    }
    for (size_t i = 0; i < length; i++) {
        fprintf(cc_output(), "paths\t%" PRIu64, paths[i].value);
        print_total(paths[i].sum);
    }
    for (size_t i = 0; i < count; i++) {
        fprintf(cc_output(), "shared\t%s", c[i].s->uuid);
        if (filter && filter->explorer) {
            struct total shared = pairs[i * (count + 1)];
            fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n", shared.groups,
                    shared.bytes, c[i].s->info->unverified ? c[i].remaining : 0);
        } else {
            print_total(pairs[i * (count + 1)]);
        }
    }
    fprintf(cc_output(), "outside");
    print_total(outside);
    fprintf(cc_output(), "single-outside");
    print_total(only);
    fprintf(cc_output(), "unverified\t%" PRIu64 "\n", pending);
    if (limit && sets) {
        size_t seen = 0;
        for (unsigned mask = 1; mask < (1u << count); ++mask) {
            if (sets[mask].groups) {
                if (seen >= offset && seen - offset < limit) {
                    fprintf(cc_output(), "combination\t%u", mask);
                    print_total(sets[mask]);
                }
                ++seen;
            }
        }
        fprintf(cc_output(), "combinations\t%zu\n", seen);
    } else if (limit) {
        fprintf(cc_output(), "combination-limit\t%d\n", set_bits);
    }
    if (capacity)
        fprintf(cc_output(), "range\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n", all.bytes,
                unresolved, pending);
    rc = 0;
    goto done;
oom:
    cc_fail(err, "Out of memory");
done:
    free(c);
    if (!reused) {
        free(pairs);
        free(buckets);
        free(sets);
        free(paths);
    }
    free(members);
    return rc;
}

int cc_compare(struct cc_project *p, int n, char **ids, struct cc_error *err)
{
    if (n == 1 && !strcmp(ids[0], "--explorer")) {
        struct group_filter filter = {.explorer = true};
        return merge(p, 0, NULL, 0, 0, NULL, NULL, false, &filter, NULL, err);
    }
    return merge(p, n, ids, 0, 0, NULL, NULL, false, NULL, NULL, err);
}
int cc_combinations(struct cc_project *p, int n, char **ids, uint64_t offset, uint64_t limit,
                    struct cc_error *err)
{
    if (!limit || limit > 1000) {
        return cc_fail(err, "Choose between 1 and 1000 combinations per page");
    }
    return merge(p, n, ids, offset, limit, NULL, NULL, false, NULL, NULL, err);
}
int cc_scope_totals(struct cc_project *p, int n, char **ids, struct cc_totals *out,
                    struct cc_error *err)
{
    return merge(p, n, ids, 0, 0, NULL, NULL, false, NULL, out, err);
}
/* The map order follows ids. A catalog-local group never addresses another map. */
int cc_scope_maps(struct cc_project *p, int n, char **ids, struct cc_group_map *maps,
                  struct cc_totals *marked, struct cc_error *err)
{
    struct annotation a = {.maps = maps, .marked_only = true};
    return merge(p, n, ids, 0, 0, NULL, &a, false, NULL, marked, err);
}

int cc_group_maps(struct cc_project *p, struct cc_group_map *maps, struct cc_totals *marked,
                  struct cc_error *err)
{
    struct annotation a = {.maps = maps, .marked_only = marked != NULL};
    struct cc_totals unused;
    return merge(p, 0, NULL, 0, 0, NULL, &a, false, NULL, marked ? marked : &unused, err);
}
int cc_capacity(struct cc_project *p, int n, char **ids, struct cc_error *err)
{
    return merge(p, n, ids, 0, 0, NULL, NULL, true, NULL, NULL, err);
}
int cc_content(struct cc_project *p, uint64_t offset, uint64_t limit, cc_match_fn visit,
               void *context, struct cc_error *err)
{
    return merge(p, 0, NULL, offset, limit, visit, context, false, NULL, NULL, err);
}

static int filtered_content(struct cc_project *p, int n, char **ids, const char *dimension,
                            const char *value, uint64_t offset, uint64_t limit, cc_match_fn visit,
                            cc_group_fn groups, void *context, struct cc_error *err)
{
    struct group_filter filter = {.visit = groups};
    size_t count = n ? (size_t)n : p->count;
    if (!count || count > p->count || count > 4096 || !*value || (!visit && !groups))
        return cc_fail(err, "Choose an analysis scope and a filter");
    filter.contains = !strcmp(dimension, "contains");
    filter.extra = !strcmp(dimension, "extra");
    filter.except = !strcmp(dimension, "except");
    filter.unplanned = !strcmp(dimension, "unplanned");
    if (filter.unplanned) {
        if (strcmp(value, "1")) {
            return cc_fail(err, "Choose one source per unplanned group");
        }
        filter.value = 1;
    } else if (filter.contains || filter.extra || filter.except || !strcmp(dimension, "only")) {
        bool *required = calloc(count, sizeof(*required));
        if (!required)
            return cc_fail(err, "Cannot allocate exact source selection");
        filter.required = required;
        for (const char *id = value;; id += 37) {
            size_t i = 0;
            if (strcspn(id, ",") == 36)
                for (; i < count; i++) {
                    const char *uuid = n ? ids[i] : p->sources[i].uuid;
                    if (strlen(uuid) == 36 && !memcmp(id, uuid, 36))
                        break;
                }
            else
                i = count;
            if (i == count || required[i]) {
                free(required);
                return cc_fail(err, "Choose distinct sources inside the analysis scope");
            }
            if (!filter.value) {
                filter.first = i;
            }
            required[i] = true;
            filter.value++;
            if (!id[36])
                break;
        }
        if (filter.except && filter.value != 2) {
            free(required);
            return cc_fail(err, "Choose two sources for the difference");
        }
    } else {
        filter.minimum = !strncmp(dimension, "min-", 4);
        const char *field = dimension + (filter.minimum ? 4 : 0);
        filter.paths = !strcmp(field, "paths");
        if (!filter.paths && strcmp(field, "sources"))
            return cc_fail(err, "Unknown group dimension");
        for (const char *digit = value; *digit; digit++) {
            if (*digit < '0' || *digit > '9' ||
                filter.value > (UINT64_MAX - (unsigned)(*digit - '0')) / 10)
                return cc_fail(err, "Invalid multiplicity");
            filter.value = filter.value * 10 + (unsigned)(*digit - '0');
        }
        if (!filter.value)
            return cc_fail(err, "Multiplicity must be positive");
    }
    int rc = merge(p, n, ids, offset, limit, visit, context, false, &filter, NULL, err);
    free(filter.required);
    return rc;
}

int cc_filtered_content(struct cc_project *p, int n, char **ids, const char *dimension,
                        const char *value, uint64_t offset, uint64_t limit, cc_match_fn visit,
                        void *context, struct cc_error *err)
{
    return filtered_content(p, n, ids, dimension, value, offset, limit, visit, NULL, context, err);
}

int cc_visit_groups(struct cc_project *p, int n, char **ids, const char *dimension,
                    const char *value, cc_group_fn visit, void *ctx, struct cc_error *err)
{
    if (!visit)
        return cc_fail(err, "Missing content visitor");
    if (value)
        return filtered_content(p, n, ids, dimension, value, 0, UINT64_MAX, NULL, visit, ctx, err);
    /* Pair and single place their requested sources first, then include all
     * other available catalogs for accurate multiplicity. */
    struct group_filter filter = {.visit = visit,
                                  .minimum = true,
                                  .pair = dimension && !strcmp(dimension, "pair"),
                                  .single = dimension && !strcmp(dimension, "single")};
    return merge(p, n, ids, 0, UINT64_MAX, NULL, ctx, false, &filter, NULL, err);
}
