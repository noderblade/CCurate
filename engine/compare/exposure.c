#include "suppliers.h"
#include "ccurate/source_order.h"
#include "ccurate/review_reply.h"
#include <unistd.h>
#include "../session/usage_groups.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <time.h>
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

/* Filter keys for inclusion, never the source merge that decides survival.
 * One bit per local group tests inclusion. A second bit per row preserves
 * the exact selected alias for the detail view. */
struct population {
    uint8_t *groups, *rows;
    uint64_t pending;
};

static bool contains(const uint8_t *map, uint64_t i)
{
    return map && (map[i / 8] & (1u << (i % 8)));
}

struct collection {
    struct cc_project *p;
    struct population *sources;
    struct cc_error *err;
};

static int selected(void *ctx, const struct cc_source *s, const struct cc_entry *row,
                    const char *bucket, bool covered)
{
    struct collection *c = ctx;
    struct population *m = c->sources + (s - c->p->sources);
    (void)bucket;
    (void)covered;
    if (!row->verified) {
        ++m->pending;
        return 0;
    }
    if (!row->key.size)
        return 0;
    if (!m->groups) {
        m->groups = calloc(s->info->groups / 8 + 1, 1);
        m->rows = calloc(s->info->rows / 8 + 1, 1);
        if (!m->groups || !m->rows)
            return cc_fail(c->err, "Cannot allocate source loss selection");
    }
    uint32_t group;
    if (row->row >= s->info->rows || cc_group_ref(s->catalog, row->row, &group, c->err) ||
        group >= s->info->groups)
        return cc_fail(c->err, "Invalid source loss selection");
    m->groups[group / 8] |= 1u << (group % 8);
    m->rows[row->row / 8] |= 1u << (row->row % 8);
    return 0;
}

static int population(struct cc_project *p, struct population *sources, int n, char **args,
                      struct cc_error *err)
{
    if (n < 4 || (strcmp(args[2], "all") && strcmp(args[2], "eligible")))
        return cc_fail(err, "Specify a population with source or -, folder, eligibility and scope");
    int id = -1;
    if (strcmp(args[0], "-") && (id = cc_source_id(p, args[0])) < 0)
        return cc_fail(err, "Unknown population source");
    const char *mode = "source", *bucket = NULL;
    int start = 3;
    if (n >= 7 && !strcmp(args[3], "--bucket")) {
        mode = args[4];
        bucket = args[5];
        start = 6;
    }
    struct collection c = {p, sources, err};
    const struct cc_usage_writer writer = {&c, selected, NULL};
    return cc_usage_scoped(p, id, args[1], mode, 0, UINT64_MAX, bucket,
                           !strcmp(args[2], "eligible"), n - start, args + start, &writer, err);
}

static int remember(struct cc_source *s, const struct cc_group *group, struct example *example,
                    const uint8_t *rows, struct cc_error *err)
{
    uint64_t row, index = 0;
    do {
        if (cc_cancelled || index >= group->count ||
            cc_occurrence(s->catalog, group, index++, &row, err) || row >= s->info->rows)
            return cc_fail(err, "Cannot locate the selected occurrence");
    } while (rows && !contains(rows, row));
    example->uuid = s->uuid;
    if (cc_row(s->catalog, row, &example->entry, err)) {
        return -1;
    }
    if (!example->entry.verified || cc_key_cmp(&group->key, &example->entry.key)) {
        return cc_fail(err, "Inconsistent source occurrence in %s", s->uuid);
    }
    return 0;
}

static void print_example(FILE *out, const struct example *example, const char *type,
                          const char *plan, const char *archive)
{
    const struct cc_entry *e = &example->entry;
    char sha[129];
    cc_hex(e->key.sha512, sizeof(e->key.sha512), sha);
    fprintf(out, "%s\t%s\t%s\t%" PRIu64 "\t%s\t", plan ? "affected" : "example", type,
            sha, e->key.size, example->uuid);
    for (const unsigned char *p = (const unsigned char *)e->path; *p; p++) {
        if (*p < 32 || *p >= 127 || *p == '%') {
            fprintf(out, "%%%02X", (unsigned)*p);
        } else {
            fputc(*p, out);
        }
    }
    if (plan) {
        fprintf(out, "\t%s\t%s", plan, archive);
    }
    fputc('\n', out);
}

