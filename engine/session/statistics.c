/* Scope statistics. Count requested paths independently of content. Only a
 * successful full-key join can make a group shared or covered by the plan. */
#include "ccurate/statistics_page.h"
#include "ccurate/statistics.h"
#include "../compare/members.h"
#include "directory.h"
#include "internal.h"
#include "search.h"
#include "selection.h"
#include "usage_groups.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum bucket {
    SUMMARY,
    LOGICAL,
    DISTINCT,
    REPEATS,
    SHARED,
    EXCLUSIVE,
    ELSEWHERE,
    PLANNED,
    OUTSIDE,
    PENDING,
    EMPTY,
    FOLDERS,
    ATTRIBUTES,
    ELIGIBLE,
    PLACED,
    SECOND,
    NEW_PATHS,
    NEW_NAMES,
    N_BUCKETS
};

_Static_assert((int)N_BUCKETS <= CC_STATS_METRICS, "Insufficient statistics page capacity");

void cc_statistics_clear(struct cc_statistics_page *page)
{
    if (!page)
        return;
    cc_inspection_clear(&page->inspection);
    for (size_t i = 0; i < page->length; ++i) {
        free(page->items[i].path);
        free(page->copies[i].path);
        free(page->copies[i].supplier_label);
        free(page->copies[i].supplier_path);
    }
    free(page->observed);
    *page = (struct cc_statistics_page){0};
}

static const char *const buckets[N_BUCKETS] = {
    "summary",    "logical",  "distinct", "repeats", "shared",    "exclusive",
    "elsewhere",  "planned",  "outside",  "pending", "empty",     "folders",
    "attributes", "eligible", "placed",   "second",  "new-paths", "new-names"};

struct amount {
    uint64_t count, bytes;
};

struct coverage {
    struct cc_project *p;
    struct cc_error *err;
    struct cc_statistics_page *page;
    struct amount totals[N_BUCKETS];
    cc_match_fn visit;
    void *context;
    struct cc_group_map *maps;
    bool *scope;
    enum bucket list;
    uint64_t offset, returned, inspected, probes;
    bool compact, eligible, indexed, stale, virtual_chart;
    size_t mapped;
};

static int add(struct coverage *c, enum bucket key, uint64_t count, uint64_t size)
{
    struct amount *v = c->totals + key;
    if (count > UINT64_MAX - v->count || (count && size > (UINT64_MAX - v->bytes) / count)) {
        return cc_fail(c->err, "Statistics exceed 64-bit totals");
    }
    v->bytes += size * count;
    v->count += count;
    return 0;
}

/* A chart consumes every matching catalog row, including those outside the
 * visible Statistics page. It will read full metadata in catalog order. */
static int item(struct coverage *c, size_t id, const char *path, uint64_t size, uint64_t row)
{
    const char *uuid = id == SIZE_MAX ? "" : c->p->sources[id].uuid;
    if (c->visit) {
        struct cc_entry e = {.kind = CC_FILE, .row = row};
        return c->visit(uuid, &e, 0, 0, c->context);
    }
    if (c->page) {
        if (c->page->length >= CC_STATS_ROWS)
            return cc_fail(c->err, "Too many contributing paths for this result");
        struct cc_stat_item *item = &c->page->items[c->page->length++];
        if (*uuid)
            memcpy(item->uuid, uuid, sizeof(item->uuid));
        item->path = strdup(path);
        if (!item->path)
            return cc_fail(c->err, "Cannot retain statistics path");
        item->bytes = size;
    } else {
        fprintf(cc_output(), "item\t%s\t", uuid);
        escaped(path);
        fprintf(cc_output(), "\t%" PRIu64 "\n", size);
    }
    ++c->returned;
    return 0;
}

static int account(struct coverage *c, enum bucket key, size_t id, const char *path, uint64_t size,
                   uint64_t row)
{
    if (c->list == key && c->totals[key].count >= c->offset && c->returned < CC_STATS_ROWS &&
        item(c, id, path, size, row))
        return -1;
    return add(c, key, 1, size);
}

static int source_id(struct coverage *c, const char *uuid)
{
    int id = cc_source_id(c->p, uuid);
    if (id < 0 || !c->p->sources[id].catalog) {
        return cc_fail(c->err, "Locate the selected source catalog before measuring it");
    }
    return id;
}

static int content(struct coverage *c, size_t id, const struct cc_entry *row, bool covered,
                   bool shared, bool first)
{
    uint64_t size = row->key.size;
    const char *path = row->path;
    if ((first && account(c, shared ? SHARED : EXCLUSIVE, id, path, size, row->row)) ||
        (first && account(c, covered ? PLANNED : OUTSIDE, id, path, size, row->row)) ||
        (shared && account(c, ELSEWHERE, id, path, size, row->row)) ||
        (covered && account(c, PLACED, id, path, size, row->row))) {
        return -1;
    }
    return account(c, first ? DISTINCT : REPEATS, id, path, size, row->row);
}

/* For a small set use direct probes. A large folder instead allocates one
 * project source count and one coverage bit per group on that source. */
