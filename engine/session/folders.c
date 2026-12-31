/* Offline comparisons use a catalog-local group number only after matching
 * complete verified keys. A path is relative to the selected folder. */
#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#define ABSENT UINT32_MAX

struct counts {
    uint64_t groups, bytes;
};

struct node {
    char *path;
    uint32_t row, group, peer;
    enum cc_kind kind;
    bool unknown, paired;
};

struct tree {
    struct cc_source *source;
    struct node *rows;
    size_t count, capacity;
    uint8_t *selected;
    struct counts total;
    uint64_t unknown;
};

struct candidate {
    struct counts all, shared;
    uint64_t unknown;
    uint32_t row, parent, last, source;
};

struct cursor {
    struct tree *reference;
    uint64_t next;
    struct cc_group current;
    bool valid;
};

static int compare_name(const void *x, const void *y)
{
    const struct node *a = x, *b = y;
    return strcmp(a->path, b->path);
}

static int rank_order(const void *x, const void *y)
{
    const struct candidate *a = x, *b = y;
    if (a->shared.bytes != b->shared.bytes)
        return a->shared.bytes > b->shared.bytes ? -1 : 1;
    if (a->shared.groups != b->shared.groups)
        return a->shared.groups > b->shared.groups ? -1 : 1;
    if (a->all.bytes != b->all.bytes)
        return a->all.bytes < b->all.bytes ? -1 : 1;
    if (a->all.groups != b->all.groups)
        return a->all.groups < b->all.groups ? -1 : 1;
    if (a->source != b->source)
        return a->source < b->source ? -1 : 1;
    return (a->row > b->row) - (a->row < b->row);
}

static void clear_tree(struct tree *tree)
{
    for (size_t i = 0; i < tree->count; i++)
        free(tree->rows[i].path);
    free(tree->rows);
    free(tree->selected);
}

static uint64_t exclusions(const struct cc_info *info, const char *path)
{
    uint64_t n = 0;
    for (size_t i = 0; i < info->n_exclude; i++)
        n += !*path || cc_under(path, info->exclude[i]);
    return n;
}

static int add(struct counts *count, uint64_t bytes, struct cc_error *err)
{
    if (bytes > UINT64_MAX - count->bytes)
        return cc_fail(err, "Folder size exceeds 64-bit totals");
    count->groups++;
    count->bytes += bytes;
    return 0;
}

static bool unknown(const struct cc_entry *e)
{
    return e->kind != CC_DIR && (e->kind != CC_FILE || !e->verified);
}

static int retain(struct tree *tree, const struct cc_entry *e, uint32_t group, size_t prefix,
                  struct cc_error *err)
{
    if (tree->capacity == tree->count) {
        size_t cap = tree->capacity ? 2 * tree->capacity : 128;
        if (cap > SIZE_MAX / sizeof(*tree->rows))
            return cc_fail(err, "Too many folder entries");
        struct node *next = realloc(tree->rows, cap * sizeof(*next));
        if (!next)
            return cc_fail(err, "Cannot allocate folder entries");
        tree->rows = next;
        tree->capacity = cap;
    }
    struct node *node = tree->rows + tree->count++;
    *node = (struct node){.path = strdup(e->path + prefix),
                          .kind = e->kind,
                          .row = e->row,
                          .group = group,
                          .peer = ABSENT,
                          .unknown = unknown(e)};
    return node->path ? 0 : cc_fail(err, "Cannot retain relative path");
}

/* Discovery retains only a membership bitmap for the reference. Pair
 * details retain the selected path subjects but read metadata by page. */
