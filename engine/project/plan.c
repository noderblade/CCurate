#include "approval.h"
#include "job.h"
#include "ccurate/binding.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int cc_source_id(struct cc_project *p, const char *uuid)
{
    for (size_t i = 0; i < p->count; i++)
        if (!strcmp(p->sources[i].uuid, uuid))
            return (int)i;
    return -1;
}

int cc_open_sources(struct cc_project *p, struct cc_error *err)
{
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        if (access(s->file, F_OK)) {
            p->missing = true;
            continue;
        }
        if (cc_catalog_open(s->file, &s->catalog, err))
            return -1;
        s->info = cc_catalog_info(s->catalog);
        if (strcmp(s->uuid, s->info->uuid))
            return cc_fail(err, "Unexpected source at %s", s->file);
        if (strcmp(s->token, s->info->token))
            p->stale = true;
        cc_check_binding(s);
        /* Ambiguous saved bindings need a fresh explicit selection. */
        if (s->online)
            for (size_t j = 0; j < i; j++)
                if (!strcmp(p->sources[j].binding, s->binding)) {
                    p->sources[j].online = false;
                    s->online = false;
                }
    }
    if (p->missing)
        p->approved = false;
    if (cc_reconcile_approval(p, err))
        return -1;
    /* Bind review to this revision, publication set and observed mounts.
     * Layout edits alone keep the revision. Hints stay local to this job. */
    const size_t stride = 37 + sizeof(struct cc_root_hint);
    if (p->count > (SIZE_MAX - 37) / stride)
        return cc_fail(err, "Too many sources");
    size_t length = 37 + p->count * stride;
    char *tokens = calloc(1, length);
    if (!tokens)
        return cc_fail(err, "Cannot verify project snapshot");
    memcpy(tokens, p->revision, 37);
    for (size_t i = 0; i < p->count; i++) {
        const struct cc_source *s = &p->sources[i];
        if (!s->info)
            continue;
        char *slot = tokens + 37 + i * stride;
        memcpy(slot, s->info->token, 37);
        memcpy(slot + 37, &s->observed, sizeof(s->observed));
    }
    uint8_t digest[32];
    int rc = cc_sha256(tokens, length, digest);
    free(tokens);
    if (rc)
        return cc_fail(err, "Cannot verify project snapshot");
    cc_hex(digest, 32, p->snapshot);
    return 0;
}

/* Index values are one-based offsets valid only during this load. Probe by the
 * digest prefix, verify every candidate against the entire approved key. */
static size_t slot_for(struct cc_project *p, const struct cc_key *key)
{
    size_t i;
    memcpy(&i, key->sha512, sizeof(i));
    i &= p->slots - 1;
    while (p->index[i]) {
        const struct cc_selection *a = &p->items[p->index[i] - 1];
        if (a->kind == CC_FILE && a->key.size && !cc_key_cmp(key, &a->key))
            break;
        i = (i + 1) & (p->slots - 1);
    }
    return i;
}

/* Directories and empty files have path coverage only. FNV routing is local
 * to this table. Always compare the full source, type, path and length. */
static size_t path_slot(struct cc_project *p, size_t source, uint32_t kind, const char *path,
                        uint64_t size)
{
    size_t i = 14695981039346656037ull ^ source;
    for (const unsigned char *s = (const unsigned char *)path; *s; ++s)
        i = (i ^ *s) * 1099511628211ull;
    i &= p->slots - 1;
    while (p->index[i]) {
        const struct cc_selection *a = &p->items[p->index[i] - 1];
        if (a->source == source && a->kind == kind && a->key.size == size && !strcmp(a->path, path))
            break;
        i = (i + 1) & (p->slots - 1);
    }
    return i;
}

static int index_item(struct cc_project *p, size_t i, struct cc_error *err)
{
    const struct cc_selection *a = &p->items[i];
    if (a->source == CC_NO_SOURCE) {
        return 0;
    }
    size_t pos;
    if (a->kind == CC_FILE && a->key.size) {
        pos = slot_for(p, &a->key);
        if (p->index[pos])
            return cc_fail(err, "Duplicate content in plan");
    } else {
        /* Multiple placements of an empty file may share one coverage entry. */
        pos = path_slot(p, a->source, a->kind, a->path, a->key.size);
    }
    p->index[pos] = i + 1;
    return 0;
}

static int reindex(struct cc_project *p, struct cc_error *err)
{
    size_t slots = 16;
    while (slots / 2 <= p->n)
        slots *= 2;
    if (slots == p->slots && p->index) {
        memset(p->index, 0, slots * sizeof(*p->index));
    } else {
        size_t *table = calloc(slots, sizeof(*table));
        if (!table)
            return cc_fail(err, "Cannot allocate plan index");
        free(p->index);
        p->index = table;
        p->slots = slots;
    }
    for (size_t i = 0; i < p->n; i++) {
        if (!(i % 4096) && cc_cancelled)
            return cc_fail(err, "Plan indexing cancelled");
        if (index_item(p, i, err))
            return -1;
    }
    return 0;
}

bool cc_covered(struct cc_project *p, const struct cc_entry *e, size_t source)
{
    if (!p->n)
        return false;
    if (e->kind == CC_FILE && e->verified && e->key.size)
        return p->index[slot_for(p, &e->key)] != 0;
    if (e->kind != CC_DIR && !(e->kind == CC_FILE && e->verified))
        return false;
    return p->index[path_slot(p, source, e->kind, e->path, e->key.size)] != 0;
}

/* Ensure that an ancestor sorts before all its descendants and immediately
 * before the first of them, including when names contain arbitrary bytes. */
int cc_path_order(const char *left, const char *right)
{
    const unsigned char *l = (const unsigned char *)left;
    const unsigned char *r = (const unsigned char *)right;
    while (*l && *l == *r) {
        ++l;
        ++r;
    }
    int u = *l == '/' ? 1 : *l ? *l + 1 : 0, v = *r == '/' ? 1 : *r ? *r + 1 : 0;
    return u - v;
}

static int destination_order(const void *x, const void *y)
{
    const struct cc_selection *a = *(struct cc_selection *const *)x;
    const struct cc_selection *b = *(struct cc_selection *const *)y;
    return cc_path_order(a->dest, b->dest);
}

