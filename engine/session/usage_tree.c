/* A bounded tree over a complete scope. Directory totals are computed before
 * ranking. Hidden siblings contribute to every total and remain reachable by
 * cursor. A group can occur in two branches but counts once in their parent. */
#include "directory.h"
#include "internal.h"
#include "search.h"
#include "usage_groups.h"
#include "usage_index.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum { LEVELS = 5, SPARSE_LIMIT = 1024 };
enum order { BY_BYTES, BY_FILES, BY_NAME, BY_DISTINCT, BY_REPEATS, BY_UNVERIFIED };
enum scope { SOURCE, PROJECT, PLAN, SOURCES, SELECTION, SEARCH, COMPARED, MATCHES };
static const char *const scopes[] = {"source", "project",  "plan",    "sources", "selection",
                                     "search", "compared", "matches", NULL};

struct amount {
    uint64_t bytes, files, distinct, unverified, pending, empty, groups;
};

struct node {
    struct amount total;
    char *path;
    const char *id;
    const struct cc_selection *origin;
    struct node *children;
    uint64_t count;
    size_t kept;
    uint32_t first;
    bool directory;
};

struct mark {
    int id;
    const char *path;
    uint64_t row;
};

struct probe {
    int source;
    uint32_t group;
};

struct tree {
    struct cc_project *p;
    struct cc_error *err;
    struct node line[LEVELS + 1];
    struct cc_usage_index *index;
    struct mark *marks;
    size_t n_marks;
    struct probe sparse[SPARSE_LIMIT];
    uint64_t n_groups;
    uint8_t **hits;
    struct cc_group_map *map;
    uint32_t *seen, sequence;
    uint64_t scanned, before, bound;
    const char *after, *dir, *filter;
    unsigned depth, level;
    int id, focus;
    enum order order;
    bool reverse;
    enum scope scope;
    bool eligible, combined;
    cc_usage_fn member;
    cc_resolve_fn resolve;
    bool inside;
    void *context;
};

static uint64_t weight(const struct tree *t, const struct node *node)
{
    const struct amount *a = &node->total;
    switch (t->order) {
    case BY_NAME:
        return 0;
    case BY_FILES:
        return a->files;
    case BY_DISTINCT:
        return a->distinct;
    case BY_UNVERIFIED:
        return a->unverified;
    case BY_REPEATS:
        return a->bytes - a->unverified - a->distinct;
    default:
        return a->bytes;
    }
}

static void clear(struct node *node)
{
    /* Only the requested display depth recurses here. Catalog traversal below
     * has an explicit stack and remains independent of host stack limits. */
    for (size_t i = 0; i < node->kept; ++i) {
        clear(node->children + i);
    }
    free(node->children);
    free(node->path);
    *node = (struct node){0};
}

static bool precedes(const struct tree *t, const struct node *a, const struct node *b)
{
    uint64_t x = weight(t, a), y = weight(t, b);
    if (x != y) {
        return t->reverse ? x < y : x > y;
    }
    int order = strcmp(a->id, b->id);
    if (!order) {
        order = strcmp(a->path, b->path);
    }
    return t->reverse ? order > 0 : order < 0;
}

/* The cursor holds the last weight and the raw source/path tie break.
 * No cursor path is used to open a file or change the selection. */
static bool behind(const struct tree *t, const struct node *node)
{
    uint64_t w = weight(t, node);
    if (w != t->bound) {
        return t->reverse ? w > t->bound : w < t->bound;
    }
    size_t n = strlen(node->id);
    int order = strncmp(node->id, t->after, n);
    if (!order && t->after[n] == ':') {
        order = strcmp(node->path, t->after + n + 1);
    }
    return t->reverse ? order < 0 : order > 0;
}

static int retain(struct tree *t, struct node *child)
{
    static const size_t widths[LEVELS] = {32, 5, 3, 2, 2};
    struct node *parent = t->line + t->level;
    size_t limit = widths[t->level];
    parent->count++;
    /* All metrics and scope filters are final here. Save a compact copy
     * before cursor filtering and the chart's bounded ranking. */
    if (!t->level && t->index) {
        const struct cc_selection *origin = child->origin;
        bool linked = origin && origin->source < t->p->count;
        struct cc_usage_node row = {.id = child->id,
                                    .path = child->path,
                                    .original_id = linked ? t->p->sources[origin->source].uuid : "",
                                    .original_path = linked ? origin->path : "",
                                    .bytes = child->total.bytes,
                                    .files = child->total.files,
                                    .distinct = child->total.distinct,
                                    .unverified = child->total.unverified,
                                    .children = child->count,
                                    .directory = child->directory};
        if (cc_usage_index_node(t->index, &row, weight(t, child), t->err))
            return -1;
    }
    if (!t->level && t->after && !behind(t, child)) {
        t->before++;
        return 0;
    }
    if (parent->kept == limit && !precedes(t, child, parent->children + limit - 1)) {
        return 0;
    }
    if (!parent->children) {
        parent->children = calloc(limit, sizeof(*parent->children));
        if (!parent->children) {
            return cc_fail(t->err, "Cannot allocate visible branches");
        }
    }
    if (parent->kept == limit) {
        clear(parent->children + --parent->kept);
    }
    size_t i = parent->kept++;
    while (i && precedes(t, child, parent->children + i - 1)) {
        parent->children[i] = parent->children[i - 1];
        --i;
    }
    parent->children[i] = *child;
    *child = (struct node){0};
    return 0;
}

