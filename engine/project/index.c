#include "portable.h"
#include "approval.h"
#include "decisions.h"
#include <stdlib.h>
#include <string.h>

bool cc_under(const char *root, const char *path)
{
    if (!root || !*root || !path)
        return false;
    size_t n = strlen(root);
    return !strncmp(root, path, n) && (root[n - 1] == '/' || !path[n] || path[n] == '/');
}

/* Index values are one-based offsets valid only during this load. Probe by the
 * digest prefix, verify every candidate against the entire approved key. */
size_t cc_slot_for(struct cc_project *p, const struct cc_key *key)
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

int cc_index_item(struct cc_project *p, size_t i, struct cc_error *err)
{
    const struct cc_selection *a = &p->items[i];
    if (a->source == CC_NO_SOURCE) {
        return 0;
    }
    size_t pos;
    if (a->kind == CC_FILE && a->key.size) {
        pos = cc_slot_for(p, &a->key);
        if (p->index[pos])
            return cc_fail(err, "Duplicate content in plan");
    } else {
        /* Multiple placements of an empty file may share one coverage entry. */
        pos = path_slot(p, a->source, a->kind, a->path, a->key.size);
    }
    p->index[pos] = i + 1;
    return 0;
}

int cc_reindex(struct cc_project *p, struct cc_error *err)
{
    size_t slots = 16;
    while (slots / 2 <= p->n) {
        if (slots > SIZE_MAX / 2)
            return cc_fail(err, "Plan index exceeds the address space");
        slots *= 2;
    }
    if (slots == p->slots && p->index) {
        memset(p->index, 0, slots * sizeof(*p->index));
    } else {
        struct cc_scratch next = {0};
        size_t *table = cc_scratch_table(&next, slots, sizeof(*table));
        if (!table)
            return cc_fail(err, "Cannot allocate plan index");
        cc_scratch_clear(&p->key_table);
        p->key_table = next;
        p->index = table;
        p->slots = slots;
    }
    for (size_t i = 0; i < p->n; i++) {
        if (!(i % 4096) && cc_cancelled)
            return cc_fail(err, "Plan indexing cancelled");
        if (cc_index_item(p, i, err))
            return -1;
    }
    return 0;
}

const struct cc_selection *cc_covering_item(struct cc_project *p, const struct cc_entry *e,
                                            size_t source)
{
    if (!p->n || (e->kind != CC_DIR && !(e->kind == CC_FILE && e->verified)))
        return NULL;
    size_t slot = e->kind == CC_FILE && e->key.size
                      ? cc_slot_for(p, &e->key)
                      : path_slot(p, source, e->kind, e->path, e->key.size);
    return p->index[slot] ? &p->items[p->index[slot] - 1] : NULL;
}