static int check_plan(struct cc_project *p, struct cc_batch *batch, struct cc_error *err)
{
    p->planned_bytes = 0;
    if (p->image)
        return cc_fail(err, "Cannot rebuild a shared query view");
    free(p->by_destination);
    p->by_destination = NULL;
    if (reindex(p, err))
        return -1;
    if (!p->n)
        return 0;
    struct cc_selection **order = calloc(p->n, sizeof(*order));
    if (!order)
        return cc_fail(err, "Cannot allocate plan validation");
    bool sorted = true;
    for (size_t i = 0; i < p->n; i++) {
        order[i] = p->items + i;
        if (order[i]->kind == CC_FILE) {
            if (order[i]->key.size > UINT64_MAX - p->planned_bytes) {
                free(order);
                return cc_fail(err, "Plan size overflow");
            }
            p->planned_bytes += order[i]->key.size;
        }
        if (sorted && i && cc_path_order(order[i - 1]->dest, order[i]->dest) > 0)
            sorted = false;
    }
    if (!sorted)
        qsort(order, p->n, sizeof(*order), destination_order);
    int rc = 0;
    for (size_t i = 0; i < p->n; i++) {
        struct cc_selection *a = order[i];
        if (!(i % 4096) && cc_cancelled) {
            rc = cc_fail(err, "Plan validation cancelled");
            break;
        }
        if (!cc_valid_path(a->dest) || cc_under(".ccurate", a->dest)) {
            rc = cc_fail(err, "Invalid destination: %s", a->dest);
            break;
        }
        if (i + 1 == p->n || (strcmp(a->dest, order[i + 1]->dest) &&
                              (a->kind == CC_DIR || !cc_under(a->dest, order[i + 1]->dest)))) {
            continue;
        }
        rc = cc_fail(err, "Conflicting destination: %s", a->dest);
        if (!batch || !batch->limit) {
            break;
        }
        if (!batch->conflicts) {
            batch->conflicts = calloc(batch->limit, sizeof(*batch->conflicts));
            if (!batch->conflicts) {
                rc = cc_fail(err, "Cannot allocate destination conflicts");
                break;
            }
        }
        batch->conflicts[batch->collisions++] = (struct cc_conflict){a, order[i + 1]};
        if (batch->collisions == batch->limit) {
            break;
        }
    }
    if (rc)
        free(order);
    else
        p->by_destination = order;
    return rc;
}

int cc_plan_check(struct cc_project *p, struct cc_error *err)
{
    return check_plan(p, NULL, err);
}

void cc_batch_clear(struct cc_batch *batch)
{
    for (size_t i = 0; i < batch->shown; ++i) {
        free(batch->notices[i].path);
        free(batch->notices[i].requested);
        free(batch->notices[i].existing);
    }
    free(batch->results);
    free(batch->conflicts);
    free(batch->notices);
    free(batch->seen);
    *batch = (struct cc_batch){0};
}

static int notice(struct cc_batch *batch, size_t source, const char *path, const char *dest,
                  const char *existing, const char *reason, struct cc_error *err)
{
    if (!existing) {
        ++batch->skipped;
    }
    if (batch->offset) {
        --batch->offset;
        return 0;
    }
    if (!batch->preview || batch->shown >= batch->limit) {
        return 0;
    }
    struct cc_plan_notice *row = batch->notices + batch->shown++;
    row->source = source;
    row->path = strdup(path);
    row->requested = strdup(dest);
    row->existing = existing ? strdup(existing) : NULL;
    row->reason = reason;
    if (!row->path || !row->requested || (existing && !row->existing)) {
        return cc_fail(err, "Cannot allocate preview choices");
    }
    return 0;
}

static int append_item(struct cc_project *p, struct cc_batch *batch, size_t source,
                       struct cc_entry *e, const char *dest, struct cc_error *err)
{
    if (cc_cancelled) {
        return cc_fail(err, "Cancelled");
    }
    if (source != CC_NO_SOURCE && cc_rejected(p, source, e->path)) {
        /* A rejected subtree counts as one omission. Never visit its children. */
        return notice(batch, source, e->path, dest, NULL, "rejected", err);
    }
    if (e->kind != CC_DIR && (e->kind != CC_FILE || !e->verified)) {
        if (batch->eligible) {
            return notice(batch, source, e->path, dest, NULL,
                          e->kind == CC_FILE ? "unverified" : "special", err);
        }
        return cc_fail(err, "Cannot place special or unresolved entry: %s", e->path);
    }
    if (batch->eligible && (e->meta_flags & CC_META_PARTIAL)) {
        return notice(batch, source, e->path, dest, NULL, "metadata", err);
    }
    batch->empty += e->kind == CC_FILE && !e->key.size;
    batch->folders += e->kind == CC_DIR;
    if (e->kind == CC_FILE && e->key.size) {
        if (e->key.size > UINT64_MAX - batch->logical) {
            return cc_fail(err, "Selected byte count overflow");
        }
        batch->logical += e->key.size;
        if (cc_covered(p, e, source)) {
            size_t index = p->index[slot_for(p, &e->key)] - 1;
            if (index < batch->before && batch->seen) {
                uint8_t mask = (uint8_t)(1u << (index % 8));
                if (!(batch->seen[index / 8] & mask)) {
                    batch->seen[index / 8] |= mask;
                    batch->overlap += e->key.size;
                }
            }
            p->duplicates++;
            return notice(batch, source, e->path, dest, p->items[index].dest,
                          index < batch->before ? "planned" : "batch", err);
        }
    }
    if (p->n == p->capacity) {
        size_t cap = p->capacity ? p->capacity * 2 : 32;
        struct cc_selection *items = realloc(p->items, cap * sizeof(*items));
        if (!items)
            return cc_fail(err, "Out of memory");
        p->items = items;
        p->capacity = cap;
    }
    struct cc_selection *a = &p->items[p->n++];
    *a = (struct cc_selection){.path = strdup(e->path),
                               .dest = strdup(dest),
                               .key = e->key,
                               .kind = e->kind,
                               .source = source};
    if (!a->path || !a->dest)
        return cc_fail(err, "Out of memory");
    if (p->n >= p->slots / 2)
        return reindex(p, err);
    return index_item(p, p->n - 1, err);
}

