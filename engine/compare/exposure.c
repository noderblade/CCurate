#include "ccurate/project.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

struct tally {
    uint64_t count, bytes;
};

static int accumulate(struct tally *total, uint64_t count, uint64_t bytes, struct cc_error *err)
{
    if (count > UINT64_MAX - total->count || bytes > UINT64_MAX - total->bytes) {
        return cc_fail(err, "Scope exceeds 64-bit totals");
    }
    total->count += count;
    total->bytes += bytes;
    return 0;
}

static void report(const char *key, struct tally t)
{
    fprintf(cc_output(), "%s\t%" PRIu64 "\t%" PRIu64 "\n", key, t.count, t.bytes);
}

static int check_scope(const struct cc_project *p, struct cc_error *err)
{
    if (p->missing) {
        return cc_fail(err, "Link all source catalogs before using this report");
    }
    for (size_t i = 0; i < p->count; i++) {
        if (!p->sources[i].catalog || !p->sources[i].info) {
            return cc_fail(err, "Source catalog missing: %s", p->sources[i].uuid);
        }
    }
    return cc_cancelled ? cc_fail(err, "Report cancelled") : 0;
}

/* The heap holds the first unconsumed digest from each source. A source
 * contributes exactly once even when it contains thousands of aliases. */
struct head {
    size_t index;
    uint64_t next;
    struct cc_group group;
};

static void sift(struct head *heap, size_t n, size_t at)
{
    struct head saved = heap[at];
    for (size_t child = 2 * at + 1; child < n; child = 2 * at + 1) {
        if (child + 1 < n && cc_key_cmp(&heap[child + 1].group.key, &heap[child].group.key) < 0) {
            child++;
        }
        if (cc_key_cmp(&heap[child].group.key, &saved.group.key) >= 0) {
            break;
        }
        heap[at] = heap[child];
        at = child;
    }
    heap[at] = saved;
}

static int advance(struct cc_project *p, struct head *heap, size_t *n, struct cc_error *err)
{
    struct cc_source *s = &p->sources[heap->index];
    if (heap->next == s->info->groups) {
        heap[0] = heap[--*n];
    } else {
        struct cc_key previous = heap->group.key;
        if (cc_group(s->catalog, heap->next++, &heap->group, err)) {
            return -1;
        }
        if (memcmp(previous.sha512, heap->group.key.sha512, sizeof(previous.sha512)) >= 0) {
            return cc_fail(err, "Unordered or duplicate content in %s", s->uuid);
        }
    }
    if (*n) {
        sift(heap, *n, 0);
    }
    return 0;
}

#define EXAMPLES_PER_KIND 32

struct example {
    const char *uuid;
    struct cc_entry entry;
};

static int remember(struct cc_source *s, const struct cc_group *group, struct example *example,
                    struct cc_error *err)
{
    uint64_t row;
    example->uuid = s->uuid;
    if (cc_occurrence(s->catalog, group, 0, &row, err) ||
        cc_row(s->catalog, row, &example->entry, err)) {
        return -1;
    }
    if (!example->entry.verified || cc_key_cmp(&group->key, &example->entry.key)) {
        return cc_fail(err, "Inconsistent source occurrence in %s", s->uuid);
    }
    return 0;
}

static void print_example(const struct example *example, const char *type)
{
    const struct cc_entry *e = &example->entry;
    char sha[129];
    cc_hex(e->key.sha512, sizeof(e->key.sha512), sha);
    fprintf(cc_output(), "example\t%s\t%s\t%" PRIu64 "\t%s\t", type, sha, e->key.size,
            example->uuid);
    for (const unsigned char *p = (const unsigned char *)e->path; *p; p++) {
        if (*p < 32 || *p >= 127 || *p == '%') {
            fprintf(cc_output(), "%%%02X", (unsigned)*p);
        } else {
            fputc(*p, cc_output());
        }
    }
    fputc('\n', cc_output());
}

