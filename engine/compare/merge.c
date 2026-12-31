#include "ccurate/project.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

struct cursor {
    struct cc_source *s;
    struct cc_group current;
    uint64_t next;
    bool valid;
};
struct total {
    uint64_t groups, bytes;
};

static int merge_next(struct cursor *c, struct cc_error *err)
{
    c->valid = c->next < c->s->info->groups;
    return c->valid ? cc_group(c->s->catalog, c->next++, &c->current, err) : 0;
}
static void add(struct total *sum, uint64_t size)
{
    sum->groups++;
    sum->bytes += size;
}
static void print_total(struct total t)
{
    fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\n", t.groups, t.bytes);
}

/* Exact merge over independent streams. A cursor only advances if it
 * contributed to this key. Unrelated local row positions never line up. */
static int merge(struct cc_project *p, int n, char **ids, uint64_t offset, uint64_t limit,
                 cc_match_fn visit, void *context, struct cc_error *err)
{
    size_t count = n ? (size_t)n : p->count;
    if (count > p->count || count > 4096)
        return cc_fail(err, "Invalid comparison size");
    struct cursor *c = calloc(count + 1, sizeof(*c));
    struct total *pairs = calloc(count * count + 1, sizeof(*pairs));
    struct total *buckets = calloc(count + 1, sizeof(*buckets));
    struct total *paths = NULL, all = {0}, outside = {0}, only = {0};
    size_t length = 0, *members = calloc(count + 1, sizeof(*members));
    uint64_t pending = 0;
    int rc = -1;
    if (!c || !pairs || !buckets || !members)
        goto oom;
    for (size_t i = 0; i < count; i++) {
        int id = n ? cc_source_id(p, ids[i]) : (int)i;
        if (id < 0 || !p->sources[id].catalog) {
            cc_fail(err, "Comparison incomplete: locate missing catalog first");
            goto done;
        }
        c[i].s = p->sources + id;
        for (size_t j = 0; j < i; j++)
            if (c[i].s == c[j].s) {
                cc_fail(err, "Source selected twice");
                goto done;
            }
        pending += c[i].s->info->unverified;
        if (merge_next(c + i, err))
            goto done;
    }
    for (;;) {
        if (cc_cancelled) {
            cc_fail(err, "Cancelled");
            goto done;
        }
        struct cc_key *min = NULL;
        for (size_t i = 0; i < count; i++)
            if (c[i].valid && (!min || cc_key_cmp(&c[i].current.key, min) < 0))
                min = &c[i].current.key;
        if (!min || (visit && !limit))
            break;
        struct cc_group first = {0};
        struct cc_key key = *min;
        uint64_t occurrences = 0;
        size_t k = 0;
        for (size_t i = 0; i < count; i++) {
            if (!c[i].valid || memcmp(c[i].current.key.sha512, key.sha512, 64))
                continue;
            if (c[i].current.key.size != key.size) {
                cc_fail(err, "Length mismatch for the same SHA-512");
                goto done;
            }
            if (!k && visit)
                first = c[i].current;
            occurrences += c[i].current.count;
            for (size_t j = 0; j < k; j++)
                add(pairs + members[j] * count + i, key.size);
            members[k++] = i;
            if (merge_next(c + i, err))
                goto done;
        }
        if (visit) {
            if (offset) {
                offset--;
                continue;
            }
            struct cc_source *s = c[members[0]].s;
            uint64_t row;
            struct cc_entry e = {0};
            if (cc_occurrence(s->catalog, &first, 0, &row, err) || cc_row(s->catalog, row, &e, err))
                goto done;
            int stop = visit(s->uuid, &e, occurrences, k, context);
            cc_entry_clear(&e);
            if (stop)
                goto done;
            --limit;
            continue;
        }
        if (UINT64_MAX - all.bytes < key.size) {
            cc_fail(err, "Scope exceeds 64-bit totals");
            goto done;
        }
        add(&all, key.size);
        add(buckets + k, key.size);
        if (occurrences >= length) {
            size_t cap = occurrences + 16;
            if (cap > SIZE_MAX / sizeof(*paths))
                goto oom;
            struct total *tmp = realloc(paths, cap * sizeof(*paths));
            if (!tmp)
                goto oom;
            memset(tmp + length, 0, (cap - length) * sizeof(*tmp));
            paths = tmp;
            length = cap;
        }
        add(paths + occurrences, key.size);
        struct cc_entry e = {.key = key, .verified = true, .kind = CC_FILE};
        if (!cc_covered(p, &e, 0)) {
            add(&outside, key.size);
            if (k == 1)
                add(&only, key.size);
        }
        if (k > 1)
            for (size_t j = 0; j < k; j++)
                add(&pairs[members[j] * (count + 1)], key.size);
    }
    if (visit) {
        rc = 0;
        goto done;
    }
    fprintf(cc_output(), "total");
    print_total(all);
    for (size_t i = 0; i < count; i++)
        for (size_t j = i + 1; j < count; j++) {
            fprintf(cc_output(), "pair\t%s\t%s", c[i].s->uuid, c[j].s->uuid);
            print_total(pairs[i * count + j]);
        }
    for (size_t i = 1; i <= count; i++) {
        fprintf(cc_output(), "bucket\t%zu", i);
        print_total(buckets[i]);
    }
    for (size_t i = 1; i < length; i++)
        if (paths[i].groups) {
            fprintf(cc_output(), "paths\t%zu", i);
            print_total(paths[i]);
        }
    for (size_t i = 0; i < count; i++) {
        fprintf(cc_output(), "shared\t%s", c[i].s->uuid);
        print_total(pairs[i * (count + 1)]);
    }
    fprintf(cc_output(), "outside");
    print_total(outside);
    fprintf(cc_output(), "single-outside");
    print_total(only);
    fprintf(cc_output(), "unverified\t%" PRIu64 "\n", pending);
    rc = 0;
    goto done;
oom:
    cc_fail(err, "Out of memory");
done:
    free(c);
    free(pairs);
    free(buckets);
    free(paths);
    free(members);
    return rc;
}

int cc_compare(struct cc_project *p, int n, char **ids, struct cc_error *err)
{
    return merge(p, n, ids, 0, 0, NULL, NULL, err);
}
int cc_content(struct cc_project *p, uint64_t offset, uint64_t limit, cc_match_fn visit,
               void *context, struct cc_error *err)
{
    return merge(p, 0, NULL, offset, limit, visit, context, err);
}