static int add_path(struct cc_project *p, struct cc_batch *batch, size_t source,
                    const char *path, const char *dest, struct cc_error *err)
{
    if (!cc_valid_path(dest) || cc_under(".ccurate", dest))
        return cc_fail(err, "Unsafe output path");
    if (!batch->eligible && cc_rejected(p, source, path))
        return cc_fail(err, "Restore this rejected path before adding it to the plan");
    struct cc_catalog *c = p->sources[source].catalog;
    struct cc_entry e = {0};
    size_t start = p->n;
    if (cc_lookup(c, path, &e, err))
        return cc_fail(err, "Cannot resolve source entry: %s", path);
    int rc = append_item(p, batch, source, &e, dest, err);
    cc_entry_clear(&e);
    /* Queue new directories in the plan itself, with no recursion per path. */
    for (size_t i = start; !rc && i < p->n; i++) {
        if (p->items[i].kind != CC_DIR)
            continue;
        uint64_t first, n;
        if (cc_children(c, p->items[i].path, &first, &n, err))
            return -1;
        for (uint64_t j = 0; j < n && !rc; j++) {
            if (cc_row(c, first + j, &e, err))
                return -1;
            const char *leaf = strrchr(e.path, '/');
            char *name = cc_join(p->items[i].dest, leaf ? leaf + 1 : e.path);
            rc = name ? append_item(p, batch, source, &e, name, err) : cc_fail(err, "Out of memory");
            free(name);
            cc_entry_clear(&e);
        }
    }
    if (rc)
        return rc;
    if (start != p->n)
        p->approved = false;
    return 0;
}

static void release_delta(struct cc_delta *d)
{
    if (d->saved)
        for (size_t i = 0; i < d->n; i++) {
            cc_drop_facts(&d->saved[i]);
            free(d->saved[i].path);
            free(d->saved[i].dest);
        }
    free(d->from);
    free(d->to);
    free(d->spans);
    free(d->saved);
    *d = (struct cc_delta){0};
}

void cc_forget(struct cc_project *p)
{
    struct cc_history *history = &p->history;
    while (history->count)
        release_delta(&history->edits[--history->count]);
    history->cursor = 0;
}

/* The caller discards the private working copy on failure. A new edit
 * truncates only the redo branch. The retained tail is valid on its own. */
static struct cc_delta *remember(struct cc_project *p, enum cc_edit op, size_t n,
                                  size_t spans, struct cc_error *err)
{
    struct cc_history *history = &p->history;
    while (history->count > history->cursor)
        release_delta(&history->edits[--history->count]);
    if (history->count == CC_MAX_EDITS) {
        release_delta(history->edits);
        history->count--;
        memmove(history->edits, history->edits + 1, history->count * sizeof(*history->edits));
    }
    struct cc_delta *d = &history->edits[history->count++];
    history->cursor = history->count;
    *d = (struct cc_delta){.op = op, .n = n, .n_spans = spans};
    d->spans = calloc(spans, sizeof(*d->spans));
    if (!d->spans) {
        cc_fail(err, "Cannot allocate plan edit");
        return NULL;
    }
    return d;
}

/* Every source contributes to the same evolving index and contiguous undo
 * span. A failure at any point abandons the private copy before publication. */
/* A query is evaluated in full against the unchanged plan before the
 * first placement. Only ordinal pairs survive the selection pass. */
static int add_results(struct cc_project *p, struct cc_batch *batch, struct cc_error *err)
{
    size_t last = SIZE_MAX;
    char *base = NULL;
    int rc = 0;
    for (size_t i = 0; i < batch->count && !rc; ++i) {
        size_t id = batch->results[i].source;
        if (id >= p->count || !p->sources[id].catalog || cc_cancelled) {
            rc = cc_fail(err, "Cancelled or unavailable catalog");
            break;
        }
        struct cc_source *s = &p->sources[id];
        if (id != last) {
            free(base);
            base = cc_join(batch->folder, s->uuid);
            last = id;
        }
        struct cc_entry e = {0};
        if (!base || cc_row(s->catalog, batch->results[i].row, &e, err)) {
            rc = cc_fail(err, "Cannot read the matching source row");
            break;
        }
        char *dest = cc_join(base, e.path);
        if (!dest || !cc_valid_path(dest) || cc_under(".ccurate", dest) || e.kind != CC_FILE) {
            rc = cc_fail(err, "Invalid placement in the matching files");
        } else {
            rc = append_item(p, batch, id, &e, dest, err);
        }
        free(dest);
        cc_entry_clear(&e);
    }
    free(base);
    if (!rc && p->n != batch->before) {
        p->approved = false;
    }
    return rc;
}

static int batch_edit(struct cc_project *p, struct cc_batch *batch, size_t source, bool mixed,
                      int n, char **args, struct cc_error *err)
{
    int width = mixed ? 3 : 2;
    if (p->image || (batch->folder ? (!mixed || n || !batch->count) : n < width || n % width)) {
        return cc_fail(err, "Choose complete source and destination pairs for this edit");
    }
    batch->before = p->n;
    p->duplicates = 0;
    uint64_t previous_bytes = p->planned_bytes;
    if (mixed && batch->preview) {
        if (batch->limit > 10000) {
            return cc_fail(err, "Limit the choice page to 10000 rows");
        }
        if (p->n && !(batch->seen = calloc(p->n / 8 + 1, 1))) {
            return cc_fail(err, "Cannot index the selected content");
        }
        if (batch->limit && !(batch->notices = calloc(batch->limit, sizeof(*batch->notices)))) {
            return cc_fail(err, "Cannot allocate choice page");
        }
    }
    if (batch->folder && add_results(p, batch, err)) {
        return -1;
    }
    for (int i = 0; i < n; i += width) {
        if (mixed) {
            int id = cc_source_id(p, args[i]);
            if (id < 0) {
                return cc_fail(err, "Unknown source UUID");
            }
            source = (size_t)id;
        }
        if (source >= p->count || !p->sources[source].catalog) {
            return cc_fail(err, "Locate the missing source catalog first");
        }
        if (add_path(p, batch, source, args[i + width - 2], args[i + width - 1], err)) {
            return -1;
        }
    }
    if (check_plan(p, mixed && batch->preview ? batch : NULL, err)) {
        return -1;
    }
    size_t added = p->n - batch->before;
    if (batch->preview) {
        uint64_t total = p->planned_bytes, extra = total - previous_bytes;
        fprintf(cc_output(), "impact\t%zu\t%llu\t%zu\t%llu\n", added,
                (unsigned long long)extra, p->duplicates, (unsigned long long)total);
        if (mixed) {
            fprintf(cc_output(), "skipped\t%zu\nsummary\t%llu\t%llu\t%zu\t%zu\t%llu\n",
                    batch->skipped, (unsigned long long)batch->logical,
                    (unsigned long long)(extra + batch->overlap), batch->empty, batch->folders,
                    (unsigned long long)batch->overlap);
        }
        return 0;
    }
    if (added) {
        struct cc_delta *d = remember(p, CC_EDIT_DROP, added, 1, err);
        if (!d) {
            return -1;
        }
        d->spans[0] = (struct cc_span){batch->before, added};
    }
    fprintf(cc_output(), "Added %zu placements, %zu already covered", added, p->duplicates);
    if (mixed) {
        fprintf(cc_output(), ", %zu skipped", batch->skipped);
    }
    fputc('\n', cc_output());
    return 0;
}

