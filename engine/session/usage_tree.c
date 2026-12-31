/* A bounded tree over a complete scope. Directory totals are computed before
 * ranking. Hidden siblings contribute to every total and remain reachable by
 * cursor. A group can occur in two branches but counts once in their parent. */
#include "internal.h"
#include "search.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum { LEVELS = 5 };
enum order { BY_BYTES, BY_FILES, BY_NAME, BY_DISTINCT, BY_REPEATS };
enum scope { SOURCE, PROJECT, PLAN, SOURCES, SELECTION, SEARCH };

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
};

struct tree {
    struct cc_project *p;
    struct cc_error *err;
    struct node line[LEVELS + 1];
    struct mark *marks;
    size_t n_marks;
    uint8_t **hits;
    struct cc_group_map *map;
    uint32_t *seen, sequence;
    uint64_t scanned, before, bound;
    const char *after, *dir;
    unsigned depth, level;
    int id, focus;
    enum order order;
    enum scope scope;
    bool eligible, combined;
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
        return x > y;
    }
    int order = strcmp(a->id, b->id);
    return order ? order < 0 : strcmp(a->path, b->path) < 0;
}

/* The cursor holds the last weight and the raw source/path tie break.
 * No cursor path is used to open a file or change the selection. */
static bool behind(const struct tree *t, const struct node *node)
{
    uint64_t w = weight(t, node);
    if (w != t->bound) {
        return w < t->bound;
    }
    size_t n = strlen(node->id);
    int order = strncmp(node->id, t->after, n);
    return order ? order > 0 : t->after[n] == ':' && strcmp(node->path, t->after + n + 1) > 0;
}

static int retain(struct tree *t, struct node *child)
{
    static const size_t widths[LEVELS] = {32, 5, 3, 2, 2};
    struct node *parent = t->line + t->level;
    size_t limit = widths[t->level];
    parent->count++;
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
    v->path = strndup(path, n);
    v->directory = true;
    v->first = t->sequence;
    if (!v->path) {
        return cc_fail(t->err, "Cannot retain a folder path");
    }
    return 0;
}

static int leave(struct tree *t)
{
    struct node *v = t->line + t->level--;
    bool filtered = t->scope == SELECTION || t->scope == SEARCH;
    int rc = filtered && !v->total.files ? 0 : retain(t, v);
    clear(v);
    return rc;
}

static int mark_order(const void *x, const void *y)
{
    const struct mark *a = x, *b = y;
    return a->id == b->id ? cc_path_order(a->path, b->path) : a->id < b->id ? -1 : 1;
}