static int enter(struct tree *t, const char *id, const char *path, size_t n)
{
    struct node *v = &t->line[++t->level];
    v->id = id;
    v->path = malloc(n + 1);
    v->directory = true;
    v->first = t->sequence;
    if (!v->path) {
        return cc_fail(t->err, "Cannot retain a folder path");
    }
    memcpy(v->path, path, n);
    v->path[n] = 0;
    return 0;
}

static int leave(struct tree *t)
{
    struct node *v = t->line + t->level--;
    bool filtered = t->scope == SELECTION || t->hits;
    int rc = filtered && !v->total.files ? 0 : retain(t, v);
    clear(v);
    return rc;
}

static int mark_order(const void *x, const void *y)
{
    const struct mark *a = x, *b = y;
    return a->id == b->id ? cc_path_order(a->path, b->path) : a->id < b->id ? -1 : 1;
}

static int hits(void *ctx, size_t source, const struct cc_entry *row, uint64_t paths,
                size_t sources, bool covered, struct cc_error *err)
{
    struct tree *t = ctx;
    (void)paths;
    (void)sources;
    (void)covered;
    if ((row->kind != CC_FILE && !(t->scope == MATCHES && row->kind == CC_DIR)) ||
        (t->focus >= 0 && (size_t)t->focus != source)) {
        return 0;
    }
    if (row->kind == CC_DIR && cc_under(row->path, t->dir))
        t->inside = true;
    if (!t->hits[source]) {
        t->hits[source] = calloc((t->p->sources[source].info->rows + 7) / 8, 1);
        if (!t->hits[source]) {
            return cc_fail(err, "Cannot allocate search membership");
        }
    }
    t->hits[source][row->row / 8] |= 1u << (row->row % 8);
    return 0;
}

static int whole_hit(const char *uuid, struct cc_entry *row, uint64_t paths, size_t sources,
                     void *ctx)
{
    struct tree *t = ctx;
    int id = cc_source_id(t->p, uuid);
    if (id < 0)
        return cc_fail(t->err, "Selected source unavailable");
    return hits(ctx, id, row, paths, sources, false, t->err);
}

/* Use exactly the same representatives for a comparison in Statistics, usage
 * trees, grouped views and reports. The first source controls the pair order. */
int cc_visit_comparison(struct cc_project *p, const char *subject, int n, char **args, bool *scope,
                        cc_group_fn visit, void *ctx, struct cc_error *err)
{
    bool groups = !strcmp(subject, "groups");
    if (!(groups && n >= 3) && !(n == 1 && !strcmp(subject, "single")) &&
        !(n == 2 && !strcmp(subject, "pair")))
        return cc_fail(err, "Invalid comparison scope");
    if (n == 1 && p->missing)
        return cc_fail(err, "Cannot identify exclusive groups until all catalogs are located");
    for (int i = groups ? 2 : 0; i < n; ++i) {
        int id = cc_source_id(p, args[i]);
        if (id < 0 || !p->sources[id].catalog || scope[id])
            return cc_fail(err, "Choose distinct sources with available catalogs");
        scope[id] = true;
    }
    if (groups)
        return cc_visit_groups(p, n - 2, args + 2, args[0], args[1], visit, ctx, err);
    char **ids = calloc(p->count + 1, sizeof(*ids));
    if (!ids)
        return cc_fail(err, "Cannot allocate comparison scope");
    memcpy(ids, args, n * sizeof(*ids));
    for (size_t i = 0; i < p->count; ++i) {
        if (p->sources[i].catalog && !scope[i]) {
            scope[i] = true;
            ids[n++] = p->sources[i].uuid;
        }
    }
    int rc = cc_visit_groups(p, n, ids, subject, NULL, visit, ctx, err);
    free(ids);
    return rc;
}

static int representative(void *ctx, size_t id, const struct cc_group *group, uint64_t paths,
                          size_t sources, struct cc_error *err)
{
    struct tree *t = ctx;
    struct cc_entry row = {.kind = CC_FILE};
    if (cc_occurrence(t->p->sources[id].catalog, group, 0, &row.row, err))
        return -1;
    return hits(t, id, &row, paths, sources, false, err);
}