int cc_plan_mixed(struct cc_project *p, struct cc_batch *batch, int n, char **args,
                  struct cc_error *err)
{
    return batch_edit(p, batch, 0, true, n, args, err);
}

int cc_plan_mkdir(struct cc_project *p, const char *path, struct cc_error *err)
{
    if (p->image || !cc_valid_path(path) || cc_under(".ccurate", path)) {
        return cc_fail(err, "Choose a relative folder outside the reserved .ccurate directory");
    }
    struct cc_batch batch = {0};
    struct cc_entry folder = {.kind = CC_DIR, .path = ""};
    if (append_item(p, &batch, CC_NO_SOURCE, &folder, path, err) || cc_plan_check(p, err)) {
        return -1;
    }
    struct cc_delta *d = remember(p, CC_EDIT_DROP, 1, 1, err);
    if (!d) {
        return -1;
    }
    d->spans[0] = (struct cc_span){p->n - 1, 1};
    p->approved = false;
    return 0;
}

int cc_plan_batch(struct cc_project *p, size_t source, int n, char **pairs, bool preview,
                  struct cc_error *err)
{
    struct cc_batch batch = {.preview = preview};
    return batch_edit(p, &batch, source, false, n, pairs, err);
}

/* Keep changed paths as ranges of plan positions. A million-file batch
 * appended in one action needs one range. A move stores two prefixes even
 * when the moved folder has many descendants. */
static int rename_rows(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    size_t prefix = strlen(d->from);
    for (size_t j = 0; j < d->n_spans; j++) {
        struct cc_span span = d->spans[j];
        for (size_t i = 0; i < span.length; i++) {
            struct cc_selection *a = &p->items[span.first + i];
            if (cc_cancelled || !cc_under(d->from, a->dest))
                return cc_fail(err, "Interrupted or inconsistent plan rename");
            char *next = NULL;
            if (asprintf(&next, "%s%s", d->to, a->dest + prefix) < 0)
                return cc_fail(err, "Out of memory");
            free(a->dest);
            a->dest = next;
        }
    }
    char *temp = d->from;
    d->from = d->to;
    d->to = temp;
    return 0;
}

static int drop_rows(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    d->saved = calloc(d->n, sizeof(*d->saved));
    if (!d->saved)
        return cc_fail(err, "Cannot retain removed placements");
    size_t first = 0, saved = 0;
    for (size_t j = 0; j < d->n_spans; j++) {
        struct cc_span span = d->spans[j];
        if (saved && first < span.first)
            memmove(p->items + first - saved, p->items + first,
                    (span.first - first) * sizeof(*p->items));
        memcpy(d->saved + saved, p->items + span.first, span.length * sizeof(*p->items));
        saved += span.length;
        first = span.first + span.length;
    }
    if (first < p->n)
        memmove(p->items + first - saved, p->items + first, (p->n - first) * sizeof(*p->items));
    p->n -= saved;
    d->op = CC_EDIT_RESTORE;
    /* A current draft can still flag a lost reference after exclusion.
     * Removing that reference is final. No undo may bring it back. */
    for (size_t i = 0; i < d->n; i++) {
        struct cc_selection *a = d->saved + i;
        if (a->source == CC_NO_SOURCE) {
            continue;
        }
        const struct cc_info *info = p->sources[a->source].info;
        if (!info)
            continue;
        for (size_t j = 0; j < info->n_exclude; j++) {
            if (cc_under(info->exclude[j], a->path)) {
                cc_forget(p);
                return 0;
            }
        }
    }
    return 0;
}

static int restore_rows(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    size_t n = p->n + d->n;
    if (n > p->capacity) {
        struct cc_selection *items = realloc(p->items, n * sizeof(*items));
        if (!items)
            return cc_fail(err, "Cannot restore removed placements");
        p->items = items;
        p->capacity = n;
    }
    /* Walk from the end so increasing the array never overwrites a row
     * that still needs to move. The codec bounds every range in advance. */
    size_t last = n, saved = d->n;
    for (size_t j = d->n_spans; j; j--) {
        struct cc_span span = d->spans[j - 1];
        size_t end = span.first + span.length;
        if (last > end)
            memmove(p->items + end, p->items + end - saved, (last - end) * sizeof(*p->items));
        saved -= span.length;
        memcpy(p->items + span.first, d->saved + saved, span.length * sizeof(*p->items));
        last = span.first;
    }
    free(d->saved);
    d->saved = NULL;
    d->op = CC_EDIT_DROP;
    p->n = n;
    return 0;
}