static struct cc_read_total read_total(struct tally t)
{
    return (struct cc_read_total){t.count, t.bytes};
}

static void loss_summary(FILE *out, const struct cc_loss_review *loss)
{
    const char *names[] = {"total", "lost", "reduced", "unaffected", "planned-lost",
                           "lost-after-plan", "verified-lost", "lost-after-verified"};
    const struct cc_read_total *values[] = {&loss->total, &loss->lost, &loss->reduced,
                                             &loss->unaffected, &loss->planned, &loss->outside,
                                             &loss->verified, &loss->exposed};
    for (size_t i = 0; i < sizeof(values) / sizeof(*values); ++i) {
        if (i == 6) {
            fprintf(out, "unverified\t%" PRIu64 "\t%" PRIu64 "\n",
                    loss->removed_pending, loss->remaining_pending);
            if (!*loss->archive) {
                fputs("archive\tunknown\n", out);
                return;
            }
            fprintf(out, "archive\t%s\t%" PRId64 "\t%" PRIu64 "\n", loss->archive,
                    loss->checked, loss->pending_ops);
        }
        fprintf(out, "%s\t%" PRIu64 "\t%" PRIu64 "\n", names[i], values[i]->count,
                values[i]->bytes);
    }
}

/* Process-private framing. No catalog addresses, escaped path text or
 * references to a live volume cross the worker boundary. */
struct loss_record {
    struct cc_key key;
    char uuid[37];
    uint8_t reduced, planned, archive;
    uint32_t length;
};

static bool save_group(FILE *stream, const struct example *row, bool reduced, bool planned,
                       enum cc_loss_archive archive)
{
    size_t length = strlen(row->entry.path);
    if (!length || length > UINT32_MAX)
        return false;
    struct loss_record record = {.key = row->entry.key, .reduced = reduced, .planned = planned,
                                 .archive = archive, .length = (uint32_t)length};
    memcpy(record.uuid, row->uuid, sizeof(record.uuid));
    return fwrite(&record, sizeof(record), 1, stream) == 1 &&
           fwrite(row->entry.path, 1, length, stream) == length;
}

/* Export can run while GTK scrolls. Its independent offset leaves the
 * display's stdio position and per-page bookmarks untouched. */
static bool read_bytes(FILE *stream, off_t *at, void *data, size_t count)
{
    if (!at)
        return fread(data, 1, count, stream) == count;
    uint8_t *bytes = data;
    while (count) {
        ssize_t got = pread(fileno(stream), bytes, count, *at);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            return false;
        *at += got;
        bytes += got;
        count -= (size_t)got;
    }
    return true;
}

static bool load_group(FILE *stream, off_t *at, struct cc_loss_row *row)
{
    struct loss_record record;
    if (!read_bytes(stream, at, &record, sizeof(record)) || !record.length ||
        record.length > 64u * 1024 * 1024 || !record.key.size || record.uuid[36] ||
        memchr(record.uuid, 0, 36) || record.reduced > 1 || record.planned > 1 ||
        record.archive > CC_LOSS_UNCOVERED)
        return false;
    char *path = malloc((size_t)record.length + 1);
    if (!path || !read_bytes(stream, at, path, record.length) || memchr(path, 0, record.length)) {
        free(path);
        return false;
    }
    path[record.length] = 0;
    *row = (struct cc_loss_row){.key = record.key, .path = path, .reduced = record.reduced,
                                .planned = record.planned, .archive = record.archive};
    memcpy(row->uuid, record.uuid, sizeof(row->uuid));
    return true;
}

bool cc_loss_read(FILE *stream, struct cc_loss_row *row)
{
    return load_group(stream, NULL, row);
}

bool cc_loss_export(FILE *stream, FILE *out, const struct cc_loss_review *loss)
{
    loss_summary(out, loss);
    off_t at = 0;
    uint64_t count = loss->lost.count + loss->reduced.count;
    for (uint64_t i = 0; i < count; ++i) {
        struct cc_loss_row row;
        if (ferror(out) || !load_group(stream, &at, &row))
            return false;
        struct example example = {.uuid = row.uuid, .entry = {.path = row.path, .key = row.key}};
        print_example(out, &example, row.reduced ? "reduced" : "lost",
                      row.planned ? "planned" : "outside",
                      row.archive == CC_LOSS_UNKNOWN ? "unknown" :
                      row.archive == CC_LOSS_VERIFIED ? "verified" : "uncovered");
        free(row.path);
    }
    char extra;
    return !ferror(out) && pread(fileno(stream), &extra, 1, at) == 0;
}