static int index_scope(struct coverage *c)
{
    for (size_t i = 0; i < c->p->count; ++i) {
        if (!c->scope[i]) {
            continue;
        }
        uint64_t count = c->p->sources[i].info->groups;
        struct cc_group_map *m = c->maps + i;
        m->sources = calloc(count + 1, sizeof(*m->sources));
        m->covered = calloc(count / 8 + 1, 1);
        if (!m->sources || !m->covered) {
            return cc_fail(c->err, "Cannot allocate statistics coverage index");
        }
    }
    c->indexed = true;
    return cc_group_maps(c->p, c->maps, NULL, c->err);
}

static bool marked(const uint8_t *map, uint64_t k)
{
    return map && (map[k / 8] & (1u << (k % 8)));
}

/* The scopes visit each catalog once in project order. Until the input
 * becomes dense, checking the already-visited sources avoids a full merge. */
static int seen_before(struct coverage *c, size_t id, uint32_t ordinal)
{
    struct cc_group g;
    bool loaded = false;
    for (size_t i = 0; i < id; ++i) {
        if (!c->maps[i].marked) {
            continue;
        }
        if (!loaded && cc_group(c->p->sources[id].catalog, ordinal, &g, c->err)) {
            return -1;
        }
        loaded = true;
        struct cc_group match;
        int rc = cc_find(c->p->sources[i].catalog, &g.key, &match, c->err);
        if (rc < 0) {
            return -1;
        }
        if (!rc && marked(c->maps[i].marked, match.index)) {
            return 1;
        }
    }
    return 0;
}

static int path_row(struct coverage *c, size_t id, const struct cc_entry *e, bool searched,
                    uint64_t sources, bool covered)
{
    if (cc_cancelled) {
        return cc_fail(c->err, "Statistics cancelled");
    }
    if (!searched && !(c->inspected++ & 65535)) {
        cc_progress("Counting paths    /    %" PRIu64 " entries read", c->inspected);
    }
    bool eligible = !cc_rejected(c->p, id, e->path);
    if (!eligible && c->eligible) {
        return 0;
    }
    if (e->kind == CC_DIR) {
        return account(c, FOLDERS, id, e->path, 0, e->row);
    }
    if (e->kind != CC_FILE) {
        return 0;
    }
    if (account(c, LOGICAL, id, e->path, e->key.size, e->row) ||
        (eligible && account(c, ELIGIBLE, id, e->path, e->key.size, e->row)) ||
        ((e->meta_flags & CC_META_PARTIAL) &&
         account(c, ATTRIBUTES, id, e->path, e->key.size, e->row))) {
        return -1;
    }
    if (!e->verified) {
        return account(c, PENDING, id, e->path, e->key.size, e->row);
    }
    if (!e->key.size) {
        return account(c, EMPTY, id, e->path, 0, e->row);
    }
    struct cc_source *s = c->p->sources + id;
    struct cc_group_map *map = c->maps + id;
    if (!map->marked) {
        map->marked = calloc(s->info->groups / 8 + 1, 1);
        if (!map->marked) {
            return cc_fail(c->err, "Cannot retain statistics group membership");
        }
        ++c->mapped;
    }
    uint32_t ordinal;
    if (cc_group_ref(s->catalog, e->row, &ordinal, c->err) || ordinal >= s->info->groups) {
        return cc_fail(c->err, "Invalid statistics group");
    }
    bool first = !marked(map->marked, ordinal);
    if (!searched) {
        if (!c->p->missing && !c->indexed && ++c->probes == 4096 && index_scope(c)) {
            return -1;
        }
        /* A streamed whole selection can encounter a source after the
         * index threshold. Fall back to exact lookups for unmapped rows. */
        if (c->indexed && map->sources) {
            sources = map->sources[ordinal];
            covered = marked(map->covered, ordinal);
        } else {
            struct cc_group group;
            uint64_t paths;
            if (cc_group(s->catalog, ordinal, &group, c->err) ||
                cc_matches(c->p, &group.key, NULL, &paths, &sources, c->err)) {
                return -1;
            }
            struct cc_entry candidate = {.kind = CC_FILE, .verified = true, .key = group.key};
            covered = cc_covered(c->p, &candidate, id);
        }
    }
    if (first) {
        map->marked[ordinal / 8] |= 1u << (ordinal % 8);
        if (sources > 1 && c->mapped > 1 &&
            (c->list != SUMMARY || c->p->missing || c->totals[DISTINCT].count < 512)) {
            int rc = seen_before(c, id, ordinal);
            if (rc < 0) {
                return -1;
            }
            first = !rc;
        } else if (sources > 1 && c->mapped > 1) {
            c->compact = true;
        }
    }
    return content(c, id, e, covered, sources > 1, first);
}

/* After a broad query only the local distinct totals may include another
 * source's first matching alias. Reconcile them in one exact ordered merge.
 * A group seen on only one project source cannot need reconciliation. */
static int combine(struct coverage *c)
{
    struct cc_totals t;
    if (cc_group_maps(c->p, c->maps, &t, c->err)) {
        return -1;
    }
    struct amount *v = c->totals;
    if (t.groups > v[DISTINCT].count || t.bytes > v[DISTINCT].bytes ||
        t.groups < v[EXCLUSIVE].count || t.bytes < v[EXCLUSIVE].bytes) {
        return cc_fail(c->err, "Inconsistent statistics across the selected sources");
    }
    v[REPEATS].count += v[DISTINCT].count - t.groups;
    v[REPEATS].bytes += v[DISTINCT].bytes - t.bytes;
    v[DISTINCT] = (struct amount){t.groups, t.bytes};
    v[SHARED] = (struct amount){t.groups - v[EXCLUSIVE].count, t.bytes - v[EXCLUSIVE].bytes};
    v[PLANNED] = (struct amount){t.covered_groups, t.covered_bytes};
    v[OUTSIDE] = (struct amount){t.groups - t.covered_groups, t.bytes - t.covered_bytes};
    return 0;
}