const struct cc_selection *cc_destination(const struct cc_project *p, const char *dest)
{
    size_t lo = 0, hi = p->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const struct cc_selection *a = p->by_destination[mid];
        int cmp = cc_path_order(dest, a->dest);
        if (!cmp)
            return a;
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

/* A saved preference is only an address. Recheck it even for undo and
 * redo, as another project may have published a new catalog meanwhile. */
static int switch_origin(struct cc_project *p, struct cc_selection *a, struct cc_selection *other,
                         bool *forget, struct cc_error *err)
{
    if (p->missing || a->kind != CC_FILE || !a->key.size)
        return cc_fail(err, "Choose a nonempty planned file with all catalogs available");
    if (p->archive[0] && a->n_facts)
        return cc_fail(err, "Cannot replace frozen metadata after binding the archive");
    if (a->source == other->source && !strcmp(a->path, other->path))
        return cc_fail(err, "This origin is already selected");
    if (cc_rejected(p, other->source, other->path))
        return cc_fail(err, "Restore the rejected origin before selecting it");
    struct cc_entry e = {0};
    int rc = cc_lookup(p->sources[other->source].catalog, other->path, &e, err);
    bool match = !rc && e.kind == CC_FILE && e.verified && !cc_key_cmp(&a->key, &e.key) &&
                 !(e.meta_flags & CC_META_PARTIAL);
    cc_entry_clear(&e);
    if (!match)
        return rc < 0 ? -1 : cc_fail(err, "Choose a verified match with complete metadata");
    cc_drop_facts(a);
    struct cc_selection previous = {.source = a->source, .path = a->path};
    a->source = other->source;
    a->path = other->path;
    *other = previous;
    const struct cc_info *info = p->sources[previous.source].info;
    for (size_t i = 0; i < info->n_exclude; i++)
        if (cc_under(info->exclude[i], previous.path)) {
            *forget = true;
            break;
        }
    return 0;
}

static int switch_origins(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    size_t index = 0;
    bool forget = false;
    for (size_t i = 0; i < d->n_spans; ++i) {
        struct cc_span span = d->spans[i];
        for (size_t j = 0; j < span.length; ++j) {
            if (cc_cancelled) {
                return cc_fail(err, "Original selection cancelled");
            }
            if (switch_origin(p, p->items + span.first + j, d->saved + index++, &forget, err)) {
                return -1;
            }
        }
    }
    if (forget) {
        cc_forget(p);
    }
    return 0;
}

static int apply_delta(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    int rc;
    switch (d->op) {
    case CC_EDIT_RENAME:
        rc = rename_rows(p, d, err);
        break;
    case CC_EDIT_DROP:
        rc = drop_rows(p, d, err);
        break;
    case CC_EDIT_RESTORE:
        rc = restore_rows(p, d, err);
        break;
    case CC_EDIT_ORIGIN:
        rc = switch_origins(p, d, err);
        break;
    case CC_EDIT_REPLACE: {
        struct cc_selection *a = p->items + d->spans[0].first;
        struct cc_selection *b = d->saved;
        if (d->n != 1 || a->source != b->source || a->kind != CC_FILE || b->kind != CC_FILE ||
            strcmp(a->dest, b->dest) || strcmp(a->path, b->path)) {
            return cc_fail(err, "Inconsistent source replacement");
        }
        struct cc_selection previous = *a;
        *a = *b;
        *b = previous;
        rc = 0;
        break;
    }
    default:
        return cc_fail(err, "Unknown plan edit");
    }
    p->approved = false;
    return rc ? rc : cc_plan_check(p, err);
}

/* A catalog correction never substitutes the new key for an approval.
 * The proposal is bound to this destination and catalog snapshot. */
static int current_file(struct cc_project *p, const struct cc_selection *a, struct cc_entry *e,
                        struct cc_replacement *review, const char *token, struct cc_error *err)
{
    if (cc_lookup(p->sources[a->source].catalog, a->path, e, err) ||
        e->kind != CC_FILE || !e->verified || e->meta_flags & CC_META_PARTIAL ||
        cc_rejected(p, a->source, a->path)) {
        return cc_fail(err, "The current file is unavailable, excluded or missing required facts");
    }
    if (!cc_key_cmp(&a->key, &e->key)) {
        return cc_fail(err, "The selected file still has the planned content");
    }
    if (a->n_facts) {
        int available = cc_any_donor(p, a, NULL, err);
        if (available < 0) {
            return -1;
        }
        if (available) {
            return cc_fail(err, "An approved equivalent can still supply the original bytes");
        }
    }
    cc_hex(e->key.sha512, sizeof(e->key.sha512), review->hash);
    char *text = NULL;
    int length = asprintf(&text, "replacement1\n%s\n%s\n%s", p->snapshot, review->hash, a->dest);
    uint8_t digest[32];
    if (length < 0) {
        return cc_fail(err, "Cannot allocate a replacement review");
    }
    int rc = cc_sha256(text, (size_t)length, digest);
    free(text);
    if (rc) {
        return cc_fail(err, "Cannot bind the replacement review");
    }
    cc_hex(digest, 32, review->token);
    if (token && strcmp(review->token, token)) {
        return cc_fail(err, "The file or project changed. Review the current file again");
    }
    review->old_size = a->key.size;
    review->new_size = e->key.size;
    review->before = p->planned_bytes;
    review->mode = e->mode;
    review->mtime = e->mtime_ns;
    review->attrs = e->metadata_size;
    if (e->key.size && cc_covered(p, e, a->source)) {
        review->duplicate = p->items[p->index[slot_for(p, &e->key)] - 1].dest;
    }
    uint64_t base = p->planned_bytes - a->key.size;
    if (UINT64_MAX - base < (review->duplicate ? 0 : e->key.size)) {
        return cc_fail(err, "New plan size overflows");
    }
    review->after = base + (review->duplicate ? 0 : e->key.size);
    if (!token) {
        return 0;
    }
    if (review->duplicate) {
        return cc_fail(err, "Already represented in the plan. Review removal of the outdated path");
    }
    struct cc_delta *d = remember(p, CC_EDIT_REPLACE, 1, 1, err);
    if (!d) {
        return -1;
    }
    d->spans[0] = (struct cc_span){a - p->items, 1};
    d->saved = calloc(1, sizeof(*d->saved));
    if (!d->saved) {
        return cc_fail(err, "Cannot allocate a replacement");
    }
    *d->saved = (struct cc_selection){.source = a->source, .path = strdup(a->path),
                                     .dest = strdup(a->dest), .kind = CC_FILE, .key = e->key};
    if (!d->saved->dest || !d->saved->path) {
        return cc_fail(err, "Cannot retain replacement paths");
    }
    return apply_delta(p, d, err);
}

int cc_plan_replace(struct cc_project *p, const char *dest, const char *target, const char *token,
                    struct cc_replacement *review, struct cc_error *err)
{
    const struct cc_selection *a = cc_destination(p, dest);
    if (p->image || !a || a->kind != CC_FILE || a->source >= p->count || p->missing) {
        return cc_fail(err, "Choose an affected file with all catalogs available");
    }
    if (*p->archive && cc_unrecorded(target, p->archive, dest, err)) {
        return -1;
    }
    struct cc_entry e = {0};
    *review = (struct cc_replacement){0};
    int rc = current_file(p, a, &e, review, token, err);
    cc_entry_clear(&e);
    return rc;
}

struct preference {
    size_t index;
    uint32_t source;
    const char *path;
};

static int preference_order(const void *x, const void *y)
{
    const struct preference *a = x, *b = y;
    return a->index < b->index ? -1 : a->index > b->index;
}

static int prefer(struct cc_project *p, size_t n, struct preference *rows, struct cc_error *err)
{
    qsort(rows, n, sizeof(*rows), preference_order);
    struct cc_delta *d = remember(p, CC_EDIT_ORIGIN, n, n, err);
    if (!d) {
        return -1;
    }
    d->saved = calloc(n, sizeof(*d->saved));
    if (!d->saved) {
        return cc_fail(err, "Cannot allocate preferred originals");
    }
    d->n_spans = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i && rows[i - 1].index == rows[i].index) {
            return cc_fail(err, "Choose one original per destination");
        }
        if (!i || rows[i - 1].index + 1 != rows[i].index) {
            d->spans[d->n_spans++].first = rows[i].index;
        }
        d->spans[d->n_spans - 1].length++;
        d->saved[i].source = rows[i].source;
        d->saved[i].path = strdup(rows[i].path);
        if (!d->saved[i].path) {
            return cc_fail(err, "Cannot allocate preferred original");
        }
    }
    return apply_delta(p, d, err);
}