static int read_tree(struct tree *tree, struct cc_source *s, const char *root, bool detail,
                     struct cc_error *err)
{
    uint64_t first, count;
    if (!s->info || !s->catalog)
        return cc_fail(err, "Locate the selected source catalog");
    if ((*root && !cc_valid_path(root)) || cc_children(s->catalog, root, &first, &count, err))
        return cc_fail(err, "Select a valid catalog folder");
    tree->source = s;
    tree->unknown = exclusions(s->info, root);
    tree->selected = calloc((s->info->groups + 7) / 8 + 1, 1);
    if (!tree->selected)
        return cc_fail(err, "Cannot allocate folder membership");
    size_t prefix = strlen(root) + !!*root;
    /* A breadth-first catalog keeps the selected descendants at each
     * depth in one contiguous interval. Never visit unrelated subtrees. */
    if (!*root)
        count = s->info->rows;
    uint64_t next_first = 0, next_count = 0;
    while (count) {
        uint64_t row = first++;
        count--;
        struct cc_entry e = {0};
        if (cc_cancelled)
            return cc_fail(err, "Folder comparison cancelled");
        if (cc_row_meta(s->catalog, row, &e, err))
            return -1;
        int rc = 0;
        if (*root && (!cc_under(root, e.path) || !strcmp(root, e.path))) {
            cc_entry_clear(&e);
            return cc_fail(err, "Invalid subtree range");
        }
        if (*root && e.kind == CC_DIR) {
            uint64_t start, size;
            if (cc_children(s->catalog, e.path, &start, &size, err) ||
                (size && next_count && start != next_first + next_count)) {
                cc_entry_clear(&e);
                return cc_fail(err, "Inconsistent folder ranges");
            }
            if (!next_count)
                next_first = start;
            next_count += size;
        }
        if (!count) {
            first = next_first;
            count = next_count;
            next_count = 0;
        }
        uint32_t group = ABSENT;
        if (e.verified && e.key.size) {
            if (cc_group_ref(s->catalog, row, &group, err) || group >= s->info->groups)
                rc = cc_fail(err, "Invalid folder group reference");
            else {
                uint8_t bit = 1u << (group & 7);
                if (!(tree->selected[group / 8] & bit)) {
                    tree->selected[group / 8] |= bit;
                    rc = add(&tree->total, e.key.size, err);
                }
            }
        }
        tree->unknown += unknown(&e);
        if (!rc && detail)
            rc = retain(tree, &e, group, prefix, err);
        cc_entry_clear(&e);
        if (rc)
            return -1;
    }
    if (tree->count > 1)
        qsort(tree->rows, tree->count, sizeof(*tree->rows), compare_name);
    return 0;
}

static bool selected(const struct tree *tree, uint64_t i)
{
    return tree->selected[i / 8] & (1u << (i & 7));
}

/* Advance once for a sorted sequence of candidate keys. Return the matching
 * reference ordinal, if any. Neither matching row numbers nor digest prefixes
 * ever establish content identity between catalogs. */
static int lookup(struct cursor *cursor, const struct cc_key *key, uint32_t *id,
                  struct cc_error *err)
{
    const struct tree *ref = cursor->reference;
    while (!cursor->valid || cc_key_cmp(&cursor->current.key, key) < 0) {
        while (cursor->next < ref->source->info->groups && !selected(ref, cursor->next))
            cursor->next++;
        if (cursor->next == ref->source->info->groups) {
            *id = ABSENT;
            return 0;
        }
        if (cc_group(ref->source->catalog, cursor->next++, &cursor->current, err))
            return -1;
        cursor->valid = true;
    }
    *id = cc_key_cmp(&cursor->current.key, key) ? ABSENT : (uint32_t)(cursor->next - 1);
    return 0;
}

/* One compact directory owner per row. Child ranges always follow their
 * parent. Stream digest postings once, counting a given key only once at
 * each ancestor even when a folder contains millions of aliases. */
static int accumulate(struct tree *ref, struct cc_source *s, uint32_t source,
                      struct candidate *dirs, uint32_t *owners, struct cc_error *err)
{
    dirs[0] = (struct candidate){.source = source, .row = ABSENT, .parent = ABSENT, .last = ABSENT};
    size_t n = 1;
    for (uint64_t row = 0; row < s->info->rows; row++) {
        if (cc_cancelled)
            return cc_fail(err, "Folder discovery cancelled");
        struct cc_entry e = {0};
        if (cc_row_meta(s->catalog, row, &e, err))
            return -1;
        if (e.kind == CC_DIR) {
            uint64_t first, count;
            if (n > s->info->dirs || cc_children(s->catalog, e.path, &first, &count, err)) {
                cc_entry_clear(&e);
                return cc_fail(err, "Invalid child range during folder comparison");
            }
            dirs[n] = (struct candidate){
                .source = source, .row = row, .parent = owners[row], .last = ABSENT};
            for (uint64_t i = 0; i < count; i++)
                owners[first + i] = n;
            n++;
        } else if (unknown(&e))
            dirs[owners[row]].unknown++;
        cc_entry_clear(&e);
    }
    if (n != s->info->dirs + 1)
        return cc_fail(err, "Inconsistent folder count");
    for (size_t i = n - 1; i; i--)
        dirs[dirs[i].parent].unknown += dirs[i].unknown;
    struct cursor cursor = {.reference = ref};
    for (uint64_t i = 0; i < s->info->groups; i++) {
        uint32_t id;
        struct cc_group g;
        if (cc_group(s->catalog, i, &g, err) || lookup(&cursor, &g.key, &id, err))
            return -1;
        for (uint64_t j = 0; j < g.count; j++) {
            uint64_t row;
            if (cc_cancelled)
                return cc_fail(err, "Folder discovery cancelled");
            if (cc_occurrence(s->catalog, &g, j, &row, err) || row >= s->info->rows)
                return cc_fail(err, "Inconsistent folder posting");
            for (uint32_t k = owners[row]; k != ABSENT && dirs[k].last != i; k = dirs[k].parent) {
                dirs[k].last = i;
                if (add(&dirs[k].all, g.key.size, err) ||
                    (id != ABSENT && add(&dirs[k].shared, g.key.size, err)))
                    return -1;
            }
        }
    }
    return 0;
}