static bool marked(const struct tree *t, const char *path)
{
    struct mark key = {t->id, path};
    size_t lo = 0, hi = t->n_marks;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (mark_order(&t->marks[mid], &key) <= 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo && t->marks[lo - 1].id == t->id && cc_under(t->marks[lo - 1].path, path);
}

static int hits(void *ctx, size_t source, const struct cc_entry *row, uint64_t paths,
                size_t sources, bool covered, struct cc_error *err)
{
    struct tree *t = ctx;
    (void)paths;
    (void)sources;
    (void)covered;
    if (row->kind != CC_FILE || (t->focus >= 0 && (size_t)t->focus != source)) {
        return 0;
    }
    if (!t->hits[source]) {
        t->hits[source] = calloc((t->p->sources[source].info->rows + 7) / 8, 1);
        if (!t->hits[source]) {
            return cc_fail(err, "Cannot allocate search membership");
        }
    }
    t->hits[source][row->row / 8] |= 1u << (row->row % 8);
    return 0;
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
        if (t->scope == SELECTION && !marked(t, e->path)) {
            return 0;
        }
        if (t->hits && !(t->hits[t->id][e->row / 8] & (1u << (e->row % 8)))) {
            return 0;
        }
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

struct frame {
    uint64_t next, end;
    bool visible;
};

static int scan_source(struct tree *t)
{
    struct cc_source *s = t->p->sources + t->id;
    size_t cap = 32, n = 1;
    struct frame *stack = calloc(cap, sizeof(*stack));
    if (!stack) {
        return cc_fail(t->err, "Cannot allocate folder stack");
    }
    uint64_t count;
    int rc = cc_children(s->catalog, t->dir, &stack[0].next, &count, t->err);
    if (rc) {
        free(stack);
        return cc_fail(t->err, "Selected folder is unavailable");
    }
    stack[0].end = stack[0].next + count;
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
        rc = cc_row_meta(s->catalog, f->next++, &e, t->err);
        if (rc) {
            break;
        }
        if (t->eligible && cc_rejected(t->p, t->id, e.path)) {
            cc_entry_clear(&e);
            continue;
        }
        if (e.kind == CC_FILE) {
            rc = account(t, &e, NULL);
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
            cc_progress("Measuring virtual output    /    %zu of %zu", i, t->p->n);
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
            if (account(t, &e, a)) {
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
        t->marks[i / 2] = (struct mark){id, args[i + 1]};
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
    if (t->scope == SEARCH && n == 1) {
        t->hits = calloc(t->p->count + 1, sizeof(*t->hits));
        if (!t->hits) {
            return cc_fail(t->err, "Cannot allocate search results");
        }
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
    if (!n && (t->scope == PROJECT || (t->scope == SOURCE && t->focus >= 0))) {
        for (size_t i = 0; i < t->p->count; ++i) {
            include[i] = true;
        }
        return 0;
    }
    return cc_fail(t->err, "Invalid scope arguments");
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
        t->sequence = 1;
        t->map = maps + count;
        ids[count++] = s->uuid;
        if (t->combined && enter(t, s->uuid, "", 0)) {
            goto done;
        }
        if (t->combined || t->p->n) {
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
        if (scan_source(t) || (t->combined && leave(t))) {
            goto done;
        }
        free(t->seen);
        t->seen = NULL;
    }
    if (count && (t->combined || t->p->n)) {
        struct cc_totals totals;
        if (cc_scope_maps(t->p, count, ids, maps, &totals, t->err)) {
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

static void emit(const struct tree *t, const struct node *parent, unsigned level)
{
    for (size_t i = 0; i < parent->kept; ++i) {
        const struct node *v = parent->children + i;
        const struct amount *a = &v->total;
        const struct cc_selection *origin = v->origin;
        bool linked = origin && origin->source < t->p->count;
        fprintf(cc_output(), "node\t%u\t%s\t%s\t", level, v->directory ? "dir" : "file", v->id);
        escaped(v->path);
        fprintf(cc_output(),
                "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%s\t", a->bytes,
                a->files, a->distinct, a->unverified, v->count,
                linked ? t->p->sources[origin->source].uuid : "");
        escaped(linked ? origin->path : "");
        fputc('\n', cc_output());
        emit(t, v, level + 1);
    }
}

int cc_usage_tree(struct cc_project *p, int n, char **args, struct cc_error *err)
{
    static const char *const orders[] = {"bytes", "files", "name", "distinct", "repeats", NULL};
    static const char *const scopes[] = {"source",    "project", "plan", "sources",
                                         "selection", "search",  NULL};
    uint64_t depth;
    if (n < 7 || cc_decimal(args[0], &depth) || !depth || depth > LEVELS) {
        return cc_fail(err, "Choose 1 to 5 levels and a Disk Usage scope");
    }
    struct tree t = {.p = p, .err = err, .depth = (unsigned)depth, .dir = args[6], .focus = -1};
    while (orders[t.order] && strcmp(orders[t.order], args[1])) {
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
    t.combined = t.focus < 0 && t.scope != PLAN;
    if ((t.combined && *t.dir) || (t.scope == PLAN && (n != 7 || t.focus >= 0 || t.eligible))) {
        return cc_fail(err, "Select a source before a folder or choose the entire plan");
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
    if (!rc) {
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
    for (unsigned i = 0; i <= t.level; ++i) {
        clear(t.line + i);
    }
    return rc;
}