static int retain_file(struct tree *t, const struct cc_entry *e, const struct cc_selection *origin)
{
    uint64_t size = e->key.size;
    bool content = e->verified && size;
    struct node leaf = {.id = origin ? "" : t->p->sources[t->id].uuid,
                        .path = e->path,
                        .origin = origin,
                        .total = {.bytes = size,
                                  .files = 1,
                                  .distinct = content ? size : 0,
                                  .groups = content,
                                  .pending = !e->verified,
                                  .unverified = e->verified ? 0 : size,
                                  .empty = e->verified && !size}};
    /* Copy the name only if the row survives the bounded ranking. */
    int rc = retain(t, &leaf);
    if (!rc && !leaf.path) {
        struct node *v = t->line + t->level;
        for (size_t i = 0; i < v->kept; i++) {
            if (v->children[i].path == e->path) {
                v->children[i].path = strdup(e->path);
                if (!v->children[i].path) {
                    return cc_fail(t->err, "Cannot retain a file name");
                }
                break;
            }
        }
    }
    return rc;
}

/* Depth-first traversal numbers visible branches monotonically. If the last
 * appearance predates the branch, this is its first occurrence there. One
 * four-byte array covers every depth, and is released at each source change. */
static int account(struct tree *t, const struct cc_entry *e, const struct cc_selection *origin)
{
    uint64_t size = e->key.size;
    uint32_t last = 0;
    bool content = e->verified && size;
    if (!origin) {
        if (t->hits && !(t->hits[t->id][e->row / 8] & (1u << (e->row % 8)))) {
            return 0;
        }
        if (t->member)
            return t->member(t->context, t->id, e, t->err);
        if (content) {
            uint32_t g;
            if (cc_group_ref(t->p->sources[t->id].catalog, e->row, &g, t->err)) {
                return -1;
            }
            if (t->map->marked) {
                t->map->marked[g / 8] |= 1u << (g % 8);
            }
            if (t->seen) {
                last = t->seen[g];
                t->seen[g] = t->sequence;
            }
            if (!last && t->map->marked && t->n_groups < SPARSE_LIMIT) {
                t->sparse[t->n_groups] = (struct probe){t->id, g};
            }
            t->n_groups += !last;
        }
    }
    if (UINT64_MAX - t->line[0].total.bytes < size) {
        return cc_fail(t->err, "Logical bytes exceed 64-bit totals");
    }
    for (unsigned i = 0; i <= t->level; ++i) {
        struct node *v = t->line + i;
        v->total.files++;
        v->total.bytes += size;
        if (!e->verified) {
            v->total.pending++;
            v->total.unverified += size;
        } else if (!size) {
            v->total.empty++;
        } else if (origin || ((!t->combined || i) && last < v->first)) {
            v->total.distinct += size;
            v->total.groups++;
        }
    }
    if (t->level >= t->depth) {
        return 0;
    }
    return retain_file(t, e, origin);
}

struct frame {
    uint64_t next, end;
    bool visible, inside;
};

static int scan_folder(struct tree *t, const char *dir, bool ranked_only)
{
    struct cc_source *s = t->p->sources + t->id;
    size_t cap = 32, n = 1;
    struct frame *stack = calloc(cap, sizeof(*stack));
    if (!stack) {
        return cc_fail(t->err, "Cannot allocate folder stack");
    }
    uint64_t count;
    int rc = cc_children(s->catalog, dir, &stack[0].next, &count, t->err);
    if (rc) {
        free(stack);
        return cc_fail(t->err, "Selected folder is unavailable");
    }
    stack[0].end = stack[0].next + count;
    stack[0].inside = t->inside;
    while (n && !rc) {
        if (cc_cancelled) {
            rc = cc_fail(t->err, "Disk usage cancelled");
            break;
        }
        struct frame *f = &stack[n - 1];
        if (f->next == f->end) {
            if (f->visible) {
                rc = leave(t);
            }
            --n;
            continue;
        }
        if (!(t->scanned++ & 65535)) {
            cc_progress("Disk usage    /    %" PRIu64 " entries read", t->scanned);
        }
        struct cc_entry e = {0};
        rc = (t->member ? cc_row : cc_row_meta)(s->catalog, f->next++, &e, t->err);
        if (rc) {
            break;
        }
        /* A Files filter matches direct child names. A matching directory
         * contributes its entire subtree, regardless of descendant names. */
        const char *base = t->filter && n == 1 ? strrchr(e.path, '/') : NULL;
        if ((t->filter && n == 1 && !strstr(base ? base + 1 : e.path, t->filter)) ||
            (t->eligible && (cc_masked(e.row) || cc_rejected(t->p, t->id, e.path)))) {
            cc_entry_clear(&e);
            continue;
        }
        if (ranked_only && (e.kind == CC_DIR || (e.kind == CC_FILE && !e.verified))) {
            cc_entry_clear(&e);
            rc = cc_fail(t->err, "Rows disagree with the source inventory");
            break;
        }
        if (e.kind == CC_FILE) {
            if (f->inside)
                t->hits[t->id][e.row / 8] |= 1u << (e.row % 8);
            rc = ranked_only ? retain_file(t, &e, NULL) : account(t, &e, NULL);
        } else if (e.kind == CC_DIR) {
            if (n == cap) {
                struct frame *next = cap <= SIZE_MAX / 2 / sizeof(*next)
                                         ? realloc(stack, 2 * cap * sizeof(*next))
                                         : NULL;
                if (!next) {
                    cc_entry_clear(&e);
                    rc = cc_fail(t->err, "Cannot grow folder stack");
                    break;
                }
                cap *= 2;
                stack = next;
            }
            struct frame *next = &stack[n++];
            next->inside =
                stack[n - 2].inside ||
                (t->scope == MATCHES && (t->hits[t->id][e.row / 8] & (1u << (e.row % 8))));
            next->visible = t->level < t->depth;
            if (next->visible) {
                t->sequence++;
                rc = enter(t, s->uuid, e.path, strlen(e.path));
            }
            if (!rc) {
                rc = cc_children(s->catalog, e.path, &next->next, &count, t->err);
                if (!rc) {
                    next->end = next->next + count;
                }
            }
        }
        cc_entry_clear(&e);
    }
    free(stack);
    return rc;
}