static int rank(struct cc_project *p, struct tree *ref, uint64_t offset, uint64_t limit,
                struct cc_error *err)
{
    if (p->missing)
        return cc_fail(err, "Locate missing catalogs before ranking folders");
    size_t capacity = 0;
    for (size_t i = 0; i < p->count; i++) {
        if (p->sources + i == ref->source)
            continue;
        if (p->sources[i].info->dirs >= SIZE_MAX / sizeof(struct candidate) - capacity)
            return cc_fail(err, "Too many candidate folders");
        capacity += p->sources[i].info->dirs + 1;
    }
    struct candidate *list = calloc(capacity + 1, sizeof(*list));
    if (!list)
        return cc_fail(err, "Cannot allocate folder ranking");
    int rc = 0;
    size_t n = 0;
    for (size_t i = 0; !rc && i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (s == ref->source)
            continue;
        uint32_t *owners = calloc(s->info->rows + 1, sizeof(*owners));
        if (!owners)
            rc = cc_fail(err, "Cannot allocate folder membership");
        else
            rc = accumulate(ref, s, i, list + n, owners, err);
        free(owners);
        if (!rc) {
            size_t end = n + s->info->dirs + 1;
            for (size_t j = n; j < end; j++)
                if (list[j].shared.groups)
                    list[n++] = list[j];
        }
    }
    if (!rc) {
        qsort(list, n, sizeof(*list), rank_order);
        fprintf(cc_output(), "reference\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%zu\n",
                ref->total.groups, ref->total.bytes, ref->unknown, n);
        for (uint64_t i = offset; i < n && i - offset < limit; i++) {
            struct candidate *d = list + i;
            struct cc_source *s = p->sources + d->source;
            struct cc_entry e = {0};
            if (d->row != ABSENT && cc_row_meta(s->catalog, d->row, &e, err)) {
                rc = -1;
                break;
            }
            const char *path = e.path ? e.path : "";
            fprintf(cc_output(), "candidate\t%s\t", s->uuid);
            escaped(path);
            fprintf(cc_output(),
                    "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
                    d->shared.groups, d->shared.bytes, d->all.groups, d->all.bytes,
                    d->unknown + exclusions(s->info, path));
            cc_entry_clear(&e);
        }
    }
    free(list);
    return rc;
}

static bool metadata_changed(const struct cc_entry *a, const struct cc_entry *b)
{
    return a->mode != b->mode || a->uid != b->uid || a->gid != b->gid ||
           a->mtime_ns != b->mtime_ns || a->btime_ns != b->btime_ns ||
           a->meta_flags != b->meta_flags || a->metadata_size != b->metadata_size ||
           (a->metadata_size && memcmp(a->metadata, b->metadata, a->metadata_size));
}

static int emit(const struct tree *left, const struct node *a, const struct tree *right,
                const struct node *b, const char *state, struct cc_error *err)
{
    struct cc_entry x = {0}, y = {0};
    int rc = 0;
    if ((a && cc_row(left->source->catalog, a->row, &x, err)) ||
        (b && cc_row(right->source->catalog, b->row, &y, err)))
        rc = cc_fail(err, "Cannot read comparison entries");
    else if (a && b && x.kind == CC_FILE && (!strcmp(state, "same") || !strcmp(state, "renamed")) &&
             cc_key_cmp(&x.key, &y.key))
        rc = cc_fail(err, "Inconsistent SHA-512 comparison");
    else {
        fprintf(cc_output(), "difference\t%s\t", state);
        escaped(a ? a->path : "");
        fputc('\t', cc_output());
        escaped(b ? b->path : "");
        fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRId64 "\t%" PRId64 "\t%d\n",
                x.key.size, y.key.size, x.mtime_ns, y.mtime_ns, a && b && metadata_changed(&x, &y));
    }
    cc_entry_clear(&x);
    cc_entry_clear(&y);
    return rc;
}

