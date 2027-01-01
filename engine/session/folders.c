/* Offline comparisons use a catalog-local group number only after matching
 * complete verified keys. A path is relative to the selected folder. */
#include "ccurate/folders.h"
#include "ccurate/scratch.h"
#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#define ABSENT UINT32_MAX

struct node {
    union {
        size_t offset;
        const char *path;
    };
    uint32_t row, group, peer;
    enum cc_kind kind;
    bool unknown, paired;
};

struct tree {
    struct cc_source *source;
    struct node *rows;
    size_t count, capacity, used;
    struct cc_scratch names, nodes;
    uint8_t *selected;
    struct cc_folder_total total;
    uint64_t unknown;
};

struct candidate {
    struct cc_folder_total all, shared;
    uint64_t unknown;
    uint32_t row, parent, last, source;
};

struct pairing {
    uint32_t a, b;
    enum cc_difference state;
};

/* Retain local row numbers and aggregate counts only. Ranking survives a
 * trip into pair details, and each tab retains at most one pair. */
struct cc_folder_index {
    char snapshot[65], *args[4];
    struct cc_folder_total left, right, shared;
    uint64_t unknown;
    size_t count, left_count, right_count, matched;
    struct cc_scratch rows;
};

void cc_folder_page_clear(struct cc_folder_page *page)
{
    if (!page)
        return;
    for (size_t i = 0; i < page->length; ++i) {
        free(page->rows[i].path[0]);
        free(page->rows[i].path[1]);
        page->rows[i] = (struct cc_folder_row){0};
    }
    *page = (struct cc_folder_page){.rows = page->rows, .capacity = page->capacity};
}

void cc_folder_index_clear(struct cc_folder_index *index)
{
    if (!index)
        return;
    for (size_t i = 0; i < 4; ++i)
        free(index->args[i]);
    cc_scratch_clear(&index->rows);
    free(index);
}

static bool reusable(const struct cc_folder_index *index, const struct cc_project *p, char **args,
                     size_t count)
{
    if (!index || !*p->snapshot || strcmp(index->snapshot, p->snapshot))
        return false;
    for (size_t i = 0; i < count; ++i)
        if (strcmp(index->args[i], args[i]))
            return false;
    return true;
}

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
    cc_scratch_clear(&tree->names);
    cc_scratch_clear(&tree->nodes);
    free(tree->selected);
}

static uint64_t exclusions(const struct cc_info *info, const char *path)
{
    uint64_t n = 0;
    for (size_t i = 0; i < info->n_exclude; i++)
        n += !*path || cc_under(path, info->exclude[i]);
    return n;
}

static int add(struct cc_folder_total *count, uint64_t bytes, struct cc_error *err)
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
        if (cap <= tree->count || cap > SIZE_MAX / sizeof(*tree->rows))
            return cc_fail(err, "Too many folder entries");
        struct node *next = cc_scratch_grow(&tree->nodes, cap, sizeof(*next));
        if (!next)
            return cc_fail(err, "Cannot allocate folder entries");
        tree->rows = next;
        tree->capacity = cap;
    }
    const char *path = e->path + prefix;
    size_t bytes = strlen(path) + 1;
    if (bytes > SIZE_MAX - tree->used)
        return cc_fail(err, "Folder names exceed addressable memory");
    if (tree->used + bytes > tree->names.bytes) {
        size_t next = tree->used + tree->used / 2 + 4096;
        if (next < tree->used + bytes)
            next = tree->used + bytes;
        if (!cc_scratch_grow(&tree->names, next, 1))
            return cc_fail(err, "Cannot retain relative paths. Check temporary space");
    }
    memcpy((char *)tree->names.data + tree->used, path, bytes);
    tree->rows[tree->count++] = (struct node){.offset = tree->used,
                                              .kind = e->kind,
                                              .row = e->row,
                                              .group = group,
                                              .peer = ABSENT,
                                              .unknown = unknown(e)};
    tree->used += bytes;
    return 0;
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
    /* The backing store can move until the last name is appended. */
    for (size_t i = 0; i < tree->count; ++i)
        tree->rows[i].path = (const char *)tree->names.data + tree->rows[i].offset;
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