int cc_exposure(struct cc_project *p, int n, char **ids, struct cc_error *err)
{
    if (n <= 0 || !ids || (size_t)n > p->count) {
        return cc_fail(err, "Choose one or more distinct sources to simulate losing");
    }
    if (check_scope(p, err)) {
        return -1;
    }
    int rc = -1;
    bool *removed = calloc(p->count, sizeof(*removed));
    struct head *heap = calloc(p->count, sizeof(*heap));
    struct example examples[2][EXAMPLES_PER_KIND] = {0};
    struct tally all = {0}, lost = {0}, reduced = {0}, unaffected = {0};
    struct tally covered = {0}, outside = {0};
    uint64_t unresolved[2] = {0};
    size_t count = 0;
    if (!removed || !heap) {
        cc_fail(err, "Insufficient memory for source loss simulation");
        goto done;
    }
    for (int i = 0; i < n; i++) {
        int id = cc_source_id(p, ids[i]);
        if (id < 0 || removed[id]) {
            cc_fail(err, "Unknown or repeated source UUID: %s", ids[i]);
            goto done;
        }
        removed[id] = true;
    }
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        uint64_t *pending = &unresolved[removed[i]];
        if (UINT64_MAX - *pending < s->info->unverified) {
            cc_fail(err, "Unverified counts overflow");
            goto done;
        }
        *pending += s->info->unverified;
        if (!s->info->groups) {
            continue;
        }
        struct head *h = heap + count++;
        h->index = i;
        h->next = 1;
        if (cc_group(s->catalog, 0, &h->group, err)) {
            goto done;
        }
    }
    for (size_t i = count / 2; i > 0; i--) {
        sift(heap, count, i - 1);
    }
    while (count) {
        if (cc_cancelled) {
            cc_fail(err, "Source loss simulation cancelled");
            goto done;
        }
        struct cc_key key = heap->group.key;
        struct head sample = {0};
        bool left = false, affected = false;
        do {
            if (heap->group.key.size != key.size || !key.size) {
                cc_fail(err, "Inconsistent content length in source catalog");
                goto done;
            }
            if (removed[heap->index]) {
                if (!affected || heap->index < sample.index) {
                    sample = *heap;
                }
                affected = true;
            } else {
                left = true;
            }
            if (advance(p, heap, &count, err)) {
                goto done;
            }
        } while (count && !memcmp(key.sha512, heap->group.key.sha512, sizeof(key.sha512)));
        struct tally *bucket = !affected ? &unaffected : left ? &reduced : &lost;
        if (accumulate(&all, 1, key.size, err) || accumulate(bucket, 1, key.size, err)) {
            goto done;
        }
        if (affected && bucket->count <= EXAMPLES_PER_KIND &&
            remember(&p->sources[sample.index], &sample.group, &examples[left][bucket->count - 1],
                     err)) {
            goto done;
        }
        if (!left) {
            struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = key};
            bool planned = p->n && cc_covered(p, &e, 0);
            if (accumulate(planned ? &covered : &outside, 1, key.size, err)) {
                goto done;
            }
        }
        if (!(all.count % 1000000)) {
            cc_progress("Simulated %" PRIu64 " distinct contents", all.count);
        }
    }
    report("total", all);
    report("lost", lost);
    report("reduced", reduced);
    report("unaffected", unaffected);
    report("planned-lost", covered);
    report("lost-after-plan", outside);
    fprintf(cc_output(), "unverified\t%" PRIu64 "\t%" PRIu64 "\n", unresolved[1], unresolved[0]);
    fprintf(cc_output(), "archive\tunknown\n");
    for (size_t i = 0; i < 2; i++) {
        for (size_t j = 0; j < EXAMPLES_PER_KIND && examples[i][j].uuid; j++) {
            print_example(&examples[i][j], i ? "reduced" : "lost");
        }
    }
    rc = ferror(cc_output()) ? cc_fail(err, "Cannot write source loss report") : 0;
done:
    for (size_t i = 0; i < 2; i++) {
        for (size_t j = 0; j < EXAMPLES_PER_KIND; j++) {
            cc_entry_clear(&examples[i][j].entry);
        }
    }
    free(heap);
    free(removed);
    return rc;
}

/* Aggregate identical supplier sets. The order calculation then needs one
 * subtraction per distinct set, independent of the number of aliases. */
struct supply_set {
    struct supply_set *next;
    struct tally volume;
    size_t count;
    size_t sources[];
};

struct donor {
    const struct cc_source *source;
    struct tally sole, replaceable, remaining, marginal;
    size_t rank;
    bool covers;
};

struct supply_map {
    struct supply_set **slots;
    size_t capacity, used;
};