static int search_row(void *ctx, size_t id, const struct cc_entry *e, uint64_t paths,
                      size_t sources, bool covered, struct cc_error *err)
{
    (void)paths;
    (void)err;
    return path_row(ctx, id, e, true, sources, covered);
}

/* A folder name filter applies to its immediate children. A matching child
 * directory contributes its entire subtree, just as in Disk Usage. */
struct frame {
    uint64_t next, left;
};

static int directory(struct coverage *c, size_t id, const char *dir, const char *filter)
{
    struct cc_catalog *catalog = c->p->sources[id].catalog;
    size_t depth = 1, cap = 32;
    struct frame *stack = calloc(cap, sizeof(*stack));
    if (!stack) {
        return cc_fail(c->err, "Cannot allocate folder cursors");
    }
    int rc = cc_children(catalog, dir, &stack->next, &stack->left, c->err);
    if (rc) {
        rc = cc_fail(c->err, "Cannot resolve the selected folder");
    }
    while (!rc && depth) {
        struct frame *top = stack + depth - 1;
        if (!top->left) {
            --depth;
            continue;
        }
        if (cc_cancelled) {
            rc = cc_fail(c->err, "Statistics cancelled");
            break;
        }
        --top->left;
        struct cc_entry e = {0};
        rc = cc_row_meta(catalog, top->next++, &e, c->err);
        if (rc) {
            break;
        }
        const char *base = strrchr(e.path, '/');
        if ((c->eligible && cc_masked(e.row)) ||
            (depth == 1 && *filter && !strstr(base ? base + 1 : e.path, filter))) {
            cc_entry_clear(&e);
            continue;
        }
        rc = path_row(c, id, &e, false, 0, false);
        if (!rc && e.kind == CC_DIR && (!c->eligible || !cc_rejected(c->p, id, e.path))) {
            if (depth == cap) {
                struct frame *next = cap < SIZE_MAX / 2 / sizeof(*next)
                                         ? realloc(stack, 2 * cap * sizeof(*next))
                                         : NULL;
                if (!next) {
                    cc_entry_clear(&e);
                    rc = cc_fail(c->err, "Cannot extend folder cursors");
                    break;
                }
                stack = next;
                cap *= 2;
            }
            struct frame *next = stack + depth++;
            rc = cc_children(catalog, e.path, &next->next, &next->left, c->err);
            if (rc) {
                rc = cc_fail(c->err, "Cannot inspect a selected subfolder");
            }
        }
        cc_entry_clear(&e);
    }
    free(stack);
    return rc;
}

struct target {
    int id;
    const char *path;
};

static int target_order(const void *x, const void *y)
{
    const struct target *a = x, *b = y;
    return a->id == b->id ? cc_path_order(a->path, b->path) : a->id < b->id ? -1 : 1;
}

static int selected(struct coverage *c, int n, char **args, bool file)
{
    struct target *targets = calloc(n / 2, sizeof(*targets));
    if (!targets) {
        return cc_fail(c->err, "Cannot allocate statistics selection");
    }
    int rc = 0;
    for (int i = 0; i < n / 2; ++i) {
        int id = source_id(c, args[2 * i]);
        if (id < 0 || !cc_valid_path(args[2 * i + 1])) {
            rc = cc_fail(c->err, "Unavailable source or invalid marked path");
            break;
        }
        c->scope[id] = true;
        targets[i] = (struct target){id, args[2 * i + 1]};
    }
    if (!rc) {
        qsort(targets, n / 2, sizeof(*targets), target_order);
    }
    const struct target *last = NULL;
    for (int i = 0; !rc && i < n / 2; ++i) {
        struct target *t = targets + i;
        if (last && last->id == t->id && cc_under(last->path, t->path)) {
            continue;
        }
        last = t;
        struct cc_entry e = {0};
        if (cc_lookup(c->p->sources[t->id].catalog, t->path, &e, c->err)) {
            rc = cc_fail(c->err, "Selected path no longer in this catalog");
            break;
        }
        if (file && !c->visit) {
            if (e.kind == CC_FILE && c->list == SUMMARY) {
                if (c->page) {
                    c->page->inspection.items = c->page->locations;
                    c->page->inspection.capacity = CC_STATS_ROWS;
                }
                rc = cc_locations(c->p, t->id, &e, c->offset, CC_STATS_ROWS, true, "natural",
                                  c->err);
                if (!rc)
                    cc_statistics_availability(c->p->sources + t->id, &e);
            } else if (!c->page) {
                rc = print_row(c->p, t->id, &e, c->err);
            }
        }
        if (!rc) {
            rc = path_row(c, t->id, &e, false, 0, false);
        }
        if (!rc && e.kind == CC_DIR) {
            rc = directory(c, t->id, e.path, "");
        }
        if (!rc && file && c->page && e.kind == CC_FILE && c->list == SUMMARY) {
            c->page->inspection.file = e;
            e = (struct cc_entry){0};
        }
        cc_entry_clear(&e);
    }
    free(targets);
    return rc;
}