static int rank(struct cc_project *p, struct tree *ref, struct cc_folder_index *index,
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
    struct candidate *list = cc_scratch_table(&index->rows, capacity + 1, sizeof(*list));
    if (!list)
        return cc_fail(err, "Cannot allocate folder ranking");
    int rc = 0;
    size_t n = 0;
    for (size_t i = 0; !rc && i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (s == ref->source)
            continue;
        struct cc_scratch storage = {0};
        uint32_t *owners = cc_scratch_table(&storage, s->info->rows + 1, sizeof(*owners));
        if (!owners)
            rc = cc_fail(err, "Cannot allocate folder membership");
        else
            rc = accumulate(ref, s, i, list + n, owners, err);
        cc_scratch_clear(&storage);
        if (!rc) {
            size_t end = n + s->info->dirs + 1;
            for (size_t j = n; j < end; j++)
                if (list[j].shared.groups)
                    list[n++] = list[j];
        }
    }
    if (!rc) {
        qsort(list, n, sizeof(*list), rank_order);
        index->left = ref->total;
        index->unknown = ref->unknown;
        index->count = n;
    }
    return rc;
}

static int show_rank(const struct cc_project *p, const struct cc_folder_index *index,
                     struct cc_folder_page *page, uint64_t offset, uint64_t limit,
                     struct cc_error *err)
{
    const struct candidate *list = index->rows.data;
    if (!page)
        fprintf(cc_output(), "reference\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%zu\n",
                index->left.groups, index->left.bytes, index->unknown, index->count);
    for (uint64_t i = offset; i < index->count && i - offset < limit; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Folder discovery cancelled");
        const struct candidate *d = list + i;
        struct cc_source *s = p->sources + d->source;
        struct cc_entry e = {0};
        if (d->row != ABSENT && cc_row_meta(s->catalog, d->row, &e, err))
            return -1;
        const char *path = e.path ? e.path : "";
        uint64_t unknown_count = d->unknown + exclusions(s->info, path);
        if (page) {
            struct cc_folder_row *item = page->rows + page->length++;
            *item = (struct cc_folder_row){
                .path = {strdup(path), NULL},
                .candidate = {.all = d->all, .shared = d->shared, .unknown = unknown_count}};
            memcpy(item->candidate.uuid, s->uuid, sizeof(item->candidate.uuid));
            if (!item->path[0]) {
                cc_entry_clear(&e);
                return cc_fail(err, "Cannot retain folder path");
            }
        } else {
            fprintf(cc_output(), "candidate\t%s\t", s->uuid);
            escaped(path);
            fprintf(cc_output(),
                    "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
                    d->shared.groups, d->shared.bytes, d->all.groups, d->all.bytes, unknown_count);
        }
        cc_entry_clear(&e);
    }
    return 0;
}

static bool metadata_changed(const struct cc_entry *a, const struct cc_entry *b)
{
    return a->mode != b->mode || a->uid != b->uid || a->gid != b->gid ||
           a->mtime_ns != b->mtime_ns || a->btime_ns != b->btime_ns ||
           a->meta_flags != b->meta_flags || a->metadata_size != b->metadata_size ||
           (a->metadata_size && memcmp(a->metadata, b->metadata, a->metadata_size));
}

static int read_entry(const struct cc_source *source, const char *root, uint32_t row,
                      struct cc_entry *entry, const char **path, struct cc_error *err)
{
    *path = "";
    if (row == ABSENT)
        return 0;
    if (cc_row(source->catalog, row, entry, err))
        return -1;
    if (*root && (!cc_under(root, entry->path) || !strcmp(root, entry->path)))
        return cc_fail(err, "Invalid subtree range");
    *path = entry->path + strlen(root) + !!*root;
    return 0;
}