bool cc_covered(struct cc_project *p, const struct cc_entry *e, size_t source)
{
    return cc_covering_item(p, e, source) != NULL;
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

/* Build only the destination order when the content/path index already
 * tracks every placement. Appends update it as they go. A rename keeps
 * the source, path and digest keys at exactly the same ordinals. */
int cc_check_destinations(struct cc_project *p, struct cc_batch *batch, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot rebuild a shared query view");
    p->planned_bytes = 0;
    p->by_destination = NULL;
    /* Same-sized edits can repopulate the existing table in place. */
    if (p->destination_order.bytes / sizeof(*p->by_destination) != p->n)
        cc_scratch_clear(&p->destination_order);
    if (!p->n)
        return 0;
    struct cc_selection **order = cc_scratch_grow(&p->destination_order, p->n, sizeof(*order));
    if (!order)
        return cc_fail(err, "Cannot allocate plan validation");
    bool sorted = true;
    for (size_t i = 0; i < p->n; i++) {
        order[i] = p->items + i;
        if (order[i]->kind == CC_FILE) {
            if (order[i]->key.size > UINT64_MAX - p->planned_bytes) {
                cc_scratch_clear(&p->destination_order);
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
        cc_scratch_clear(&p->destination_order);
    else
        p->by_destination = order;
    return rc;
}

int cc_plan_check(struct cc_project *p, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot rebuild a shared query view");
    if (cc_reindex(p, err))
        return -1;
    return cc_check_destinations(p, NULL, err);
}

int cc_subject_order(const struct cc_decision *a, const struct cc_decision *b)
{
    if (a->kind != b->kind)
        return a->kind < b->kind ? -1 : 1;
    if (!!a->key != !!b->key)
        return a->key ? 1 : -1;
    if (a->key)
        return cc_key_cmp(a->key, b->key);
    if (a->source != b->source)
        return a->source < b->source ? -1 : 1;
    return cc_path_order(a->path, b->path);
}

int cc_decision_order(const struct cc_decision *a, const struct cc_decision *b)
{
    int cmp = cc_subject_order(a, b);
    return cmp ? cmp : strcmp(a->name ? a->name : "", b->name ? b->name : "");
}

size_t cc_decision_position(const struct cc_project *p, const struct cc_decision *key)
{
    size_t lo = 0, hi = p->n_decisions;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (cc_decision_order(p->decisions + mid, key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* No stored rejection can be nested under another rejection. Only an
 * exact or immediately preceding entry can cover the requested path. */
const char *cc_rejection(const struct cc_project *p, size_t source, const char *path)
{
    struct cc_decision key = {.source = source, .path = (char *)path, .kind = CC_REJECTED};
    size_t i = cc_decision_position(p, &key);
    if (i < p->n_decisions && !cc_subject_order(&key, p->decisions + i))
        return p->decisions[i].path;
    if (!i)
        return NULL;
    const struct cc_decision *d = p->decisions + i - 1;
    return d->kind == CC_REJECTED && d->source == source && cc_under(d->path, path)
               ? d->path : NULL;
}

bool cc_rejected(const struct cc_project *p, size_t source, const char *path)
{
    return p->n_decisions && cc_rejection(p, source, path);
}

void cc_decision_clear(struct cc_decision *d)
{
    free(d->key);
    free(d->path);
    free(d->name);
    *d = (struct cc_decision){0};
}

/* An approval can move between a placement and an inverse. Never grow
 * a live block in place: remapping would invalidate those pointers.
 * A very large alias group gets one contiguous span of its own. */
struct cc_fact *cc_fact_rows(struct cc_project *p, uint32_t count)
{
    enum { initial_rows = 64, max_rows = 1u << 19 };
    if (!count || p->image)
        return NULL;
    struct cc_fact_block *head = p->fact_blocks;
    size_t capacity = head ? head->rows.bytes / sizeof(struct cc_fact) : 0;
    if (!head || count > capacity - head->used) {
        size_t rows = initial_rows;
        if (head)
            rows = capacity < max_rows / 4 ? 4 * capacity : max_rows;
        if (count > rows)
            rows = count;
        struct cc_fact_block *block = calloc(1, sizeof(*block));
        if (!block || !cc_scratch_table(&block->rows, rows, sizeof(struct cc_fact))) {
            free(block);
            return NULL;
        }
        block->next = head;
        p->fact_blocks = head = block;
    }
    struct cc_fact *facts = (struct cc_fact *)head->rows.data + head->used;
    head->used += count;
    return facts;
}

void cc_drop_facts(struct cc_selection *a)
{
    for (uint32_t i = 0; i < a->n_facts; i++) {
        free(a->facts[i].alias);
        free(a->facts[i].metadata);
    }
    a->facts = NULL;
    a->n_facts = 0;
}

void cc_release_delta(struct cc_delta *d)
{
    if (d->saved)
        for (size_t i = 0; i < d->n; i++) {
            cc_drop_facts(&d->saved[i]);
            free(d->saved[i].path);
            free(d->saved[i].dest);
        }
    free(d->from);
    free(d->to);
    cc_scratch_clear(&d->ranges);
    cc_scratch_clear(&d->saved_rows);
    *d = (struct cc_delta){0};
}

void cc_forget(struct cc_project *p)
{
    struct cc_history *history = &p->history;
    while (history->count)
        cc_release_delta(&history->edits[--history->count]);
    history->cursor = 0;
}

void cc_project_release(struct cc_project *p)
{
    cc_forget(p);
    for (size_t i = 0; i < p->n_decisions; i++)
        cc_decision_clear(&p->decisions[i]);
    cc_scratch_clear(&p->decision_rows);
    free(p->location);
    free(p->name);
    free(p->layout);
    free(p->notes);
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (s->catalog)
            cc_catalog_close(s->catalog);
        free(s->uuid);
        free(s->token);
        free(s->file);
        free(s->saved_binding);
        free(s->binding);
        free(s->label);
    }
    free(p->sources);
    for (size_t i = 0; i < p->n_stamps; i++) {
        free(p->stamps[i].label);
        free(p->stamps[i].root);
        free(p->stamps[i].token);
    }
    free(p->stamps);
    for (size_t i = 0; i < p->n; i++) {
        cc_drop_facts(&p->items[i]);
        free(p->items[i].path);
        free(p->items[i].dest);
    }
    cc_scratch_clear(&p->placements);
    cc_scratch_clear(&p->destination_order);
    cc_scratch_clear(&p->key_table);
    while (p->fact_blocks) {
        struct cc_fact_block *block = p->fact_blocks;
        p->fact_blocks = block->next;
        cc_scratch_clear(&block->rows);
        free(block);
    }
    *p = (struct cc_project){0};
}