static size_t hash_set(const size_t *sources, size_t n)
{
    size_t h = 0;
    for (size_t i = 0; i < n; i++) {
        h = (h * 65599u) ^ (sources[i] + 1);
    }
    return h;
}

static int grow(struct supply_map *map, struct cc_error *err)
{
    size_t capacity = map->capacity ? 2 * map->capacity : 64;
    if (capacity <= map->capacity) {
        return cc_fail(err, "Too many supplier combinations");
    }
    struct supply_set **slots = calloc(capacity, sizeof(*slots));
    if (!slots) {
        return cc_fail(err, "Insufficient memory for supplier combinations");
    }
    for (size_t i = 0; i < map->capacity; i++) {
        struct supply_set *set = map->slots[i];
        while (set) {
            struct supply_set *next = set->next;
            size_t index = hash_set(set->sources, set->count) % capacity;
            set->next = slots[index];
            slots[index] = set;
            set = next;
        }
    }
    free(map->slots);
    map->slots = slots;
    map->capacity = capacity;
    return 0;
}

static int add_set(struct supply_map *map, const size_t *ids, size_t n, uint64_t length,
                   struct cc_error *err)
{
    if (map->used == map->capacity && grow(map, err)) {
        return -1;
    }
    size_t i = hash_set(ids, n) % map->capacity;
    for (struct supply_set *set = map->slots[i]; set; set = set->next) {
        if (n == set->count && !memcmp(set->sources, ids, n * sizeof(*ids))) {
            return accumulate(&set->volume, 1, length, err);
        }
    }
    if (n > (SIZE_MAX - sizeof(struct supply_set)) / sizeof(*ids)) {
        return cc_fail(err, "Supplier set too large");
    }
    struct supply_set *set = malloc(sizeof(*set) + n * sizeof(*ids));
    if (!set) {
        return cc_fail(err, "Insufficient memory for supplier set");
    }
    set->next = map->slots[i];
    set->count = n;
    set->volume = (struct tally){1, length};
    memcpy(set->sources, ids, n * sizeof(*ids));
    map->slots[i] = set;
    map->used++;
    return 0;
}

static bool better(const struct donor *a, const struct donor *b)
{
    if (!b) {
        return true;
    }
    if (a->source->online != b->source->online) {
        return a->source->online;
    }
    if (!!a->sole.count != !!b->sole.count) {
        return a->sole.count != 0;
    }
    if (a->remaining.bytes != b->remaining.bytes) {
        return a->remaining.bytes > b->remaining.bytes;
    }
    if (a->remaining.count != b->remaining.count) {
        return a->remaining.count > b->remaining.count;
    }
    return strcmp(a->source->uuid, b->source->uuid) < 0;
}

static int rank_suppliers(struct supply_map *map, struct donor *donors, size_t n,
                          struct cc_error *err)
{
    for (size_t rank = 1; rank <= n; rank++) {
        if (cc_cancelled) {
            return cc_fail(err, "Supplier ranking cancelled");
        }
        size_t selected = SIZE_MAX;
        for (size_t i = 0; i < n; i++) {
            if (donors[i].remaining.count &&
                better(&donors[i], selected == SIZE_MAX ? NULL : &donors[selected])) {
                selected = i;
            }
        }
        if (selected == SIZE_MAX) {
            break;
        }
        donors[selected].rank = rank;
        donors[selected].marginal = donors[selected].remaining;
        for (size_t i = 0; i < map->capacity; i++) {
            for (struct supply_set *set = map->slots[i]; set; set = set->next) {
                if (!set->volume.count) {
                    continue;
                }
                bool hit = false;
                for (size_t j = 0; j < set->count; j++) {
                    if (set->sources[j] == selected) {
                        hit = true;
                        break;
                    }
                }
                if (!hit) {
                    continue;
                }
                for (size_t j = 0; j < set->count; j++) {
                    struct tally *remaining = &donors[set->sources[j]].remaining;
                    remaining->count -= set->volume.count;
                    remaining->bytes -= set->volume.bytes;
                }
                set->volume = (struct tally){0};
            }
        }
    }
    return 0;
}

static int by_rank(const void *x, const void *y)
{
    const struct donor *a = x, *b = y;
    if (!a->rank && !b->rank) {
        return strcmp(a->source->uuid, b->source->uuid);
    }
    if (!a->rank || !b->rank) {
        return a->rank ? -1 : 1;
    }
    return (a->rank > b->rank) - (a->rank < b->rank);
}