int cc_prefer_many(struct cc_project *p, size_t n, char **args, struct cc_error *err)
{
    if (p->image || !n || n > p->n || n > SIZE_MAX / 3) {
        return cc_fail(err, "Choose a planned file and a valid origin");
    }
    struct preference *rows = calloc(n, sizeof(*rows));
    if (!rows) {
        return cc_fail(err, "Cannot allocate origin choices");
    }
    for (size_t i = 0; i < n; ++i) {
        const struct cc_selection *a = cc_destination(p, args[3 * i]);
        int source = cc_source_id(p, args[3 * i + 1]);
        const char *path = args[3 * i + 2];
        if (!a || source < 0 || !cc_valid_path(path)) {
            free(rows);
            return cc_fail(err, "Choose a planned file and a valid origin");
        }
        rows[i] = (struct preference){a - p->items, source, path};
    }
    int rc = prefer(p, n, rows, err);
    free(rows);
    return rc;
}

int cc_prefer(struct cc_project *p, const char *dest, const char *uuid, const char *path,
              struct cc_error *err)
{
    char *args[] = {(char *)dest, (char *)uuid, (char *)path};
    return cc_prefer_many(p, 1, args, err);
}

int cc_plan_edit(struct cc_project *p, const char *old, const char *new_name, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot edit a shared query view");
    if (!cc_valid_path(old) || (new_name && !cc_valid_path(new_name)))
        return cc_fail(err, "Invalid path");
    if (new_name && cc_under(old, new_name)) {
        return cc_fail(err, "Choose a different destination outside the selected path");
    }
    size_t spans = 0, changed = 0;
    bool previous = false;
    for (size_t i = 0; i < p->n; i++) {
        bool match = cc_under(old, p->items[i].dest);
        spans += match && !previous;
        changed += match;
        previous = match;
    }
    if (!changed)
        return cc_fail(err, "No planned destination matches");
    struct cc_delta *d = remember(p, new_name ? CC_EDIT_RENAME : CC_EDIT_DROP, changed, spans, err);
    if (!d)
        return -1;
    if (new_name) {
        d->from = strdup(old);
        d->to = strdup(new_name);
        if (!d->from || !d->to)
            return cc_fail(err, "Out of memory");
    }
    size_t next = 0;
    for (size_t i = 0; i < p->n; i++) {
        if (!cc_under(old, p->items[i].dest))
            continue;
        if (!next || d->spans[next - 1].first + d->spans[next - 1].length != i)
            d->spans[next++].first = i;
        d->spans[next - 1].length++;
    }
    return apply_delta(p, d, err);
}

int cc_plan_swap(struct cc_project *p, bool redo, struct cc_error *err)
{
    struct cc_history *history = &p->history;
    if (redo ? history->cursor == history->count : !history->cursor)
        return cc_fail(err, "No such reversible edit");
    size_t i = redo ? history->cursor++ : --history->cursor;
    return apply_delta(p, &history->edits[i], err);
}

void cc_drop_placement(struct cc_placement *item)
{
    for (size_t i = 0; i < item->count; i++)
        cc_entry_clear(&item->origins[i].entry);
    free(item->origins);
    *item = (struct cc_placement){0};
}

static int matching_origins(struct cc_project *p, const struct cc_key *key,
                            struct cc_placement *item, uint64_t *paths, uint64_t *sources,
                            struct cc_row_sources *labels, struct cc_error *err)
{
    *paths = *sources = 0;
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        if (!s->catalog)
            continue;
        struct cc_group g = {0};
        int rc = cc_find(s->catalog, key, &g, err);
        if (rc < 0)
            return -1;
        if (rc)
            continue;
        if (labels && labels->count < CC_ROW_SOURCES) {
            labels->index[labels->count++] = (uint32_t)i;
        }
        (*sources)++;
        *paths += g.count;
        if (!item)
            continue;
        if (*paths > SIZE_MAX / sizeof(*item->origins))
            return cc_fail(err, "Too many origins");
        struct cc_origin *list = realloc(item->origins, *paths * sizeof(*list));
        if (!list)
            return cc_fail(err, "Out of memory");
        item->origins = list;
        for (uint64_t nth = 0; nth < g.count; nth++) {
            if (cc_cancelled)
                return cc_fail(err, "Origin lookup cancelled");
            uint64_t row;
            struct cc_origin *o = list + item->count++;
            *o = (struct cc_origin){.root = (char *)s->info->root,
                                    .label = (char *)s->info->label,
                                    .live = s->online ? s->binding : NULL,
                                    .eligible = true};
            memcpy(o->uuid, s->uuid, 37);
            if (cc_occurrence(s->catalog, &g, nth, &row, err) ||
                cc_row(s->catalog, row, &o->entry, err) || !o->entry.verified ||
                cc_key_cmp(&o->entry.key, key))
                return cc_fail(err, "Inconsistent occurrence list");
        }
    }
    return 0;
}