static int show_pair(const struct cc_folder_index *index, struct cc_folder_page *page,
                     struct cc_source *left, struct cc_source *right, uint64_t offset,
                     uint64_t limit, struct cc_error *err)
{
    if (!page)
        fprintf(cc_output(),
                "summary\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                "\t%zu\t%zu\t%zu\t%" PRIu64 "\t%zu\n",
                index->left.groups, index->right.groups, index->shared.groups, index->left.bytes,
                index->right.bytes, index->shared.bytes, index->left_count, index->right_count,
                index->matched, index->unknown, index->count);
    const struct pairing *rows = index->rows.data;
    for (uint64_t i = offset; i < index->count && i - offset < limit; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Folder comparison cancelled");
        const struct pairing *r = rows + i;
        struct cc_entry x = {0}, y = {0};
        const char *a, *b;
        int rc = 0;
        if (read_entry(left, index->args[1], r->a, &x, &a, err) ||
            read_entry(right, index->args[3], r->b, &y, &b, err))
            rc = -1;
        else if (x.kind == CC_FILE &&
                 (r->state == CC_FOLDER_SAME || r->state == CC_FOLDER_RENAMED) &&
                 cc_key_cmp(&x.key, &y.key))
            rc = cc_fail(err, "Inconsistent SHA-512 comparison");
        else if (page) {
            struct cc_folder_row *item = page->rows + page->length++;
            *item = (struct cc_folder_row){.path = {strdup(a), strdup(b)},
                                           .pair = {.bytes = {x.key.size, y.key.size},
                                                    .modified = {x.mtime_ns, y.mtime_ns},
                                                    .state = r->state,
                                                    .metadata_changed = r->a != ABSENT &&
                                                                        r->b != ABSENT &&
                                                                        metadata_changed(&x, &y)}};
            if (!item->path[0] || !item->path[1])
                rc = cc_fail(err, "Cannot retain comparison paths");
        } else {
            fprintf(cc_output(), "difference\t%s\t", cc_difference_name(r->state));
            escaped(a);
            fputc('\t', cc_output());
            escaped(b);
            fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRId64 "\t%" PRId64 "\t%d\n",
                    x.key.size, y.key.size, x.mtime_ns, y.mtime_ns,
                    r->a != ABSENT && r->b != ABSENT && metadata_changed(&x, &y));
        }
        cc_entry_clear(&x);
        cc_entry_clear(&y);
        if (rc)
            return -1;
    }
    return 0;
}

/* Match exact paths before pairing any remaining names by content.
 * Equal names with different bytes remain visible conflicts, even if a
 * verified copy of one side also appears elsewhere in the other folder. */
static enum cc_difference classify(const struct node *a, const struct node *b, const uint32_t *map)
{
    if ((a && a->unknown) || (b && b->unknown))
        return CC_FOLDER_UNKNOWN;
    if (!a)
        return CC_FOLDER_EXTRA;
    if (!b)
        return CC_FOLDER_MISSING;
    if (strcmp(a->path, b->path))
        return CC_FOLDER_RENAMED;
    if (a->kind != b->kind || (a->group == ABSENT) != (b->group == ABSENT))
        return CC_FOLDER_CONFLICT;
    return a->group == ABSENT || map[b->group] == a->group ? CC_FOLDER_SAME : CC_FOLDER_CONFLICT;
}

static int differences(struct tree *left, struct tree *right, uint32_t *map, uint32_t *head,
                       struct cc_folder_index *index, struct cc_error *err)
{
    struct cursor cursor = {.reference = left};
    struct cc_folder_total shared = {0};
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
            matched += classify(a, b, map) == CC_FOLDER_SAME;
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
    index->left = left->total;
    index->right = right->total;
    index->shared = shared;
    index->unknown = left->unknown + right->unknown;
    index->left_count = left->count;
    index->right_count = right->count;
    index->matched = matched;
    if (right->count > SIZE_MAX - left->count)
        return cc_fail(err, "Too many folder entries");
    size_t count = left->count + right->count - pairs;
    struct pairing *rows = cc_scratch_grow(&index->rows, count, sizeof(*rows));
    if (count && !rows)
        return cc_fail(err, "Cannot store comparison. Check temporary space");
    for (size_t i = 0; i < left->count + right->count; i++) {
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
        rows[index->count++] =
            (struct pairing){a ? a->row : ABSENT, b ? b->row : ABSENT, classify(a, b, map)};
    }
    return 0;
}