/* Whole projects and exact source subsets do not need a path traversal.
 * Resolve only the page actually requested by the person inspecting a count. */
static int group_page(struct coverage *c, const struct cc_key *key, uint64_t start, uint64_t end)
{
    if (!end || start >= end || c->returned >= CC_STATS_ROWS) {
        return 0;
    }
    for (size_t id = 0; id < c->p->count && end && c->returned < CC_STATS_ROWS; ++id) {
        if (!c->scope[id] || !c->p->sources[id].catalog) {
            continue;
        }
        struct cc_source *s = c->p->sources + id;
        struct cc_group g;
        int rc = cc_find(s->catalog, key, &g, c->err);
        if (rc < 0) {
            return -1;
        }
        if (rc) {
            continue;
        }
        if (start >= g.count) {
            start -= g.count;
            end -= g.count;
            continue;
        }
        for (uint64_t nth = start; nth < g.count && nth < end && c->returned < CC_STATS_ROWS;
             ++nth) {
            uint64_t index;
            struct cc_entry e = {0};
            if (cc_occurrence(s->catalog, &g, nth, &index, c->err) ||
                cc_row(s->catalog, index, &e, c->err) || !e.verified || cc_key_cmp(key, &e.key)) {
                cc_entry_clear(&e);
                return cc_fail(c->err, "Inconsistent statistics occurrence");
            }
            rc = item(c, id, e.path, key->size, index);
            cc_entry_clear(&e);
            if (rc)
                return -1;
        }
        end = end > g.count ? end - g.count : 0;
        start = 0;
    }
    return 0;
}

static int joined(void *ctx, size_t id, const struct cc_group *g, uint64_t paths, size_t sources,
                  struct cc_error *err)
{
    struct coverage *c = ctx;
    (void)err;
    uint64_t start = c->totals[c->list].count;
    struct cc_entry e = {.kind = CC_FILE, .key = g->key, .verified = true};
    bool planned = cc_covered(c->p, &e, id);
    if (!paths || add(c, DISTINCT, 1, e.key.size) || add(c, REPEATS, paths - 1, e.key.size) ||
        add(c, sources > 1 ? SHARED : EXCLUSIVE, 1, e.key.size) ||
        add(c, planned ? PLANNED : OUTSIDE, 1, e.key.size) ||
        (sources > 1 && add(c, ELSEWHERE, paths, e.key.size)) ||
        (planned && add(c, PLACED, paths, e.key.size))) {
        return -1;
    }
    uint64_t count = c->totals[c->list].count - start;
    if (count && start + count > c->offset && c->returned < CC_STATS_ROWS) {
        uint64_t first = c->list == REPEATS;
        return group_page(c, &e.key, first + (start < c->offset ? c->offset - start : 0),
                          first + count);
    }
    return 0;
}

/* A comparison result contributes one visible representative per group.
 * Its denominator is the exact comparison scope used by that result tab. */
static int one_group(void *ctx, size_t id, const struct cc_group *g, uint64_t paths, size_t sources,
                     struct cc_error *err)
{
    struct coverage *c = ctx;
    (void)paths;
    struct cc_entry e = {.kind = CC_FILE, .key = g->key, .verified = true};
    if (cc_cancelled) {
        return cc_fail(err, "Statistics cancelled");
    }
    if (c->list != SUMMARY && c->returned < CC_STATS_ROWS &&
        c->totals[c->list].count >= c->offset) {
        struct cc_catalog *catalog = c->p->sources[id].catalog;
        uint64_t row;
        if (cc_occurrence(catalog, g, 0, &row, err) || cc_row(catalog, row, &e, err) ||
            !e.verified || cc_key_cmp(&e.key, &g->key)) {
            cc_entry_clear(&e);
            return cc_fail(err, "Invalid result representative");
        }
    }
    int rc = account(c, LOGICAL, id, e.path, g->key.size, e.row) ||
             content(c, id, &e, cc_covered(c->p, &e, id), sources > 1, true);
    cc_entry_clear(&e);
    return rc;
}