/* Marks are disjoint and ordered by path component. Resolve only selected
 * rows and subtrees, building their common ancestors once at display depth. */
static int scan_selection(struct tree *t)
{
    struct cc_source *s = t->p->sources + t->id;
    unsigned base = t->level;
    for (size_t i = 0; i < t->n_marks; ++i) {
        const struct mark *mark = t->marks + i;
        if (mark->id != t->id) {
            continue;
        }
        if (cc_cancelled) {
            return cc_fail(t->err, "Disk usage cancelled");
        }
        if (cc_under(mark->path, t->dir)) {
            if (t->eligible && cc_rejected(t->p, t->id, t->dir)) {
                return 0;
            }
            return scan_folder(t, t->dir, false);
        }
        if ((*t->dir && !cc_under(t->dir, mark->path)) ||
            (t->eligible && cc_rejected(t->p, t->id, mark->path))) {
            continue;
        }
        while (t->level > base && !cc_under(t->line[t->level].path, mark->path)) {
            if (leave(t)) {
                return -1;
            }
        }
        struct cc_entry e = {0};
        if ((t->member ? cc_row : cc_row_meta)(s->catalog, mark->row, &e, t->err)) {
            return cc_fail(t->err, "Selected row no longer exists");
        }
        if (t->eligible && cc_masked(e.row)) {
            cc_entry_clear(&e);
            continue;
        }
        const char *prefix = t->level == base ? t->dir : t->line[t->level].path;
        size_t pos = *prefix ? strlen(prefix) + 1 : 0;
        while (t->level < t->depth) {
            const char *end = strchr(e.path + pos, '/');
            if (!end && e.kind != CC_DIR) {
                break;
            }
            size_t len = end ? (size_t)(end - e.path) : strlen(e.path);
            t->sequence++;
            if (enter(t, s->uuid, e.path, len)) {
                cc_entry_clear(&e);
                return -1;
            }
            if (!end) {
                break;
            }
            pos = len + 1;
        }
        int rc = e.kind == CC_DIR    ? scan_folder(t, e.path, false)
                 : e.kind == CC_FILE ? account(t, &e, NULL)
                                     : 0;
        cc_entry_clear(&e);
        if (rc) {
            return -1;
        }
    }
    while (t->level > base) {
        if (leave(t)) {
            return -1;
        }
    }
    return 0;
}

/* Prefixes in the validated destination order include implicit parents.
 * Repeated nonempty content is already forbidden by the plan index. */