static int build(struct cc_project *p, struct cc_folder_index *index, bool detail, char **args,
                 int a, int b, struct cc_error *err)
{
    struct tree left = {0}, right = {0};
    int rc = read_tree(&left, &p->sources[a], args[1], detail, err);
    if (!detail && !rc)
        rc = rank(p, &left, index, err);
    if (detail && !rc) {
        rc = read_tree(&right, &p->sources[b], args[3], true, err);
        if (!rc) {
            struct cc_scratch translation = {0}, chains = {0};
            uint32_t *map =
                cc_scratch_table(&translation, right.source->info->groups + 1, sizeof(*map));
            uint32_t *head =
                cc_scratch_table(&chains, left.source->info->groups + 1, sizeof(*head));
            rc = !map || !head ? cc_fail(err, "Cannot allocate group translation")
                               : differences(&left, &right, map, head, index, err);
            cc_scratch_clear(&translation);
            cc_scratch_clear(&chains);
        }
    }
    clear_tree(&left);
    clear_tree(&right);
    return rc;
}

int cc_folders(struct cc_project *p, bool detail, char **args, uint64_t offset, uint64_t limit,
               struct cc_error *err)
{
    int a = cc_source_id(p, args[0]), b = detail ? cc_source_id(p, args[2]) : -1;
    if (a < 0 || (detail && b < 0))
        return cc_fail(err, "Choose an indexed source");
    if (cc_cancelled)
        return cc_fail(err, "Folder comparison cancelled");
    struct cc_directory_cache *cache =
        cc_active_job && !p->missing && *p->snapshot ? cc_active_job->directory : NULL;
    struct cc_folder_index **slot = cache ? (detail ? &cache->comparison : &cache->ranking) : NULL;
    size_t count = detail ? 4 : 2;
    struct cc_folder_index *index = slot ? *slot : NULL;
    if (reusable(index, p, args, count)) {
        ++cache->hits;
    } else {
        if (slot) {
            cc_folder_index_clear(*slot);
            *slot = NULL;
        }
        index = calloc(1, sizeof(*index));
        if (!index)
            return cc_fail(err, "Cannot allocate folder comparison");
        memcpy(index->snapshot, p->snapshot, sizeof(index->snapshot));
        for (size_t i = 0; i < count; ++i) {
            index->args[i] = strdup(args[i]);
            if (!index->args[i]) {
                cc_folder_index_clear(index);
                return cc_fail(err, "Cannot retain comparison scope");
            }
        }
        if (build(p, index, detail, args, a, b, err)) {
            cc_folder_index_clear(index);
            return -1;
        }
        if (slot) {
            *slot = index;
            ++cache->builds;
        }
    }
    struct cc_folder_page *page = cc_active_job ? cc_active_job->folders : NULL;
    int rc = 0;
    if (page) {
        size_t available = offset < index->count ? index->count - offset : 0;
        if (limit && available &&
            (!page->rows || (available > page->capacity && limit > page->capacity)))
            rc = cc_fail(err, "Folder results exceed the supplied page");
        page->detail = detail;
        page->total = index->count;
        page->left = index->left;
        page->right = index->right;
        page->shared = index->shared;
        page->unknown = index->unknown;
        page->left_count = index->left_count;
        page->right_count = index->right_count;
        page->matched = index->matched;
    }
    if (!rc)
        rc = detail ? show_pair(index, page, p->sources + a, p->sources + b, offset, limit, err)
                    : show_rank(p, index, page, offset, limit, err);
    if (!rc && page)
        page->ready = true;
    if (!slot)
        cc_folder_index_clear(index);
    return rc;
}