static int aggregate(struct coverage *c, int n, char **args)
{
    for (int i = 0; i < n; ++i) {
        int id = cc_source_id(c->p, args[i]);
        if (id < 0 || c->scope[id]) {
            return cc_fail(c->err, "Select distinct known sources to compare");
        }
        c->scope[id] = true;
    }
    char **ids = calloc(c->p->count + 1, sizeof(*ids));
    if (!ids) {
        return cc_fail(c->err, "Cannot allocate a statistics scope");
    }
    size_t included = 0;
    int rc = 0;
    for (size_t i = 0; i < c->p->count && !rc; ++i) {
        const struct cc_source *s = c->p->sources + i;
        if (n && !c->scope[i]) {
            continue;
        }
        c->scope[i] = true;
        const struct cc_info *info = s->info;
        if (!info) {
            c->stale = true;
            continue;
        }
        ids[included++] = s->uuid;
        if (info->logical_bytes > UINT64_MAX - c->totals[LOGICAL].bytes) {
            rc = cc_fail(c->err, "Source bytes exceed 64-bit totals");
            break;
        }
        if (add(c, LOGICAL, info->files, 0) || add(c, PENDING, info->unverified, 0) ||
            add(c, EMPTY, info->empty, 0) || add(c, FOLDERS, info->dirs, 0)) {
            rc = -1;
            break;
        }
        c->totals[LOGICAL].bytes += info->logical_bytes;
    }
    if (included && !rc) {
        rc = cc_visit_groups(c->p, (int)included, ids, "min-sources", "1", joined, c, c->err);
    }
    free(ids);
    if (rc) {
        return -1;
    }
    struct amount *v = c->totals;
    if (v[DISTINCT].bytes > v[LOGICAL].bytes ||
        v[REPEATS].bytes > v[LOGICAL].bytes - v[DISTINCT].bytes) {
        return cc_fail(c->err, "Statistics disagree with catalog lengths");
    }
    v[PENDING].bytes = v[LOGICAL].bytes - v[DISTINCT].bytes - v[REPEATS].bytes;

    if (c->list != LOGICAL && c->list != PENDING && c->list != EMPTY && c->list != FOLDERS) {
        return 0;
    }
    uint64_t offset = c->offset;
    for (size_t i = 0; i < c->p->count && c->returned < CC_STATS_ROWS; ++i) {
        struct cc_source *s = c->p->sources + i;
        if (!c->scope[i] || !s->info) {
            continue;
        }
        for (uint64_t j = 0; j < s->info->rows && c->returned < CC_STATS_ROWS; ++j) {
            struct cc_entry e = {0};
            if (cc_cancelled || cc_row_meta(s->catalog, j, &e, c->err)) {
                return cc_fail(c->err, "Cannot finish statistics paths");
            }
            bool hit = c->list == FOLDERS   ? e.kind == CC_DIR
                       : e.kind != CC_FILE  ? false
                       : c->list == EMPTY   ? e.verified && !e.key.size
                       : c->list == PENDING ? !e.verified
                                            : true;
            if (hit && !offset) {
                if (item(c, i, e.path, e.key.size, j)) {
                    cc_entry_clear(&e);
                    return -1;
                }
            } else if (hit) {
                --offset;
            }
            cc_entry_clear(&e);
        }
    }
    return 0;
}

static int plan(struct coverage *c, const char *path)
{
    for (size_t i = 0; i < c->p->n; ++i) {
        const struct cc_selection *s = c->p->items + i;
        if (cc_cancelled) {
            return cc_fail(c->err, "Statistics cancelled");
        }
        if (*path && !cc_under(path, s->dest)) {
            continue;
        }
        if (s->kind == CC_DIR) {
            if (account(c, FOLDERS, SIZE_MAX, s->dest, 0, 0)) {
                return -1;
            }
        } else if (account(c, LOGICAL, SIZE_MAX, s->dest, s->key.size, 0) ||
                   account(c, s->key.size ? DISTINCT : EMPTY, SIZE_MAX, s->dest, s->key.size, 0)) {
            return -1;
        }
    }
    return 0;
}

static int evidence(const struct coverage *c)
{
    if (c->page && c->p->count) {
        c->page->observed = calloc(c->p->count, sizeof(*c->page->observed));
        if (!c->page->observed)
            return cc_fail(c->err, "Cannot retain observed sources");
    }
    for (size_t i = 0; i < c->p->count; ++i) {
        const struct cc_source *s = c->p->sources + i;
        const struct cc_info *m = s->info;
        const char *state = !m                   ? "missing"
                            : s->volume_conflict ? "conflict"
                            : s->online          ? "mounted"
                                                 : "offline";
        if (c->page) {
            struct cc_observed_source *row = &c->page->observed[c->page->n_sources++];
            memcpy(row->uuid, s->uuid, sizeof(row->uuid));
            row->inside = c->scope[i];
            row->missing = !m;
            row->state = state;
            row->scanned = m ? m->scanned : 0;
            row->unverified = m ? m->unverified : 0;
            row->exclusions = m ? m->n_exclude : 0;
            continue;
        }
        fprintf(cc_output(), "observed\t%s\t%d\t%s\t%" PRId64 "\t%" PRIu64 "\t%zu\n", s->uuid,
                c->scope[i], state, m ? m->scanned : 0, m ? m->unverified : 0,
                m ? m->n_exclude : 0);
    }
    return 0;
}

/* A source contributes one independent location per shared content key. Keep
 * only the aliases of that key on the evaluated source. Reference paths are
 * streamed in merge order, so no project-wide filename index is needed. */
struct alias {
    char *path;
    const char *name;
    uint64_t row;
    bool same_path, same_name;
};

struct contribution {
    struct coverage *c;
    int *ids;
    struct alias *paths, **names;
    size_t count, remaining;
};

static int compare_paths(const void *x, const void *y)
{
    const struct alias *a = x, *b = y;
    return strcmp(a->path, b->path);
}

static int compare_names(const void *x, const void *y)
{
    const struct alias *const *a = x, *const *b = y;
    return strcmp((*a)->name, (*b)->name);
}

static int compare_aliases(const void *x, const void *y)
{
    int order = compare_names(x, y);
    const struct alias *const *a = x, *const *b = y;
    return order ? order : compare_paths(*a, *b);
}