int cc_matches(struct cc_project *p, const struct cc_key *key, struct cc_placement *item,
               uint64_t *paths, uint64_t *sources, struct cc_error *err)
{
    return matching_origins(p, key, item, paths, sources, NULL, err);
}

int cc_matching_sources(struct cc_project *p, const struct cc_key *key, uint64_t *paths,
                        uint64_t *sources, struct cc_row_sources *labels, struct cc_error *err)
{
    if (labels) {
        labels->count = 0;
    }
    return matching_origins(p, key, NULL, paths, sources, labels, err);
}

static int resolve(struct cc_project *p, struct cc_selection *a, struct cc_placement *item,
                   struct cc_error *err)
{
    if (cc_rejected(p, a->source, a->path))
        return cc_fail(err, "Review rejected origin: %s", a->path);
    struct cc_source *s = p->sources + a->source;
    item->dest = a->dest;
    if (a->kind == CC_FILE && a->key.size) {
        uint64_t paths, sources;
        if (cc_matches(p, &a->key, item, &paths, &sources, err))
            return -1;
        for (size_t i = 0; i < item->count; i++) {
            struct cc_origin *o = item->origins + i;
            if (!strcmp(o->uuid, s->uuid) && !strcmp(o->entry.path, a->path)) {
                struct cc_origin first = item->origins[0];
                item->origins[0] = *o;
                *o = first;
                return 0;
            }
        }
    } else {
        item->origins = calloc(1, sizeof(*item->origins));
        if (!item->origins)
            return cc_fail(err, "Out of memory");
        item->count = 1;
        struct cc_origin *o = item->origins;
        memcpy(o->uuid, s->uuid, 37);
        o->label = (char *)s->info->label;
        o->root = (char *)s->info->root;
        o->live = s->online ? s->binding : NULL;
        o->eligible = true;
        if (!cc_lookup(s->catalog, a->path, &o->entry, err) && a->kind == (uint32_t)o->entry.kind &&
            (a->kind == CC_DIR || (o->entry.verified && !cc_key_cmp(&o->entry.key, &a->key))))
            return 0;
    }
    return cc_fail(err, "Review required: chosen origin missing or changed: %s", a->path);
}

struct publication {
    struct cc_project *project;
    const char *file;
    struct cc_local_job local;
};

static void save_checkpoint(const struct cc_checkpoint *counts, void *ctx)
{
    struct publication *pub = ctx;
    cc_save_checkpoint(&pub->local, counts);
}

static int bind_target(const char *uuid, void *context, struct cc_error *err)
{
    struct publication *pub = context;
    struct cc_project *p = pub->project;
    if (*p->archive)
        return strcmp(uuid, p->archive) ? cc_fail(err, "Unexpected archive identity") : 0;
    memcpy(p->archive, uuid, 37);
    if (cc_uuid(p->revision, err))
        return -1;
    return cc_project_store(pub->file, p, false, err);
}

/* Update the binding only for the exact publication produced by this job.
 * Frozen donor facts keep their original tokens and metadata. */
static int corrected_source(struct cc_source *s, const char *published, struct cc_error *err)
{
    struct cc_catalog *catalog;
    if (cc_catalog_open(s->file, &catalog, err)) {
        return -1;
    }
    const struct cc_info *info = cc_catalog_info(catalog);
    if (strcmp(info->uuid, s->uuid) || strcmp(info->token, published)) {
        cc_catalog_close(catalog);
        return cc_fail(err, "Catalog replaced during donor correction. Review the source");
    }
    cc_catalog_close(s->catalog);
    s->catalog = catalog;
    s->info = info;
    memcpy(s->token, published, 37);
    return 0;
}

/* Never reinterpret a missing mount as a complete source inventory. Correct
 * only the specific donor paths for which the reader observed a discrepancy. */
static int correct_donors(struct cc_project *p, const char *file, struct cc_placement *items,
                          struct cc_error *err)
{
    struct observed {
        const char **paths;
        size_t n, cap;
    };
    struct observed *sources = calloc(p->count, sizeof(*sources));
    if (!sources && p->count)
        return cc_fail(err, "Out of memory while reconciling sources");
    int rc = 0;
    for (size_t i = 0; i < p->n; i++) {
        for (size_t j = 0; j < items[i].count; j++) {
            struct cc_origin *o = items[i].origins + j;
            if (!o->observed_change)
                continue;
            int id = cc_source_id(p, o->uuid);
            if (id < 0)
                continue;
            struct observed *list = sources + id;
            if (list->n == list->cap) {
                size_t cap = list->cap ? 2 * list->cap : 8;
                const char **next = realloc(list->paths, cap * sizeof(*next));
                if (!next) {
                    rc = cc_fail(err, "Cannot collect changed source paths");
                    goto done;
                }
                list->cap = cap;
                list->paths = next;
            }
            list->paths[list->n++] = o->entry.path;
        }
    }
    bool changed = false;
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        struct observed *list = sources + i;
        if (!list->n || !s->online)
            continue;
        struct cc_error problem = {0};
        char published[37];
        if (cc_correct_bound(s, list->paths, list->n, published, &problem) ||
            (*published && corrected_source(s, published, &problem))) {
            rc = cc_fail(err, "Review source %s before resuming: %s", s->uuid, problem.message);
        } else if (*published) {
            changed = true;
        }
    }
    if (!rc && changed) {
        /* The approved plan and its revision are unchanged. The new
         * catalog tokens independently invalidate pending review snapshots. */
        struct cc_error problem = {0};
        if (cc_decision_prune(p, &problem) || cc_project_store(file, p, false, &problem)) {
            rc = cc_fail(err, "Review corrected catalogs before resuming. %s", problem.message);
        }
    }