static int page_value(const char *text, uint64_t *value)
{
    char *end;
    errno = 0;
    *value = strtoull(text, &end, 10);
    return !*text || *text == '-' || *end || errno;
}

int cc_exposure(struct cc_project *p, int n, char **ids, struct cc_error *err)
{
    const char *target = NULL;
    if (ids && n >= 3 && !strcmp(ids[0], "--verify")) {
        target = ids[1];
        ids += 2;
        n -= 2;
    }
    struct cc_review_reply *reply = cc_active_job ? cc_active_job->review_reply : NULL;
    FILE *details = cc_active_job ? cc_active_job->exposure : NULL;
    uint64_t skip = 0, limit = UINT64_MAX;
    if (ids && n >= 4 && !strcmp(ids[0], "--details")) {
        if (reply)
            return cc_fail(err, "Use the full private stream for simulation details");
        if (page_value(ids[1], &skip) || page_value(ids[2], &limit)) {
            return cc_fail(err, "Choose a valid affected group page");
        }
        details = cc_output();
        n -= 3;
        ids += 3;
    }
    char **scope = NULL;
    int width = 0;
    for (int i = 0; ids && i < n; ++i) {
        if (!strcmp(ids[i], "--scope")) {
            scope = ids + i + 1;
            width = n - i - 1;
            n = i;
            break;
        }
    }
    if (n <= 0 || !ids || (size_t)n > p->count) {
        return cc_fail(err, "Choose one or more distinct sources to simulate losing");
    }
    if (check_scope(p, err)) {
        return -1;
    }
    int rc = -1;
    struct population *selection = NULL;
    bool *removed = calloc(p->count, sizeof(*removed));
    struct head *heap = calloc(p->count, sizeof(*heap));
    struct example examples[2][EXAMPLES_PER_KIND] = {0};
    struct tally all = {0}, lost = {0}, reduced = {0}, unaffected = {0};
    struct tally covered = {0}, outside = {0}, saved = {0}, exposed = {0};
    struct cc_key *keys = NULL;
    size_t nkeys = 0, pending_ops = 0, at = 0;
    time_t checked = 0;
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
    if (scope) {
        selection = calloc(p->count, sizeof(*selection));
        if (!selection) {
            cc_fail(err, "Cannot allocate population");
            goto done;
        }
        if (population(p, selection, width, scope, err))
            goto done;
    }
    if (target) {
        if (cc_archive_evidence(target, p->archive, &keys, &nkeys, &pending_ops, err)) {
            goto done;
        }
        checked = time(NULL);
    }
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        uint64_t *pending = &unresolved[removed[i]];
        uint64_t unresolved_files = selection ? selection[i].pending : s->info->unverified;
        if (UINT64_MAX - *pending < unresolved_files) {
            cc_fail(err, "Unverified counts overflow");
            goto done;
        }
        *pending += unresolved_files;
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
        bool left = false, affected = false, included = false;
        do {
            if (heap->group.key.size != key.size || !key.size) {
                cc_fail(err, "Inconsistent content length in source catalog");
                goto done;
            }
            bool lost_here = removed[heap->index];
            if (!selection || contains(selection[heap->index].groups, heap->group.index)) {
                if (!included || (lost_here && !removed[sample.index]) ||
                    (lost_here == removed[sample.index] && heap->index < sample.index))
                    sample = *heap;
                included = true;
            }
            affected |= lost_here;
            left |= !lost_here;
            if (advance(p, heap, &count, err)) {
                goto done;
            }
        } while (count && !memcmp(key.sha512, heap->group.key.sha512, sizeof(key.sha512)));
        if (!included)
            continue;
        const uint8_t *rows = selection ? selection[sample.index].rows : NULL;
        struct tally *bucket = !affected ? &unaffected : left ? &reduced : &lost;
        if (accumulate(&all, 1, key.size, err) || accumulate(bucket, 1, key.size, err)) {
            goto done;
        }
        struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = key};
        bool show = details && affected && !skip && limit;
        if (details && affected && skip) {
            skip--;
        }
        bool planned = (!left || show) && p->n && cc_covered(p, &e, 0);
        bool archived = false;
        if (target && (!left || show)) {
            while (at < nkeys && cc_key_cmp(keys + at, &key) < 0) {
                ++at;
            }
            archived = at < nkeys && !cc_key_cmp(keys + at, &key);
        }
        if (!left) {
            if ((target && accumulate(archived ? &saved : &exposed, 1, key.size, err)) ||
                accumulate(planned ? &covered : &outside, 1, key.size, err)) {
                goto done;
            }
        }
        if (show) {
            struct example row = {0};
            if (remember(&p->sources[sample.index], &sample.group, &row, rows, err)) {
                cc_entry_clear(&row.entry);
                goto done;
            }
            bool ok = true;
            if (reply)
                ok = save_group(details, &row, left, planned,
                                !target ? CC_LOSS_UNKNOWN :
                                archived ? CC_LOSS_VERIFIED : CC_LOSS_UNCOVERED);
            else
                print_example(details, &row, left ? "reduced" : "lost",
                              planned ? "planned" : "outside",
                              !target ? "unknown" : archived ? "verified" : "uncovered");
            cc_entry_clear(&row.entry);
            if (!ok || ferror(details)) {
                cc_fail(err, "Cannot write affected content groups");
                goto done;
            }
            limit--;
        } else if (!reply && !details && affected && bucket->count <= EXAMPLES_PER_KIND &&
                   remember(&p->sources[sample.index], &sample.group,
                            &examples[left][bucket->count - 1], rows, err)) {
            goto done;
        }
        if (!(all.count % 1000000)) {
            cc_progress("Simulated %" PRIu64 " distinct contents", all.count);
        }
    }
    struct cc_loss_review result = {
        .total = read_total(all), .lost = read_total(lost), .reduced = read_total(reduced),
        .unaffected = read_total(unaffected), .planned = read_total(covered),
        .outside = read_total(outside), .verified = read_total(saved), .exposed = read_total(exposed),
        .removed_pending = unresolved[1], .remaining_pending = unresolved[0],
        .checked = checked, .pending_ops = pending_ops};
    if (target)
        memcpy(result.archive, p->archive, sizeof(result.archive));
    if (reply) {
        if (details && (fflush(details) || ferror(details))) {
            cc_fail(err, "Cannot finish affected content groups");
            goto done;
        }
        reply->kind = CC_REVIEW_LOSS;
        reply->loss = result;
        memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
        rc = 0;
        goto done;
    }
    loss_summary(cc_output(), &result);
    for (size_t i = 0; i < 2; i++) {
        for (size_t j = 0; j < EXAMPLES_PER_KIND && examples[i][j].uuid; j++) {
            print_example(cc_output(), &examples[i][j], i ? "reduced" : "lost", NULL, NULL);
        }
    }
    rc = ferror(cc_output()) ? cc_fail(err, "Cannot write source loss report") : 0;