static void clear_aliases(struct contribution *t)
{
    for (size_t i = 0; i < t->count; ++i)
        free(t->paths[i].path);
    free(t->paths);
    free(t->names);
    t->paths = NULL;
    t->names = NULL;
    t->count = 0;
}

static int additional_names(struct contribution *t, uint64_t size)
{
    for (size_t i = 0; i < t->count; ++i)
        if (!t->paths[i].same_path &&
            account(t->c, NEW_PATHS, t->ids[0], t->paths[i].path, size, t->paths[i].row))
            return -1;
    for (size_t i = 0; i < t->count;) {
        const struct alias *a = t->names[i++];
        bool known = a->same_name;
        while (i < t->count && !strcmp(a->name, t->names[i]->name))
            known |= t->names[i++]->same_name;
        if (!known && account(t->c, NEW_NAMES, t->ids[0], a->path, size, a->row))
            return -1;
    }
    clear_aliases(t);
    return 0;
}

static int contribution_member(void *ctx, const struct cc_key *key, size_t index, uint64_t ordinal,
                               bool first, size_t count, struct cc_error *err)
{
    struct contribution *t = ctx;
    struct coverage *c = t->c;
    /* The evaluated source is always first. Skip keys absent from it. */
    if (first)
        t->remaining = index ? 0 : count;
    if (!t->remaining)
        return 0;
    --t->remaining;
    int id = t->ids[index];
    struct cc_catalog *catalog = c->p->sources[id].catalog;
    struct cc_group g;
    if (cc_group(catalog, ordinal, &g, err) || !g.count || cc_key_cmp(key, &g.key))
        return cc_fail(err, "Cannot read contribution group");
    if (first && count == 1) {
        /* Private groups need no path resolution until an item is requested. */
        for (uint64_t i = 0; i < g.count; ++i) {
            if (cc_cancelled)
                return cc_fail(err, "Contribution cancelled");
            struct cc_entry e = {0};
            bool wanted = c->list == (i ? REPEATS : DISTINCT) || (!i && c->list == EXCLUSIVE);
            if (wanted && c->returned < CC_STATS_ROWS && c->totals[c->list].count >= c->offset) {
                uint64_t row;
                if (cc_occurrence(catalog, &g, i, &row, err) || cc_row_meta(catalog, row, &e, err))
                    return -1;
            }
            int rc = (!i && account(c, EXCLUSIVE, id, e.path, key->size, e.row)) ||
                     account(c, i ? REPEATS : DISTINCT, id, e.path, key->size, e.row);
            cc_entry_clear(&e);
            if (rc)
                return -1;
        }
        return 0;
    }
    if (first) {
        t->paths = calloc(g.count, sizeof(*t->paths));
        t->names = calloc(g.count, sizeof(*t->names));
        if (!t->paths || !t->names)
            return cc_fail(err, "Cannot allocate contribution names");
    }
    for (uint64_t i = 0; i < g.count; ++i) {
        if (cc_cancelled)
            return cc_fail(err, "Contribution cancelled");
        struct cc_entry e = {0};
        uint64_t row;
        if (cc_occurrence(catalog, &g, i, &row, err) || cc_row_meta(catalog, row, &e, err))
            return -1;
        const char *slash = strrchr(e.path, '/');
        struct alias a = {.row = row, .path = e.path, .name = slash ? slash + 1 : e.path};
        if (first) {
            t->paths[t->count++] = a;
            e.path = NULL;
            cc_entry_clear(&e);
            if ((!i && account(c, SHARED, id, a.path, key->size, row)) ||
                (!i && count == 2 && account(c, SECOND, id, a.path, key->size, row)) ||
                account(c, ELSEWHERE, id, a.path, key->size, row) ||
                account(c, i ? REPEATS : DISTINCT, id, a.path, key->size, row))
                return -1;
        } else {
            struct alias *needle = &a;
            struct alias *path = bsearch(&a, t->paths, t->count, sizeof(*t->paths), compare_paths);
            struct alias **name =
                bsearch(&needle, t->names, t->count, sizeof(*t->names), compare_names);
            if (path)
                path->same_path = true;
            if (name)
                (*name)->same_name = true;
            cc_entry_clear(&e);
        }
    }
    if (first) {
        qsort(t->paths, t->count, sizeof(*t->paths), compare_paths);
        for (size_t i = 0; i < t->count; ++i)
            t->names[i] = t->paths + i;
        qsort(t->names, t->count, sizeof(*t->names), compare_aliases);
    }
    return t->remaining ? 0 : additional_names(t, key->size);
}