static int scan_plan(struct tree *t)
{
    size_t skip = *t->dir ? strlen(t->dir) + 1 : 0;
    bool found = !skip;
    for (size_t i = 0; i < t->p->n; ++i) {
        if (cc_cancelled) {
            return cc_fail(t->err, "Disk usage cancelled");
        }
        if (!(i & 65535)) {
            cc_progress("Measuring virtual output    /    %" PRIu64 " of %" PRIu64,
                        (uint64_t)i, (uint64_t)t->p->n);
        }
        const struct cc_selection *a = t->p->by_destination[i];
        if (skip && !cc_under(t->dir, a->dest)) {
            continue;
        }
        found = true;
        if (skip && !strcmp(t->dir, a->dest)) {
            if (a->kind != CC_DIR) {
                return cc_fail(t->err, "Select a virtual folder");
            }
            continue;
        }
        while (t->level && !cc_under(t->line[t->level].path, a->dest)) {
            if (leave(t)) {
                return -1;
            }
        }
        size_t pos = t->level ? strlen(t->line[t->level].path) + 1 : skip;
        while (t->level < t->depth) {
            const char *end = strchr(a->dest + pos, '/');
            if (!end && a->kind != CC_DIR) {
                break;
            }
            size_t len = end ? (size_t)(end - a->dest) : strlen(a->dest);
            if (enter(t, "", a->dest, len)) {
                return -1;
            }
            if (!end) {
                break;
            }
            pos = len + 1;
        }
        if (a->kind == CC_FILE) {
            struct cc_entry e = {.path = a->dest, .key = a->key, .verified = true, .kind = CC_FILE};
            if (t->member) {
                struct cc_source *s = t->p->sources + a->source;
                struct cc_entry original = {0};
                if (!s->catalog || cc_lookup(s->catalog, a->path, &original, t->err) ||
                    original.kind != CC_FILE || !original.verified ||
                    cc_key_cmp(&original.key, &a->key)) {
                    cc_entry_clear(&original);
                    return cc_fail(t->err, "Locate and reconcile the planned original first");
                }
                /* Preserve verified metadata, classify by the destination name. */
                e = original;
                e.path = a->dest;
                int rc = t->member(t->context, a->source, &e, t->err);
                cc_entry_clear(&original);
                if (rc)
                    return -1;
            } else if (account(t, &e, a)) {
                return -1;
            }
        }
    }
    while (t->level) {
        if (leave(t)) {
            return -1;
        }
    }
    return found ? 0 : cc_fail(t->err, "Virtual folder no longer exists");
}

static int parse_selection(struct tree *t, int n, char **args, bool *include)
{
    if (!n || n % 2) {
        return cc_fail(t->err, "Select source and path pairs");
    }
    t->marks = calloc(n / 2, sizeof(*t->marks));
    if (!t->marks) {
        return cc_fail(t->err, "Cannot allocate selected paths");
    }
    for (int i = 0; i < n; i += 2) {
        int id = cc_source_id(t->p, args[i]);
        if (id < 0 || !t->p->sources[id].catalog || !cc_valid_path(args[i + 1])) {
            return cc_fail(t->err, "Review selected paths and source catalogs");
        }
        include[id] = true;
        t->marks[i / 2] = (struct mark){.id = id, .path = args[i + 1]};
    }
    qsort(t->marks, n / 2, sizeof(*t->marks), mark_order);
    for (int i = 0; i < n / 2; ++i) {
        struct mark *current = t->marks + i;
        if (t->n_marks) {
            struct mark *prior = t->marks + t->n_marks - 1;
            if (prior->id == current->id && cc_under(prior->path, current->path)) {
                continue;
            }
        }
        struct cc_entry e = {0};
        if (cc_cancelled ||
            cc_lookup(t->p->sources[current->id].catalog, current->path, &e, t->err)) {
            return cc_fail(t->err, "Selection changed or unavailable");
        }
        current->row = e.row;
        cc_entry_clear(&e);
        t->marks[t->n_marks++] = *current;
    }
    return 0;
}

static int choose(struct tree *t, int n, char **args, bool *include)
{
    if (t->scope == SELECTION) {
        return parse_selection(t, n, args, include);
    }
    if (t->scope == SOURCES && n) {
        for (int i = 0; i < n; ++i) {
            int id = cc_source_id(t->p, args[i]);
            if (id < 0 || include[id]) {
                return cc_fail(t->err, "Choose distinct sources");
            }
            include[id] = true;
        }
        return 0;
    }
    if ((t->scope == SEARCH && n == 1) || (t->scope == COMPARED && n > 1) ||
        (t->scope == MATCHES && t->resolve && n)) {
        t->hits = calloc(t->p->count + 1, sizeof(*t->hits));
        if (!t->hits) {
            return cc_fail(t->err, "Cannot allocate search results");
        }
        if (t->scope == MATCHES) {
            for (size_t i = 0; i < t->p->count; ++i)
                include[i] = t->p->sources[i].catalog != NULL;
            return t->resolve(t->p, n, args, whole_hit, t, t->err);
        }
        if (t->scope == COMPARED)
            return cc_visit_comparison(t->p, args[0], n - 1, args + 1, include, representative, t,
                                       t->err);
        struct cc_search *q = cc_search_open(t->p, args[0], t->err);
        if (!q) {
            return -1;
        }
        for (size_t i = 0; i < t->p->count; ++i) {
            include[i] = cc_search_source(q, i);
        }
        int rc = cc_search_collect(q, false, false, false, hits, t, t->err);
        cc_search_close(q);
        return rc;
    }
    if (t->scope == SOURCE && t->focus >= 0 && n == 1) {
        t->filter = args[0];
        include[t->focus] = true;
        return 0;
    }
    if (!n && (t->scope == PROJECT || (t->scope == SOURCE && t->focus >= 0))) {
        for (size_t i = 0; i < t->p->count; ++i) {
            include[i] = true;
        }
        return 0;
    }
    return cc_fail(t->err, "Invalid scope arguments");
}

static int key_order(const void *x, const void *y)
{
    return cc_key_cmp(x, y);
}