/* Match exact paths before pairing any remaining names by content.
 * Equal names with different bytes remain visible conflicts, even if a
 * verified copy of one side also appears elsewhere in the other folder. */
static const char *classify(const struct node *a, const struct node *b, const uint32_t *map)
{
    if ((a && a->unknown) || (b && b->unknown))
        return "unknown";
    if (!a)
        return "extra";
    if (!b)
        return "missing";
    if (strcmp(a->path, b->path))
        return "renamed";
    if (a->kind != b->kind || (a->group == ABSENT) != (b->group == ABSENT))
        return "conflict";
    return a->group == ABSENT || map[b->group] == a->group ? "same" : "conflict";
}

static int differences(struct tree *left, struct tree *right, uint32_t *map, uint32_t *head,
                       uint64_t offset, uint64_t limit, struct cc_error *err)
{
    struct cursor cursor = {.reference = left};
    struct counts shared = {0};
    for (uint64_t i = 0; i < right->source->info->groups; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Folder comparison cancelled");
        if (!selected(right, i))
            continue;
        struct cc_group g;
        if (cc_group(right->source->catalog, i, &g, err) || lookup(&cursor, &g.key, map + i, err) ||
            (map[i] != ABSENT && add(&shared, g.key.size, err)))
            return -1;
    }
    size_t pairs = 0, matched = 0;
    for (size_t i = 0, j = 0; i < left->count && j < right->count;) {
        struct node *a = left->rows + i, *b = right->rows + j;
        int cmp = compare_name(a, b);
        if (!cmp) {
            a->peer = j;
            b->paired = true;
            pairs++;
            matched += !strcmp(classify(a, b, map), "same");
        }
        i += cmp <= 0;
        j += cmp >= 0;
    }
    /* One-based chains keep repeated aliases deterministic without
     * expanding a many-to-many cross product. Empty files have no group. */
    for (size_t j = right->count; j; j--) {
        struct node *b = right->rows + j - 1;
        if (b->paired || b->group == ABSENT || map[b->group] == ABSENT)
            continue;
        uint32_t id = map[b->group];
        b->peer = head[id];
        head[id] = j;
    }
    for (size_t i = 0; i < left->count; i++) {
        struct node *a = left->rows + i;
        if (a->peer != ABSENT || a->group == ABSENT || !head[a->group])
            continue;
        a->peer = head[a->group] - 1;
        struct node *b = right->rows + a->peer;
        head[a->group] = b->peer;
        b->paired = true;
        pairs++;
    }
    fprintf(cc_output(),
            "summary\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
            "\t%zu\t%zu\t%zu\t%" PRIu64 "\t%zu\n",
            left->total.groups, right->total.groups, shared.groups, left->total.bytes,
            right->total.bytes, shared.bytes, left->count, right->count, matched,
            left->unknown + right->unknown, left->count + right->count - pairs);
    for (size_t i = 0; i < left->count + right->count && limit; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Folder comparison cancelled");
        const struct node *a = NULL, *b = NULL;
        if (i < left->count) {
            a = left->rows + i;
            if (a->peer != ABSENT)
                b = right->rows + a->peer;
        } else {
            b = right->rows + i - left->count;
            if (b->paired)
                continue;
        }
        if (offset) {
            offset--;
            continue;
        }
        if (emit(left, a, right, b, classify(a, b, map), err))
            return -1;
        limit--;
    }
    return 0;
}

int cc_folders(struct cc_project *p, bool detail, char **args, uint64_t offset, uint64_t limit,
               struct cc_error *err)
{
    int a = cc_source_id(p, args[0]), b = detail ? cc_source_id(p, args[2]) : -1;
    if (a < 0 || (detail && b < 0))
        return cc_fail(err, "Choose an indexed source");
    struct tree left = {0}, right = {0};
    int rc = read_tree(&left, &p->sources[a], args[1], detail, err);
    if (!detail && !rc)
        rc = rank(p, &left, offset, limit, err);
    if (detail && !rc) {
        rc = read_tree(&right, &p->sources[b], args[3], true, err);
        if (!rc) {
            uint32_t *map = calloc(right.source->info->groups + 1, sizeof(*map));
            uint32_t *head = calloc(left.source->info->groups + 1, sizeof(*head));
            rc = !map || !head ? cc_fail(err, "Cannot allocate group translation")
                               : differences(&left, &right, map, head, offset, limit, err);
            free(map);
            free(head);
        }
    }
    clear_tree(&left);
    clear_tree(&right);
    return rc;
}