static int contribution(struct coverage *c, int n, char **args)
{
    if (!n || (size_t)n > c->p->count)
        return cc_fail(c->err, "Select a source and its comparison scope");
    int *ids = calloc(n, sizeof(*ids));
    if (!ids)
        return cc_fail(c->err, "Cannot allocate contribution scope");
    for (int i = 0; i < n; ++i) {
        int id = source_id(c, args[i]);
        if (id < 0 || c->scope[id]) {
            free(ids);
            return cc_fail(c->err, "Select distinct sources with available catalogs");
        }
        c->scope[id] = true;
        ids[i] = id;
    }
    c->stale = false;
    struct contribution t = {.c = c, .ids = ids};
    int id = ids[0];
    int rc = cc_visit_scope_members(c->p, n, args, contribution_member, &t, c->err);
    clear_aliases(&t);
    free(ids);
    if (rc)
        return -1;
    struct cc_source *s = c->p->sources + id;
    const struct cc_info *info = s->info;
    struct amount *v = c->totals;
    if (v[DISTINCT].bytes > info->logical_bytes ||
        v[REPEATS].bytes > info->logical_bytes - v[DISTINCT].bytes)
        return cc_fail(c->err, "Contribution exceeds source inventory");
    if (c->list == LOGICAL || c->list == PENDING || c->list == EMPTY) {
        for (uint64_t i = 0; i < info->rows; ++i) {
            struct cc_entry e = {0};
            if (cc_cancelled || cc_row_meta(s->catalog, i, &e, c->err))
                return cc_fail(c->err, "Cannot list source paths");
            if (e.kind == CC_FILE &&
                (account(c, LOGICAL, id, e.path, e.key.size, e.row) ||
                 (!e.verified && account(c, PENDING, id, e.path, e.key.size, e.row)) ||
                 (e.verified && !e.key.size && account(c, EMPTY, id, e.path, 0, e.row))))
                rc = -1;
            cc_entry_clear(&e);
            if (rc)
                return -1;
        }
    } else {
        v[LOGICAL] = (struct amount){info->files, info->logical_bytes};
        v[EMPTY].count = info->empty;
        v[PENDING] = (struct amount){info->unverified,
                                     info->logical_bytes - v[DISTINCT].bytes - v[REPEATS].bytes};
    }
    return 0;
}

static int whole_path(const char *uuid, struct cc_entry *e, uint64_t paths, size_t sources,
                      void *ctx)
{
    struct coverage *c = ctx;
    (void)paths;
    (void)sources;
    int id = source_id(c, uuid);
    if (id < 0)
        return -1;
    c->scope[id] = true;
    if (path_row(c, id, e, false, 0, false))
        return -1;
    return e->kind == CC_DIR ? directory(c, id, e->path, "") : 0;
}

static int chart_member(void *ctx, const struct cc_source *s, const struct cc_entry *row,
                        const char *bucket, bool covered)
{
    struct coverage *c = ctx;
    (void)bucket;
    (void)covered;
    if (c->virtual_chart)
        return account(c, LOGICAL, SIZE_MAX, row->path, row->key.size, 0) ||
               account(c, row->key.size ? DISTINCT : EMPTY, SIZE_MAX, row->path, row->key.size, 0);
    size_t id = s - c->p->sources;
    c->scope[id] = true;
    return path_row(c, id, row, false, 0, false);
}

static int chart_scope(struct coverage *c, int n, char **args)
{
    if (n < 6 || (strcmp(args[3], "all") && strcmp(args[3], "eligible")))
        return cc_fail(c->err, "Choose an applied Disk Usage scope");
    int id = -1;
    if (strcmp(args[0], "-") && (id = source_id(c, args[0])) < 0)
        return -1;
    c->virtual_chart = !strcmp(args[5], "plan");
    c->eligible = !strcmp(args[3], "eligible");
    const struct cc_usage_writer writer = {c, chart_member, NULL};
    return cc_usage_scoped(c->p, id, args[1], args[2], 0, UINT64_MAX, *args[4] ? args[4] : NULL,
                           c->eligible, n - 5, args + 5, &writer, c->err);
}

static int measure(struct coverage *c, const char *subject, int n, char **args)
{
    if (!strcmp(subject, "chart"))
        return chart_scope(c, n, args);
    if (n && !strcmp(subject, "matches"))
        return cc_visit_selected(c->p, n, args, whole_path, c, c->err);
    if (!strcmp(subject, "contribution"))
        return contribution(c, n, args);
    if (c->list >= SECOND)
        return cc_fail(c->err, "Choose a contribution scope for this metric");
    if ((!strcmp(subject, "project") && !n) || (!strcmp(subject, "sources") && n)) {
        return aggregate(c, n, args);
    }
    if ((!strcmp(subject, "pair") && n == 2) || (!strcmp(subject, "single") && n == 1) ||
        (!strcmp(subject, "groups") && n >= 3)) {
        return cc_visit_comparison(c->p, subject, n, args, c->scope, one_group, c, c->err);
    }
    if (!strcmp(subject, "plan") && n == 1) {
        return plan(c, args[0]);
    }
    if (!strcmp(subject, "search") && n == 1) {
        struct cc_search *q = cc_search_open(c->p, args[0], c->err);
        if (!q) {
            return -1;
        }
        for (size_t i = 0; i < c->p->count; ++i) {
            c->scope[i] = cc_search_source(q, i);
        }
        int rc = cc_search_collect(q, false, true, true, search_row, c, c->err);
        cc_search_close(q);
        return rc;
    }
    if ((!strcmp(subject, "entry") && n == 2) || (!strcmp(subject, "selection") && n && !(n % 2))) {
        return selected(c, n, args, !strcmp(subject, "entry"));
    }
    if ((!strcmp(subject, "source") && n == 1) ||
        (!strcmp(subject, "folder") && n == 4 &&
         (!strcmp(args[3], "eligible") || !strcmp(args[3], "all")))) {
        int id = source_id(c, args[0]);
        if (id < 0) {
            return -1;
        }
        c->scope[id] = true;
        c->eligible = n == 4 && !strcmp(args[3], "eligible");
        if (c->eligible && cc_check_directory_mask(c->p, id, c->err))
            return -1;
        return directory(c, id, n == 4 ? args[1] : "", n == 4 ? args[2] : "");
    }
    return cc_fail(c->err, "Choose an available statistics subject");
}