int cc_donors(struct cc_project *p, struct cc_error *err)
{
    if (check_scope(p, err)) {
        return -1;
    }
    struct supply_map map = {0};
    struct tally planned = {0}, available = {0}, offline = {0}, missing = {0};
    struct tally sole = {0}, alternatives = {0};
    size_t *ids = calloc(p->count + 1, sizeof(*ids));
    struct donor *d = calloc(p->count + 1, sizeof(*d));
    int rc = -1;
    if (!ids || !d) {
        cc_fail(err, "Insufficient memory for supplier ranking");
        goto done;
    }
    for (size_t i = 0; i < p->count; i++) {
        d[i].source = &p->sources[i];
    }
    for (size_t j = 0; j < p->n; j++) {
        const struct cc_selection *item = p->items + j;
        if (cc_cancelled) {
            cc_fail(err, "Supplier ranking cancelled");
            goto done;
        }
        if (item->kind != CC_FILE || !item->key.size) {
            continue;
        }
        size_t count = 0;
        bool online = false;
        /* A new matching path must not enter the supplier ranking for
         * a frozen decision. Count each usable approved source once. */
        for (uint32_t k = 0; k < item->n_facts; k++) {
            size_t id = p->stamps[item->facts[k].stamp].source;
            if (d[id].covers)
                continue;
            int usable = cc_approved_donor(p, item, k, err);
            if (usable < 0)
                goto done;
            d[id].covers = usable;
        }
        for (size_t i = 0; i < p->count; i++) {
            if (item->n_facts) {
                if (d[i].covers) {
                    ids[count++] = i;
                    online |= p->sources[i].online;
                    d[i].covers = false;
                }
                continue;
            }
            struct cc_group g;
            int found = cc_find(p->sources[i].catalog, &item->key, &g, err);
            if (found < 0) {
                goto done;
            }
            if (!found) {
                if (!g.count || cc_key_cmp(&g.key, &item->key)) {
                    cc_fail(err, "Invalid supplier content reference");
                    goto done;
                }
                ids[count++] = i;
                online |= p->sources[i].online;
            }
        }
        uint64_t bytes = item->key.size;
        if (accumulate(&planned, 1, bytes, err) || accumulate(!count   ? &missing
                                                              : online ? &available
                                                                       : &offline,
                                                              1, bytes, err)) {
            goto done;
        }
        if (!count) {
            continue;
        }
        if (accumulate(count == 1 ? &sole : &alternatives, 1, bytes, err) ||
            add_set(&map, ids, count, bytes, err)) {
            goto done;
        }
        for (size_t i = 0; i < count; i++) {
            struct donor *source = &d[ids[i]];
            if (accumulate(&source->remaining, 1, bytes, err) ||
                accumulate(count == 1 ? &source->sole : &source->replaceable, 1, bytes, err)) {
                goto done;
            }
        }
        if (!(j % 100000)) {
            cc_progress("Checked suppliers for %zu placements", j + 1);
        }
    }
    if (rank_suppliers(&map, d, p->count, err)) {
        goto done;
    }
    qsort(d, p->count, sizeof(*d), by_rank);
    report("planned", planned);
    report("available", available);
    report("offline", offline);
    report("unavailable", missing);
    report("sole", sole);
    report("replaceable", alternatives);
    fprintf(cc_output(), "archive\tunknown\n");
    for (size_t i = 0; i < p->count; i++) {
        fprintf(cc_output(),
                "donor\t%s\t%d\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%zu\t%" PRIu64
                "\t%" PRIu64 "\n",
                d[i].source->uuid, d[i].source->online, d[i].sole.count, d[i].sole.bytes,
                d[i].replaceable.count, d[i].replaceable.bytes, d[i].rank, d[i].marginal.count,
                d[i].marginal.bytes);
    }
    rc = ferror(cc_output()) ? cc_fail(err, "Cannot write supplier report") : 0;
done:
    for (size_t i = 0; i < map.capacity; i++) {
        struct supply_set *set = map.slots[i];
        while (set) {
            struct supply_set *next = set->next;
            free(set);
            set = next;
        }
    }
    free(map.slots);
    free(ids);
    free(d);
    return rc;
}