/* Avoid reading every digest in a project to display a handful of files.
 * The fixed sparse budget also bounds random page reads on large scopes. */
static int sparse_union(struct tree *t, uint64_t *covered)
{
    struct cc_key *keys = calloc(t->n_groups + 1, sizeof(*keys));
    if (!keys) {
        return cc_fail(t->err, "Cannot collect selected content");
    }
    for (size_t i = 0; i < t->n_groups; ++i) {
        struct probe probe = t->sparse[i];
        struct cc_group g;
        if (cc_cancelled ||
            cc_group(t->p->sources[probe.source].catalog, probe.group, &g, t->err)) {
            free(keys);
            return cc_fail(t->err, "Cannot read selected content");
        }
        keys[i] = g.key;
    }
    qsort(keys, t->n_groups, sizeof(*keys), key_order);
    struct amount *a = &t->line[0].total;
    a->groups = a->distinct = 0;
    for (size_t i = 0; i < t->n_groups; ++i) {
        if (i && !memcmp(keys[i].sha512, keys[i - 1].sha512, 64)) {
            if (keys[i].size != keys[i - 1].size) {
                free(keys);
                return cc_fail(t->err, "Length mismatch for the same SHA-512");
            }
            continue;
        }
        a->groups++;
        a->distinct += keys[i].size;
        struct cc_entry item = {.key = keys[i], .kind = CC_FILE, .verified = true};
        if (cc_covered(t->p, &item, 0)) {
            *covered += keys[i].size;
        }
    }
    free(keys);
    return 0;
}

static int plan_probes(struct tree *t, uint64_t *covered)
{
    struct cc_catalog *catalog = t->p->sources[t->id].catalog;
    for (size_t i = 0; i < t->p->n; ++i) {
        const struct cc_selection *item = t->p->items + i;
        if (cc_cancelled) {
            return cc_fail(t->err, "Disk usage cancelled");
        }
        if (item->kind != CC_FILE || !item->key.size) {
            continue;
        }
        struct cc_group g;
        int found = cc_find(catalog, &item->key, &g, t->err);
        if (found < 0) {
            return -1;
        }
        if (!found && (!t->map->marked || (t->map->marked[g.index / 8] & (1u << (g.index % 8))))) {
            *covered += item->key.size;
        }
    }
    return 0;
}

/* A whole, verified publication already contains exact source totals. Only
 * leaf ranking needs row metadata in a flat catalog. A source at the depth
 * boundary needs no row reads, even when it contains folders. Pending
 * counts alone cannot determine pending bytes, so those sources still walk. */
static int from_manifest(struct tree *t, const struct cc_info *info)
{
    struct amount total = {.bytes = info->logical_bytes,
                           .files = info->files,
                           .distinct = info->unique_bytes,
                           .groups = info->groups,
                           .empty = info->empty};
    t->line[t->level].total = total;
    if (t->combined) {
        struct amount *a = &t->line[0].total;
        if (UINT64_MAX - a->bytes < total.bytes) {
            return cc_fail(t->err, "Logical bytes exceed 64-bit totals");
        }
        a->bytes += total.bytes;
        a->files += total.files;
        a->empty += total.empty;
    }
    if (t->level == t->depth) {
        return 0;
    }
    if (scan_folder(t, "", true)) {
        return -1;
    }
    if (t->line[t->level].count != info->files) {
        return cc_fail(t->err, "File count disagrees with the source inventory");
    }
    return 0;
}