static int collect(struct cc_project *p, const char *metric, uint64_t offset, int n, char **args,
                   cc_match_fn visit, void *ctx, struct cc_error *err)
{
    struct coverage c = {
        .p = p, .err = err, .stale = p->missing, .offset = offset, .visit = visit, .context = ctx};
    if (!visit && cc_active_job)
        c.page = cc_active_job->statistics;
    while (c.list < N_BUCKETS && strcmp(buckets[c.list], metric))
        ++c.list;
    if (c.list == N_BUCKETS)
        return cc_fail(err, "Unknown statistics metric");
    if (visit && (c.list == SUMMARY || c.list == FOLDERS || !strcmp(args[0], "plan") ||
                  (!strcmp(args[0], "chart") && n >= 7 &&
                   (!strcmp(args[6], "plan") ||
                    (n > 7 && !strcmp(args[6], "matches") && !strcmp(args[7], "statistic"))))))
        return cc_fail(err, "Choose a catalog file metric without nested statistics");
    c.scope = calloc(p->count + 1, sizeof(*c.scope));
    c.maps = calloc(p->count + 1, sizeof(*c.maps));
    if (!c.scope || !c.maps) {
        free(c.scope);
        free(c.maps);
        return cc_fail(err, "Cannot allocate statistics");
    }
    int rc = measure(&c, args[0], n - 1, args + 1);
    if (!rc && c.compact) {
        rc = combine(&c);
    }
    if (!rc && !visit) {
        bool broad = !strcmp(args[0], "project") || !strcmp(args[0], "sources") ||
                     !strcmp(args[0], "pair") || !strcmp(args[0], "single") ||
                     !strcmp(args[0], "groups");
        bool output = !strcmp(args[0], "plan") || c.virtual_chart;
        bool source_delta = !strcmp(args[0], "contribution");
        if (!output) {
            rc = evidence(&c);
        }
        for (int i = LOGICAL; i < N_BUCKETS; ++i) {
            if ((i == FOLDERS && !strcmp(args[0], "chart")) || (!source_delta && i >= SECOND) ||
                (source_delta && (i == FOLDERS || i == PLANNED || i == OUTSIDE || i == PLACED ||
                                  i == ELIGIBLE || i == ATTRIBUTES)) ||
                (broad && (i == ELIGIBLE || i == ATTRIBUTES)) ||
                (output && i != LOGICAL && i != DISTINCT && i != EMPTY && i != FOLDERS)) {
                continue;
            }
            if (c.page) {
                struct cc_stat_metric *metric_row = &c.page->metrics[c.page->n_metrics++];
                metric_row->key = buckets[i];
                metric_row->count = c.totals[i].count;
                metric_row->bytes = c.totals[i].bytes;
                continue;
            }
            fprintf(cc_output(), "metric\t%s\t%" PRIu64 "\t%" PRIu64 "\n", buckets[i],
                    c.totals[i].count, c.totals[i].bytes);
        }
        if (c.page) {
            struct cc_inspection *file = &c.page->inspection;
            c.page->total = file->file.kind == CC_FILE
                                ? (file->file.verified ? file->paths : 1)
                                : c.totals[c.list].count;
            c.page->offset = offset;
            c.page->partial = c.stale;
            c.page->ready = !rc;
        } else {
            fprintf(cc_output(), "complete\t%s\t%" PRIu64 "\t%" PRIu64 "\n",
                    c.stale ? "partial" : "available", c.returned, c.totals[c.list].count);
        }
    }
    for (size_t i = 0; i < p->count; ++i) {
        free(c.maps[i].marked);
        free(c.maps[i].sources);
        free(c.maps[i].covered);
    }
    free(c.scope);
    free(c.maps);
    return rc || ferror(cc_output()) ? -1 : 0;
}

int cc_statistics(struct cc_project *p, int n, char **args, struct cc_error *err)
{
    if (!n)
        return cc_fail(err, "Select a statistics metric");
    if (!strcmp(args[0], "verify") || !strcmp(args[0], "ledger") || !strcmp(args[0], "archive") ||
        !strcmp(args[0], "audit-file"))
        return cc_statistics_evidence(p, n, args, err);
    uint64_t offset;
    if (n < 3 || cc_decimal(args[1], &offset))
        return cc_fail(err, "Use --statistics METRIC OFFSET SUBJECT [SCOPE...]");
    return collect(p, args[0], offset, n - 2, args + 2, NULL, NULL, err);
}

/* This resolver is for Disk Usage membership only. It cannot broaden a
 * writable result selection or recursively evaluate another contributor list. */
int cc_usage_matches(struct cc_project *p, int n, char **args, cc_match_fn visit, void *ctx,
                     struct cc_error *err)
{
    if (n >= 3 && !strcmp(args[0], "statistic"))
        return collect(p, args[1], 0, n - 2, args + 2, visit, ctx, err);
    return cc_visit_selected(p, n, args, visit, ctx, err);
}