done:
    for (size_t i = 0; i < p->count; i++)
        free(sources[i].paths);
    free(sources);
    return rc;
}

/* One origin span for the complete batch. A plan with millions of placements
 * should not need millions of individual allocations just to stage inputs. */
static struct cc_placement *placements(struct cc_project *p, bool live, struct cc_error *err)
{
    size_t count = 0;
    for (size_t i = 0; i < p->n; i++) {
        size_t slots = p->items[i].source == CC_NO_SOURCE ? 1 : p->items[i].n_facts;
        if (!slots || slots > SIZE_MAX - count) {
            cc_fail(err, "Invalid approved origin count");
            return NULL;
        }
        count += slots;
    }
    struct cc_placement *items = calloc(p->n, sizeof(*items));
    struct cc_origin *origins = calloc(count, sizeof(*origins));
    if (!items || !origins) {
        free(items);
        free(origins);
        cc_fail(err, "Cannot allocate approved placements");
        return NULL;
    }
    size_t first = 0;
    for (size_t i = 0; i < p->n; i++) {
        items[i].origins = origins + first;
        if (cc_materialize(p, &p->items[i], items + i, live, err)) {
            free(origins);
            free(items);
            return NULL;
        }
        first += items[i].count ? items[i].count : 1;
    }
    return items;
}

int cc_plan_status(struct cc_project *p, const char *target, int fd, uint64_t offset,
                   uint64_t limit, struct cc_error *err)
{
    if (!p->n || !p->approved || !*p->archive)
        return cc_fail(err, "Select a bound archive and a saved, approved plan");
    struct cc_placement *items = placements(p, false, err);
    if (!items)
        return -1;
    int rc = cc_migration_status(target, items, p->n, p->archive, fd, offset, limit,
                                 cc_output(), err);
    free(items[0].origins);
    free(items);
    return rc;
}

int cc_plan_verify(struct cc_project *p, const char *target, int fd, struct cc_migration *report,
                   struct cc_error *err)
{
    if (!p->n || !p->approved || !*p->archive)
        return cc_fail(err, "Select a bound archive and a saved, approved plan");
    /* Compare the exact frozen decision. Source catalogs and donor mounts
     * may have moved or changed since the copy. Neither is required here. */
    struct cc_placement *items = placements(p, false, err);
    if (!items)
        return -1;
    int rc = cc_verify_migration(target, items, p->n, p->archive, fd, report, err);
    free(items[0].origins);
    free(items);
    return rc;
}

/* Both offline review and approval capture facts on a private project.
 * Review discards its image and can therefore list several failing rows. */
int cc_prepare_selection(struct cc_project *p, struct cc_selection *a, struct cc_error *err)
{
    if (cc_cancelled || p->image || p->missing) {
        return cc_fail(err, "Approval cancelled or a catalog is unavailable");
    }
    if (a->source == CC_NO_SOURCE) {
        return 0;
    }
    if (a->n_facts) {
        int available = cc_any_donor(p, a, NULL, err);
        if (available < 0) {
            return -1;
        }
        return available ? 0 : cc_fail(err, "Review changed input for %s", a->dest);
    }
    struct cc_placement item = {0};
    int bad = resolve(p, a, &item, err) || cc_capture(p, a, &item, err);
    cc_drop_placement(&item);
    return bad ? -1 : 0;
}

int cc_plan_run(struct cc_project *p, const struct cc_target *target, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot execute a shared query view");
    if (!p->n || p->missing)
        return cc_fail(err, "No placements or a linked catalog is missing");
    if (target && !p->approved)
        return cc_fail(err, "Review and approve the current plan first");
    if (!target) {
        /* Recapture only decisions that the user changed. In particular,
         * a second approval must not rewrite already executed provenance. */
        for (size_t i = 0; i < p->n; i++) {
            if (cc_prepare_selection(p, p->items + i, err)) {
                return -1;
            }
        }
        /* Approving frozen placements does not verify a newer shared
         * catalog against this project's saved mount observations. */
        p->approved = true;
        return 0;
    }
    struct cc_placement *items = placements(p, true, err);
    if (!items)
        return -1;
    int rc = 0;
    if (target->execute) {
        struct publication pub = {.project = p, .file = target->file,
                                  .local = {.project = p, .target = target, .directory = -1}};
        rc = cc_execute_tracked(target->root, items, p->n, target->expected, target->fd, bind_target,
                                save_checkpoint, &pub, err);
        if (pub.local.directory >= 0) {
            close(pub.local.directory);
        }
        if (correct_donors(p, target->file, items, err)) {
            /* The new archive binding may already have published a revision.
             * Reuse its checksum when revoking approval after a failed correction. */
            struct cc_project stale = {0};
            struct cc_error problem = {0};
            rc = -1;
            int bad = cc_project_read(target->file, &stale, &problem);
            if (!bad && strcmp(stale.revision, p->revision))
                bad = cc_fail(&problem, "Project changed");
            stale.approved = false;
            if (bad || cc_uuid(stale.revision, &problem) ||
                cc_project_store(target->file, &stale, false, &problem))
                cc_fail(
                    err,
                    "Review sources and the project before retrying. Failed to revoke approval: %s",
                    *problem.message ? problem.message : "Project changed");
            cc_project_close(&stale);
        } else if (rc == 2) {
            for (size_t i = 0; i < p->n; i++) {
                if (!items[i].origins->waiting)
                    continue;
                int available = cc_any_donor(p, p->items + i, items + i, err);
                if (available < 0) {
                    rc = -1;
                    break;
                }
                if (!available) {
                    cc_fail(err, "Review changed input for %s. No approved donor remains",
                            items[i].dest);
                    break;
                }
            }
        }
    } else
        rc = cc_preflight_bound(target->root, items, p->n, target->expected, target->fd, err);
    free(items[0].origins);
    free(items);
    return rc;
}