static int measure(struct tree *t, int n, char **args, uint64_t *covered)
{
    size_t size = t->p->count + 1;
    struct cc_group_map *maps = calloc(size, sizeof(*maps));
    bool *include = calloc(size, sizeof(*include));
    char **ids = calloc(size, sizeof(*ids));
    int rc = -1, count = 0;
    if (!maps || !include || !ids) {
        cc_fail(t->err, "Cannot allocate source selection");
        goto done;
    }
    if (choose(t, n, args, include)) {
        goto done;
    }
    if (t->focus >= 0 && !include[t->focus]) {
        cc_fail(t->err, "Folder outside selected sources");
        goto done;
    }
    bool whole = !t->eligible && !t->filter && !*t->dir &&
                 (t->scope == SOURCE || t->scope == SOURCES || t->scope == PROJECT);
    for (size_t i = 0; i < t->p->count; ++i) {
        if (!include[i] || (t->focus >= 0 && i != (size_t)t->focus)) {
            continue;
        }
        struct cc_source *s = t->p->sources + i;
        if (!s->catalog) {
            cc_fail(t->err, "Missing catalog in Disk Usage scope");
            goto done;
        }
        if (t->hits && !t->hits[i]) {
            continue;
        }
        t->id = (int)i;
        if (t->member) {
            if (t->scope == SELECTION ? scan_selection(t) : scan_folder(t, t->dir, false))
                goto done;
            continue;
        }
        t->sequence = 1;
        t->map = maps + count;
        ids[count++] = s->uuid;
        if (t->combined && enter(t, s->uuid, "", 0)) {
            goto done;
        }
        if (whole && !s->info->unverified && (t->level == t->depth || !s->info->dirs)) {
            if (cc_cancelled) {
                cc_fail(t->err, "Disk usage cancelled");
                goto done;
            }
            cc_progress("Disk usage    /    source %d", count);
            if (from_manifest(t, s->info) || (t->combined && leave(t))) {
                goto done;
            }
            continue;
        }
        if (!whole && (t->combined || t->p->n)) {
            t->map->marked = calloc(1 + s->info->groups / 8, 1);
            if (!t->map->marked) {
                cc_fail(t->err, "Cannot allocate scope membership");
                goto done;
            }
        }
        t->seen = calloc(s->info->groups + 1, sizeof(*t->seen));
        if (!t->seen) {
            cc_fail(t->err, "Cannot allocate source group positions");
            goto done;
        }
        if ((t->scope == SELECTION ? scan_selection(t) : scan_folder(t, t->dir, false)) ||
            (t->combined && leave(t))) {
            goto done;
        }
        free(t->seen);
        t->seen = NULL;
    }
    if (count && (t->combined || t->p->n)) {
        if (whole && count == 1 && t->p->n <= 8192) {
            const struct cc_info *info = t->p->sources[t->id].info;
            t->line[0].total.distinct = info->unique_bytes;
            t->line[0].total.groups = info->groups;
            rc = plan_probes(t, covered);
            goto done;
        }
        if (!whole && !t->combined && t->p->n < t->n_groups && t->p->n <= 8192) {
            rc = plan_probes(t, covered);
            goto done;
        }
        if (!whole && t->n_groups <= SPARSE_LIMIT) {
            rc = sparse_union(t, covered);
            goto done;
        }
        struct cc_totals totals;
        if (whole ? cc_scope_totals(t->p, count, ids, &totals, t->err)
                  : cc_scope_maps(t->p, count, ids, maps, &totals, t->err)) {
            goto done;
        }
        t->line[0].total.distinct = totals.bytes;
        t->line[0].total.groups = totals.groups;
        *covered = totals.covered_bytes;
    }
    rc = 0;
done:
    for (int i = 0; i < count; ++i) {
        free(maps[i].marked);
    }
    if (t->hits) {
        for (size_t i = 0; i < t->p->count; ++i) {
            free(t->hits[i]);
        }
        free(t->hits);
    }
    free(t->marks);
    free(t->seen);
    free(ids);
    free(include);
    free(maps);
    return rc;
}

static int emit(const struct tree *t, const struct node *parent, unsigned level)
{
    for (size_t i = 0; i < parent->kept; ++i) {
        const struct node *v = parent->children + i;
        const struct amount *a = &v->total;
        const struct cc_selection *origin = v->origin;
        bool linked = origin && origin->source < t->p->count;
        if (cc_usage_page(t->index)) {
            struct cc_usage_entry row = {
                .level = level, .directory = v->directory, .id = v->id,
                .path = v->path, .prefix = "", .bytes = a->bytes, .files = a->files,
                .distinct = a->distinct, .unverified = a->unverified, .children = v->count,
                .original_id = linked ? t->p->sources[origin->source].uuid : "",
                .original_path = linked ? origin->path : ""
            };
            if (cc_usage_chart_node(t->index, &row, t->err) || emit(t, v, level + 1))
                return -1;
            continue;
        }
        fprintf(cc_output(), "node\t%u\t%s\t%s\t", level, v->directory ? "dir" : "file", v->id);
        escaped(v->path);
        fprintf(cc_output(),
                "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%s\t", a->bytes,
                a->files, a->distinct, a->unverified, v->count,
                linked ? t->p->sources[origin->source].uuid : "");
        escaped(linked ? origin->path : "");
        fputc('\n', cc_output());
        if (emit(t, v, level + 1))
            return -1;
    }
    return 0;
}

/* A grouped projection walks the same bounded scope as the tree. No top-N
 * ranking, per-directory deduplication or presentation nodes are required. */
int cc_usage_walk(struct cc_project *p, int focus, const char *dir, bool eligible, int n,
                  char **args, cc_usage_fn member, void *ctx, cc_resolve_fn resolve,
                  struct cc_error *err)
{
    struct tree t = {.p = p,
                     .focus = focus,
                     .dir = dir,
                     .eligible = eligible,
                     .err = err,
                     .member = member,
                     .context = ctx,
                     .resolve = resolve};
    if (!n || (*dir && !cc_valid_path(dir)))
        return cc_fail(err, "Invalid usage scope");
    while (scopes[t.scope] && strcmp(scopes[t.scope], args[0]))
        ++t.scope;
    if (t.scope == PLAN && n == 1 && focus < 0 && !eligible)
        return scan_plan(&t);
    if (!scopes[t.scope] || t.scope == PLAN || (*dir && focus < 0))
        return cc_fail(err, "Select a source before a folder or choose the entire plan");
    uint64_t unused = 0;
    return measure(&t, n - 1, args + 1, &unused);
}