done:
    for (size_t i = 0; i < 2; i++) {
        for (size_t j = 0; j < EXAMPLES_PER_KIND; j++) {
            cc_entry_clear(&examples[i][j].entry);
        }
    }
    if (selection)
        for (size_t i = 0; i < p->count; ++i) {
            free(selection[i].groups);
            free(selection[i].rows);
        }
    free(selection);
    free(keys);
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
    bool covers, has_rejections;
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
                   const struct supply_set **group, struct cc_error *err)
{
    if (map->used == map->capacity && grow(map, err)) {
        return -1;
    }
    size_t i = hash_set(ids, n) % map->capacity;
    for (struct supply_set *set = map->slots[i]; set; set = set->next) {
        if (n == set->count && !memcmp(set->sources, ids, n * sizeof(*ids))) {
            *group = set;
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
    *group = set;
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

/* A draft may have a source-level hit whose every alias was rejected.
 * Only decode names on sources with an active rejection. Empty markers
 * always need a read of their exact originating occurrence. */
static int draft_supplier(const struct cc_project *p, const struct cc_selection *item, size_t id,
                          bool inspect_names, struct cc_error *err)
{
    struct cc_catalog *catalog = p->sources[id].catalog;
    if (!item->key.size) {
        if (id != item->source || cc_rejected(p, id, item->path))
            return 0;
        struct cc_entry e = {0};
        int rc = cc_lookup(catalog, item->path, &e, err);
        bool match = !rc && e.kind == CC_FILE && e.verified && !cc_key_cmp(&item->key, &e.key);
        cc_entry_clear(&e);
        return rc < 0 ? -1 : (int)match;
    }
    struct cc_group g;
    int found = cc_find(catalog, &item->key, &g, err);
    if (found)
        return found < 0 ? -1 : 0;
    if (!g.count || cc_key_cmp(&g.key, &item->key))
        return cc_fail(err, "Invalid supplier content reference");
    if (!inspect_names)
        return 1;
    for (uint64_t nth = 0; nth < g.count; nth++) {
        struct cc_entry e = {0};
        uint64_t row;
        if (cc_cancelled || cc_occurrence(catalog, &g, nth, &row, err) ||
            cc_row(catalog, row, &e, err) || e.kind != CC_FILE || !e.verified ||
            cc_key_cmp(&e.key, &item->key)) {
            cc_entry_clear(&e);
            return cc_fail(err, "Cancelled or inconsistent donor alias");
        }
        bool usable = !cc_rejected(p, id, e.path);
        cc_entry_clear(&e);
        if (usable)
            return 1;
    }
    return 0;
}

/* Retain a pointer to the interned set only for requested detail rows. */
struct dependency {
    const struct cc_selection *item;
    const struct supply_set *group;
};

struct page {
    struct dependency *items;
    size_t size, capacity;
    uint64_t count;
};

static int remember_dependency(struct page *page, const struct cc_queue *queue,
                               const struct cc_selection *item, const struct supply_set *group,
                               struct cc_error *err)
{
    if (queue->filter >= 0) {
        size_t i = 0;
        while (group && i < group->count && group->sources[i] != (size_t)queue->filter)
            i++;
        if (!group || i == group->count)
            return 0;
    }
    if (page->count++ < queue->offset || page->size == queue->limit)
        return 0;
    if (page->size == page->capacity) {
        size_t cap = page->capacity ? 2 * page->capacity : 32;
        if (cap <= page->capacity || cap > SIZE_MAX / sizeof(*page->items))
            return cc_fail(err, "Too many dependency rows");
        struct dependency *tmp = realloc(page->items, cap * sizeof(*page->items));
        if (!tmp)
            return cc_fail(err, "Cannot allocate dependency page");
        page->items = tmp;
        page->capacity = cap;
    }
    page->items[page->size++] = (struct dependency){item, group};
    return 0;
}

void cc_source_order_clear(struct cc_order_reply *reply)
{
    if (!reply) {
        return;
    }
    for (size_t i = 0; i < reply->length; ++i) {
        free(reply->items[i].destination);
        free(reply->items[i].suppliers);
    }
    free(reply->items);
    free(reply->donors);
    *reply = (struct cc_order_reply){0};
}

/* Preserve the producer's rank order. Eligibility sets use the original
 * project indices, which are different from indices in the sorted list. */
static int copy_order(const struct cc_project *p, const struct cc_queue *queue,
                      const struct donor *sorted, const struct page *page,
                      struct cc_order_reply *reply, struct cc_error *err)
{
    if (queue->filter >= 0) {
        memcpy(reply->source, p->sources[queue->filter].uuid, sizeof(reply->source));
    }
    if (queue->ledger_digest) {
        memcpy(reply->archive, p->archive, sizeof(reply->archive));
        memcpy(reply->ledger_digest, queue->ledger_digest, sizeof(reply->ledger_digest));
    }
    if (p->count) {
        reply->donors = calloc(p->count, sizeof(*reply->donors));
        if (!reply->donors) {
            return cc_fail(err, "Cannot allocate source ranking");
        }
    }
    reply->donor_count = p->count;
    for (size_t i = 0; i < p->count; ++i) {
        if (cc_cancelled) {
            return cc_fail(err, "Source order cancelled");
        }
        const struct donor *d = sorted + i;
        struct cc_order_donor *row = reply->donors + i;
        memcpy(row->uuid, d->source->uuid, sizeof(row->uuid));
        row->online = d->source->online;
        row->sole = read_total(d->sole);
        row->replaceable = read_total(d->replaceable);
        row->marginal = read_total(d->marginal);
        row->rank = d->rank;
        if (d->rank) {
            row->round = 1 + (d->rank - 1) / queue->slots;
            row->slot = 1 + (d->rank - 1) % queue->slots;
            reply->rounds = row->round;
        }
    }
    if (page->size) {
        reply->items = calloc(page->size, sizeof(*reply->items));
        if (!reply->items) {
            return cc_fail(err, "Cannot allocate source dependencies");
        }
    }
    for (size_t i = 0; i < page->size; ++i) {
        if (cc_cancelled) {
            return cc_fail(err, "Source order cancelled");
        }
        const struct cc_selection *item = page->items[i].item;
        const struct supply_set *group = page->items[i].group;
        struct cc_dependency *row = reply->items + reply->length++;
        row->destination = strdup(item->dest);
        if (!row->destination) {
            return cc_fail(err, "Cannot allocate dependency name");
        }
        row->bytes = item->key.size;
        memcpy(row->owner, p->sources[item->source].uuid, sizeof(row->owner));
        if (group) {
            row->suppliers = calloc(group->count, sizeof(*row->suppliers));
            if (!row->suppliers) {
                return cc_fail(err, "Cannot allocate dependency suppliers");
            }
            row->count = group->count;
            for (size_t j = 0; j < group->count; ++j) {
                memcpy(row->suppliers[j], p->sources[group->sources[j]].uuid,
                       sizeof(*row->suppliers));
            }
        }
    }
    return cc_cancelled ? cc_fail(err, "Source order cancelled") : 0;
}

static void details(const struct cc_project *p, const struct page *page)
{
    FILE *out = cc_output();
    for (size_t i = 0; i < page->size && !cc_cancelled; i++) {
        const struct cc_selection *a = page->items[i].item;
        const struct supply_set *g = page->items[i].group;
        fputs("dependency\t", out);
        for (const unsigned char *ch = (const unsigned char *)a->dest; *ch; ch++) {
            if (*ch < 32 || *ch >= 127 || *ch == '%')
                fprintf(out, "%%%02X", (unsigned)*ch);
            else
                fputc(*ch, out);
        }
        fprintf(out, "\t%" PRIu64 "\t%s\t%s\t", a->key.size, p->sources[a->source].uuid,
                !g              ? "unavailable"
                : g->count == 1 ? "sole"
                                : "replaceable");
        for (size_t j = 0; g && j < g->count; j++)
            fprintf(out, "%s%s", j ? "," : "", p->sources[g->sources[j]].uuid);
        fputc('\n', out);
    }
}

int cc_rank_sources(struct cc_project *p, const struct cc_queue *queue, struct cc_error *err)
{
    if (check_scope(p, err))
        return -1;
    struct supply_map map = {0};
    struct page page = {0};
    struct tally planned = {0}, available = {0}, offline = {0}, missing = {0};
    struct tally sole = {0}, alternatives = {0}, recorded = {0}, ready = {0}, remaining = {0};
    size_t *ids = calloc(p->count + 1, sizeof(*ids));
    struct donor *d = calloc(p->count + 1, sizeof(*d));
    int rc = -1;
    if (!ids || !d) {
        cc_fail(err, "Insufficient memory for supplier ranking");
        goto done;
    }
    for (size_t i = 0; i < p->count; i++)
        d[i].source = &p->sources[i];
    for (size_t i = 0; i < p->n_decisions; i++)
        if (p->decisions[i].kind == CC_REJECTED)
            d[p->decisions[i].source].has_rejections = true;
    for (size_t j = 0; j < p->n; j++) {
        const struct cc_selection *item =
            queue && p->by_destination ? p->by_destination[j] : p->items + j;
        if (cc_cancelled) {
            cc_fail(err, "Supplier ranking cancelled");
            goto done;
        }
        if (item->kind != CC_FILE || (!queue && !item->key.size))
            continue;
        uint64_t bytes = item->key.size;
        if (accumulate(&planned, 1, bytes, err))
            goto done;
        if (queue && queue->states) {
            uint8_t state = queue->states[item - p->items];
            if (state != CC_READ_NEEDED) {
                if (accumulate(state == CC_READ_READY ? &ready : &recorded, 1, bytes, err))
                    goto done;
                continue;
            }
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
            int usable = item->n_facts ? (int)d[i].covers
                                       : draft_supplier(p, item, i, d[i].has_rejections, err);
            if (usable < 0)
                goto done;
            if (usable) {
                ids[count++] = i;
                online |= p->sources[i].online;
                d[i].covers = false;
            }
        }
        if (accumulate(&remaining, 1, bytes, err) || accumulate(!count   ? &missing
                                                                : online ? &available
                                                                         : &offline,
                                                                1, bytes, err))
            goto done;
        const struct supply_set *group = NULL;
        if (count && (accumulate(count == 1 ? &sole : &alternatives, 1, bytes, err) ||
                      add_set(&map, ids, count, bytes, &group, err)))
            goto done;
        if (queue && remember_dependency(&page, queue, item, group, err))
            goto done;
        for (size_t i = 0; i < count; i++) {
            struct donor *source = &d[ids[i]];
            if (accumulate(&source->remaining, 1, bytes, err) ||
                accumulate(count == 1 ? &source->sole : &source->replaceable, 1, bytes, err))
                goto done;
        }
        if (!(j % 100000))
            cc_progress("Checked suppliers for %zu placements", j + 1);
    }
    if (rank_suppliers(&map, d, p->count, err))
        goto done;
    qsort(d, p->count, sizeof(*d), by_rank);
    if (queue && cc_active_job && cc_active_job->source_order) {
        struct cc_order_reply *reply = cc_active_job->source_order;
        *reply = (struct cc_order_reply){.slots = queue->slots,
                                         .offset = queue->offset,
                                         .total = page.count,
                                         .planned = read_total(planned),
                                         .recorded = read_total(recorded),
                                         .ready = read_total(ready),
                                         .remaining = read_total(remaining),
                                         .available = read_total(available),
                                         .offline = read_total(offline),
                                         .unavailable = read_total(missing),
                                         .sole = read_total(sole),
                                         .replaceable = read_total(alternatives)};
        rc = copy_order(p, queue, d, &page, reply, err);
        goto done;
    }
    report("planned", planned);
    if (queue) {
        report("recorded", recorded);
        report("ready", ready);
        report("remaining", remaining);
    }
    report("available", available);
    report("offline", offline);
    report("unavailable", missing);
    report("sole", sole);
    report("replaceable", alternatives);
    FILE *out = cc_output();
    fprintf(out, "archive\t%s\n", queue && queue->states ? p->archive : "unknown");
    if (queue) {
        size_t ranks = 0;
        while (ranks < p->count && d[ranks].rank)
            ranks++;
        fprintf(out, "order\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n", queue->slots,
                ranks ? 1 + (ranks - 1) / queue->slots : 0, page.count);
    }
    for (size_t i = 0; i < p->count; i++) {
        fprintf(out,
                "donor\t%s\t%d\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%zu\t%" PRIu64
                "\t%" PRIu64,
                d[i].source->uuid, d[i].source->online, d[i].sole.count, d[i].sole.bytes,
                d[i].replaceable.count, d[i].replaceable.bytes, d[i].rank, d[i].marginal.count,
                d[i].marginal.bytes);
        if (queue)
            fprintf(out, "\t%" PRIu64 "\t%" PRIu64,
                    d[i].rank ? 1 + (d[i].rank - 1) / queue->slots : 0,
                    d[i].rank ? 1 + (d[i].rank - 1) % queue->slots : 0);
        fputc('\n', out);
    }
    if (queue)
        details(p, &page);
    rc = fflush(out) || ferror(out) || cc_cancelled
             ? cc_fail(err, "Cannot complete supplier report")
             : 0;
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
    free(page.items);
    free(ids);
    free(d);
    return rc;
}

int cc_donors(struct cc_project *p, struct cc_error *err)
{
    return cc_rank_sources(p, NULL, err);
}
