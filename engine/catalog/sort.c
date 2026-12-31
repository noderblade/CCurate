#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "private.h"

#include <errno.h>
#include <stdlib.h>

/* Sorted scratch runs use the native ABI and never leave the process.
 * One scratch descriptor and buffered positional reads suffice for all runs. */
#define CC_BATCH 256u
struct run {
    uint64_t cursor, end;
    unsigned index, n;
    struct cc_item batch[CC_BATCH];
    struct cc_sort *source;
    struct cc_group current;
    uint64_t next;
};

static int compare_items(const void *a, const void *b)
{
    const struct cc_item *x = a, *y = b;
    int cmp = memcmp(x->key.sha512, y->key.sha512, 64);
    return cmp ? cmp : (x->row > y->row) - (x->row < y->row);
}

static int spill(struct cc_builder *b, struct cc_error *err)
{
    struct cc_sort *s = &b->sort;
    if (!s->file) {
        s->file = cc_catalog_scratch(b);
    }
    qsort(s->items, s->n, sizeof(*s->items), compare_items);
    if (!s->file || fwrite(s->items, sizeof(*s->items), s->n, s->file) != s->n) {
        return cc_fail(err, "Cannot spill sorted catalog run: %s", strerror(errno));
    }
    s->n = 0;
    return 0;
}

int cc_sort_push(struct cc_builder *b, const struct cc_key *key, uint32_t row, struct cc_error *err)
{
    struct cc_sort *s = &b->sort;
    if (!s->items) {
        s->items = malloc(CC_SORT_COUNT * sizeof(*s->items));
        if (!s->items) {
            return cc_fail(err, "Cannot allocate sort buffer");
        }
    }
    s->items[s->n++] = (struct cc_item){.key = *key, .row = row};
    ++s->total;
    return s->n == CC_SORT_COUNT ? spill(b, err) : 0;
}

/* cc_retain_begin verified the complete correspondence between the
 * occurrence lists and each row's reverse link. Follow just the sequential
 * lists here and use the monotonic old-to-new map to drop changed paths. */
static int refill_retained(struct run *r, struct cc_error *err)
{
    struct cc_catalog *old = r->source->retained;
    r->index = r->n = 0;
    while (r->n < CC_BATCH) {
        if (cc_cancelled)
            return cc_fail(err, "Catalog merge cancelled");
        struct cc_group *g = &r->current;
        if (r->next == g->count) {
            if (r->cursor == r->end)
                break;
            if (cc_group(old, r->cursor++, g, err))
                return -1;
            r->next = 0;
        }
        uint32_t row = (uint32_t)g->locator;
        if (g->locator >> 32) {
            const uint8_t *p = cc_page_read(old, CC_POST, (uint64_t)row + r->next, err);
            if (!p)
                return -1;
            row = cc_get32(p);
        }
        ++r->next;
        if (row >= old->info.rows)
            return cc_fail(err, "Invalid retained digest reference");
        row = r->source->positions[row];
        if (row != CC_ROW_NONE)
            r->batch[r->n++] = (struct cc_item){.key = g->key, .row = row};
    }
    return 0;
}

static int refill(FILE *f, struct run *r, struct cc_error *err)
{
    if (r->source)
        return refill_retained(r, err);
    uint64_t left = r->end - r->cursor;
    r->n = left < CC_BATCH ? (unsigned)left : CC_BATCH;
    r->index = 0;
    if (!r->n)
        return 0;
    if (cc_read_at(fileno(f), r->batch, r->n * sizeof(*r->batch), r->cursor * sizeof(*r->batch),
                   err)) {
        return -1;
    }
    r->cursor += r->n;
    return 0;
}

static int earlier(const struct run *a, const struct run *b)
{
    return compare_items(&a->batch[a->index], &b->batch[b->index]) < 0;
}

static void sift(struct run **heap, unsigned n, unsigned i)
{
    struct run *r = heap[i];
    while (2 * i + 1 < n) {
        unsigned j = i * 2 + 1;
        if (j + 1 < n && earlier(heap[j + 1], heap[j])) {
            j++;
        }
        if (!earlier(heap[j], r)) {
            break;
        }
        heap[i] = heap[j];
        i = j;
    }
    heap[i] = r;
}

struct merge {
    FILE *fences, *posts;
    uint8_t page[CC_PAGE];
    struct cc_key key;
    uint32_t *ids, n, capacity;
};

static int write_word(FILE *fp, uint32_t n)
{
    uint8_t p[4];
    cc_put32(p, n);
    return fwrite(p, 1, 4, fp) == 4 ? 0 : -1;
}

/* Small singletons need no posting list. Pairs have implicit arity.
 * Larger sizes escape to the same posting stream with a full-width length. */