int cc_usage_tree(struct cc_project *p, int n, char **args, struct cc_error *err)
{
    return cc_usage_tree_resolved(p, n, args, NULL, err);
}

int cc_usage_tree_resolved(struct cc_project *p, int n, char **args, cc_resolve_fn resolve,
                           struct cc_error *err)
{
    static const char *const orders[] = {"bytes",   "files",      "name", "distinct",
                                         "repeats", "unverified", NULL};
    uint64_t depth;
    if (n < 7 || cc_decimal(args[0], &depth) || !depth || depth > LEVELS) {
        return cc_fail(err, "Choose 1 to 5 levels and a Disk Usage scope");
    }
    struct tree t = {.p = p,
                     .err = err,
                     .depth = (unsigned)depth,
                     .dir = args[6],
                     .focus = -1,
                     .resolve = resolve};
    t.reverse = !strncmp(args[1], "reverse-", 8);
    while (orders[t.order] && strcmp(orders[t.order], args[1] + (t.reverse ? 8 : 0))) {
        t.order++;
    }
    while (scopes[t.scope] && strcmp(scopes[t.scope], args[4])) {
        t.scope++;
    }
    t.eligible = !strcmp(args[2], "eligible");
    if (!orders[t.order] || !scopes[t.scope] || (!t.eligible && strcmp(args[2], "all")) ||
        (*t.dir && !cc_valid_path(t.dir))) {
        return cc_fail(err, "Invalid Disk Usage arguments");
    }
    if (strcmp(args[3], "-")) {
        char *end = strchr(args[3], ':');
        if (!end || end == args[3] || end - args[3] > 20 || !strchr(end + 1, ':')) {
            return cc_fail(err, "Invalid page cursor");
        }
        char value[21] = {0};
        memcpy(value, args[3], (size_t)(end - args[3]));
        if (cc_decimal(value, &t.bound)) {
            return cc_fail(err, "Invalid page weight");
        }
        t.after = end + 1;
    }
    if (strcmp(args[5], "-")) {
        t.focus = cc_source_id(p, args[5]);
        if (t.focus < 0) {
            return cc_fail(err, "Unknown source");
        }
    }
    if (t.eligible && cc_check_directory_mask(p, t.focus, err))
        return -1;
    t.combined = t.focus < 0 && t.scope != PLAN;
    if ((t.combined && *t.dir) || (t.scope == PLAN && (n != 7 || t.focus >= 0 || t.eligible))) {
        return cc_fail(err, "Select a source before a folder or choose the entire plan");
    }
    if (cc_active_job && (cc_active_job->index_usage || cc_active_job->native_usage)) {
        t.index = cc_usage_index_new(err);
        if (!t.index)
            return -1;
    }
    struct node *root = t.line;
    root->first = 1;
    uint64_t covered = 0;
    int rc;
    if (t.scope == PLAN) {
        rc = scan_plan(&t);
        covered = root->total.distinct;
    } else {
        rc = measure(&t, n - 7, args + 7, &covered);
    }
    if (!rc && cc_cancelled) {
        rc = cc_fail(err, "Disk usage cancelled");
    }
    if (!rc && t.index)
        rc = cc_usage_index_sort(t.index, t.reverse, err);
    if (!rc && t.index && cc_active_job->native_usage) {
        struct cc_usage_page *page = cc_usage_begin(t.index, CC_USAGE_TREE);
        const struct amount *a = &root->total;
        page->total = (struct cc_usage_entry){.bytes = a->bytes, .files = a->files,
            .distinct = a->distinct, .unverified = a->unverified, .children = root->count};
        page->pending = a->pending;
        page->empty = a->empty;
        page->covered = covered;
        page->groups = a->groups;
        rc = emit(&t, root, 1);
    } else if (!rc) {
        struct amount *a = &root->total;
        fprintf(cc_output(),
                "balance\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t",
                a->bytes, a->files, a->distinct, a->bytes - a->unverified - a->distinct,
                a->unverified, a->pending, a->empty, covered, a->groups, root->count, t.before);
        if (root->kept && t.before + root->kept < root->count) {
            const struct node *v = &root->children[root->kept - 1];
            fprintf(cc_output(), "%" PRIu64 ":%s:", weight(&t, v), v->id);
            escaped(v->path);
        }
        fputc('\n', cc_output());
        emit(&t, root, 1);
        if (ferror(cc_output())) {
            rc = cc_fail(err, "Cannot write usage results");
        }
    }
    if (!rc && t.index)
        cc_active_job->usage_index = t.index;
    else
        cc_usage_index_free(t.index);
    for (unsigned i = 0; i <= t.level; ++i) {
        clear(t.line + i);
    }
    return rc;
}