static int emit_group(struct cc_builder *b, struct merge *m, struct cc_error *err)
{
    uint64_t *posts = &b->disk.section[CC_POST].count;
    uint64_t i = b->info.groups, size = m->key.size;
    unsigned slot = (unsigned)(i % 56);
    uint8_t *p = m->page + CC_HEADER;
    uint32_t ref = m->ids[0];
    if (m->n > 1 || size > UINT32_MAX) {
        unsigned tag = size > UINT32_MAX ? 3 : m->n == 2 ? 1 : 2;
        ref = (tag << 30) | (uint32_t)*posts;
        *posts += (uint64_t)m->n + (tag >= 2) + 2 * (tag == 3);
        if (*posts >= CC_LIMIT) {
            return cc_fail(err, "Catalog posting limit exceeded");
        }
        if ((tag == 3 && (write_word(m->posts, (uint32_t)size) ||
                          write_word(m->posts, (uint32_t)(size >> 32)))) ||
            (tag >= 2 && write_word(m->posts, m->n))) {
            return cc_fail(err, "Cannot write posting header");
        }
        for (uint32_t j = 0; j < m->n; ++j) {
            if (write_word(m->posts, m->ids[j])) {
                return cc_fail(err, "Cannot write posting list");
            }
        }
    }
    if (!slot) {
        memset(m->page, 0, sizeof(m->page));
        if (fwrite(m->key.sha512, 1, 8, m->fences) != 8) {
            return cc_fail(err, "Cannot write digest fence");
        }
        b->disk.section[CC_FENCE].count++;
    }
    memcpy(p + 64 * slot, m->key.sha512, 64);
    cc_put32(p + 56 * 64 + slot * 4, (uint32_t)size);
    cc_put32(p + 56 * 68 + slot * 4, ref);
    b->info.groups++;
    b->info.unique_bytes += size;
    m->n = 0;
    return slot != 55 ? 0 : cc_page_write(b->dest, m->page, CC_DIGEST, i / 56, b->disk.tag, err);
}

static int merge_runs(struct cc_builder *b, struct merge *m, struct run **heap, unsigned n,
                      struct cc_error *err)
{
    for (unsigned j = n / 2; j > 0; j--) {
        sift(heap, n, j - 1);
    }
    while (n) {
        struct run *r = heap[0];
        struct cc_item *item = &r->batch[r->index];
        if (cc_cancelled) {
            return cc_fail(err, "Catalog build cancelled");
        }
        if (m->n && memcmp(m->key.sha512, item->key.sha512, 64) && emit_group(b, m, err)) {
            return -1;
        }
        if (!m->n) {
            m->key = item->key;
        } else if (item->key.size != m->key.size) {
            return cc_fail(err, "SHA-512 matched but byte lengths differ");
        }
        if (m->n == m->capacity) {
            m->capacity = m->capacity ? 2 * m->capacity : 16;
            void *ids = realloc(m->ids, m->capacity * sizeof(*m->ids));
            if (!ids) {
                return cc_fail(err, "Cannot allocate posting list");
            }
            m->ids = ids;
        }
        m->ids[m->n++] = item->row;
        b->refs[item->row].id = (uint32_t)b->info.groups;
        if (++r->index == r->n) {
            if (refill(b->sort.file, r, err))
                return -1;
            if (!r->n) {
                heap[0] = heap[--n];
            }
        }
        if (n) {
            sift(heap, n, 0);
        }
    }
    if (m->n && emit_group(b, m, err)) {
        return -1;
    }
    b->disk.section[CC_DIGEST].count = b->info.groups;
    if (b->info.groups % 56 &&
        cc_page_write(b->dest, m->page, CC_DIGEST, b->info.groups / 56, b->disk.tag, err)) {
        return -1;
    }
    if (cc_write_section(b, m->fences, CC_FENCE, err)) {
        return -1;
    }
    return cc_write_section(b, m->posts, CC_POST, err);
}

int cc_sort_build(struct cc_builder *b, struct cc_error *err)
{
    struct cc_sort *s = &b->sort;
    bool retained = s->retained && s->retained->info.groups;
    if (!s->total && !retained) {
        return 0;
    }
    if ((s->n && spill(b, err)) || (s->file && fflush(s->file))) {
        return cc_fail(err, "Cannot flush digest runs");
    }
    free(s->items);
    s->items = NULL;
    unsigned n = (unsigned)cc_div_up(s->total, CC_SORT_COUNT);
    struct run *runs = calloc(n + retained, sizeof(*runs));
    struct run **heap = calloc(n + retained, sizeof(*heap));
    struct merge m = {.fences = cc_catalog_scratch(b),
                      .posts = cc_catalog_scratch(b)};
    int rc = -1;
    if (!runs || !heap || !m.fences || !m.posts) {
        cc_fail(err, "Cannot allocate merge scratch");
        goto done;
    }
    for (unsigned j = 0; j < n; ++j) {
        struct run *r = heap[j] = &runs[j];
        r->cursor = j * CC_SORT_COUNT;
        r->end = r->cursor + CC_SORT_COUNT;
        if (r->end > s->total) {
            r->end = s->total;
        }
        if (refill(s->file, r, err)) {
            goto done;
        }
    }
    if (retained) {
        struct run *r = runs + n;
        r->source = s;
        r->end = s->retained->info.groups;
        if (refill_retained(r, err))
            goto done;
        if (r->n)
            heap[n++] = r;
    }
    rc = merge_runs(b, &m, heap, n, err);
done:
    free(m.ids);
    free(heap);
    free(runs);
    if (m.fences) {
        fclose(m.fences);
    }
    if (m.posts) {
        fclose(m.posts);
    }
    return rc;
}
