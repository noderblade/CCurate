/* Rank only aliases of one planned content key. Keep at most the requested
 * page prefix plus one row for tie detection, even in a very large group. */
#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum { max_rules = 8 };

struct priorities {
    size_t count;
    char rules[max_rules][37];
};

static int priorities(struct cc_project *p, const char *input, struct priorities *r,
                      struct cc_error *err)
{
    for (;;) {
        size_t length = strcspn(input, ",");
        if (r->count == max_rules || !length || length >= sizeof(r->rules[0])) {
            return cc_fail(err, "Choose one to eight distinct ranking rules");
        }
        char *rule = r->rules[r->count];
        memcpy(rule, input, length);
        if (strcmp(rule, "metadata") && strcmp(rule, "name") && strcmp(rule, "path") &&
            cc_source_id(p, rule) < 0) {
            return cc_fail(err, "Choose metadata, name, path or a preferred source UUID");
        }
        for (size_t i = 0; i < r->count; i++) {
            if (!strcmp(r->rules[i], rule)) {
                return cc_fail(err, "Choose each priority once");
            }
        }
        r->count++;
        if (!input[length]) {
            return 0;
        }
        input += length + 1;
    }
}

struct candidate {
    char *path;
    const char *uuid, *state, *reason[max_rules];
    uint64_t rank[max_rules];
    int64_t time;
    size_t attrs;
    uint32_t mode;
    bool blocked;
};

struct page {
    struct candidate *items;
    size_t size, cap;
    uint64_t end, count;
};

static const char *leaf(const char *s)
{
    const char *slash = strrchr(s, '/');
    return slash ? slash + 1 : s;
}

static int order(const void *x, const void *y)
{
    const struct candidate *a = x, *b = y;
    if (a->blocked != b->blocked)
        return a->blocked ? 1 : -1;
    for (size_t i = 0; i < max_rules; i++) {
        if (a->rank[i] != b->rank[i]) {
            return a->rank[i] < b->rank[i] ? -1 : 1;
        }
    }
    int rc = strcmp(a->uuid, b->uuid);
    return rc ? rc : strcmp(a->path, b->path);
}

static bool tie(const struct candidate *a, const struct candidate *b)
{
    return !a->blocked && !b->blocked && !memcmp(a->rank, b->rank, sizeof(a->rank));
}

static void score(struct candidate *c, const char *dest, const char *rule, size_t i, int64_t birth)
{
    if (!strcmp(rule, "metadata")) {
        c->rank[i] = !c->attrs + !birth;
        c->reason[i] = c->attrs && birth ? "Attributes and birth time"
                       : c->attrs        ? "Extended attributes"
                       : birth           ? "Birth time"
                                         : "Basic metadata";
    } else if (!strcmp(rule, "name")) {
        c->rank[i] = strcmp(leaf(c->path), leaf(dest)) != 0;
        c->reason[i] = c->rank[i] ? "Different basename" : "Exact basename";
    } else if (!strcmp(rule, "path")) {
        c->rank[i] = strcmp(c->path, dest) ? strlen(c->path) : 0;
        c->reason[i] = c->rank[i] ? "Shortest path first" : "Exact destination path";
    } else {
        c->rank[i] = strcmp(c->uuid, rule) != 0;
        c->reason[i] = c->rank[i] ? "Other source" : "Preferred source";
    }
}

static void explain(const struct candidate *c, bool tied)
{
    for (size_t i = 0; i < max_rules && c->reason[i]; i++) {
        fprintf(cc_output(), "%s%s", i ? " / " : "", c->reason[i]);
    }
    fputs(tied ? " (tie)\n" : "\n", cc_output());
}

/* The worst retained candidate is the root of a max heap. */
static int retain(struct page *p, struct candidate c, struct cc_error *err)
{
    p->count++;
    if (p->size == p->end) {
        if (!p->size || order(&c, p->items) >= 0) {
            free(c.path);
            return 0;
        }
        free(p->items[0].path);
        size_t i = 0;
        while (2 * i + 1 < p->size) {
            size_t child = 2 * i + 1;
            if (child + 1 < p->size && order(p->items + child, p->items + child + 1) < 0)
                child++;
            if (order(p->items + child, &c) <= 0)
                break;
            p->items[i] = p->items[child];
            i = child;
        }
        p->items[i] = c;
        return 0;
    }
    if (p->size == p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 32;
        struct candidate *next =
            cap > SIZE_MAX / sizeof(*next) ? NULL : realloc(p->items, cap * sizeof(*next));
        if (!next) {
            free(c.path);
            return cc_fail(err, "Cannot allocate candidate page");
        }
        p->items = next;
        p->cap = cap;
    }
    size_t i = p->size++;
    while (i && order(&c, p->items + (i - 1) / 2) > 0) {
        p->items[i] = p->items[(i - 1) / 2];
        i = (i - 1) / 2;
    }
    p->items[i] = c;
    return 0;
}

static int collect(struct page *page, struct cc_project *p, const struct cc_selection *a,
                   size_t source, const struct priorities *rules, struct cc_error *err)
{
    struct cc_source *s = p->sources + source;
    struct cc_group g;
    int rc = cc_find(s->catalog, &a->key, &g, err);
    if (rc)
        return rc < 0 ? -1 : 0;
    for (uint64_t nth = 0; nth < g.count; nth++) {
        if (cc_cancelled)
            return cc_fail(err, "Origin ranking cancelled");
        struct cc_entry e = {0};
        uint64_t row;
        if (cc_occurrence(s->catalog, &g, nth, &row, err) || cc_row(s->catalog, row, &e, err) ||
            e.kind != CC_FILE || !e.verified || cc_key_cmp(&a->key, &e.key)) {
            cc_entry_clear(&e);
            return cc_fail(err, "Inconsistent alias occurrence");
        }
        struct candidate c = {.uuid = s->uuid,
                              .path = e.path,
                              .mode = e.mode,
                              .time = e.mtime_ns,
                              .attrs = e.metadata_size};
        if (cc_rejected(p, source, e.path)) {
            c.state = "rejected";
            c.reason[0] = "Rejected by project policy";
            c.blocked = true;
        } else if (e.meta_flags & CC_META_PARTIAL) {
            c.state = "partial";
            c.reason[0] = "Incomplete metadata";
            c.blocked = true;
        } else {
            for (size_t i = 0; i < rules->count; i++) {
                score(&c, a->dest, rules->rules[i], i, e.btime_ns);
            }
            c.state = source == a->source && !strcmp(a->path, e.path) ? "selected" : "available";
        }
        e.path = NULL;
        cc_entry_clear(&e);
        if (retain(page, c, err))
            return -1;
    }
    return 0;
}

int cc_originals(struct cc_project *p, char **args, struct cc_error *err)
{
    const struct cc_selection *a = cc_destination(p, args[0]);
    if (p->missing || !a || a->kind != CC_FILE || !a->key.size)
        return cc_fail(err, "Choose a nonempty planned file with all catalogs available");
    struct priorities rules = {0};
    if (priorities(p, args[1], &rules, err)) {
        return -1;
    }
    uint64_t offset, limit;
    if (cc_decimal(args[2], &offset) || cc_decimal(args[3], &limit) || limit >= UINT64_MAX - offset)
        return cc_fail(err, "Invalid origins page");
    struct page page = {.end = limit ? offset + limit + 1 : 0};
    int rc = -1;
    for (size_t i = 0; i < p->count; i++)
        if (collect(&page, p, a, i, &rules, err))
            goto done;
    if (page.size > 1)
        qsort(page.items, page.size, sizeof(*page.items), order);
    fprintf(cc_output(), "originals\t%" PRIu64 "\t%s\t", page.count, p->sources[a->source].uuid);
    escaped(a->path);
    fprintf(cc_output(), "\t%" PRIu64 "\n", a->key.size);
    for (uint64_t i = offset; i < page.size && i < offset + limit; i++) {
        struct candidate *c = page.items + i;
        bool tied = (i && tie(c, c - 1)) || (i + 1 < page.size && tie(c, c + 1));
        fprintf(cc_output(), "origin\t%s\t", c->uuid);
        escaped(c->path);
        fprintf(cc_output(), "\t%s\t%04o\t%" PRId64 "\t%zu\t", c->state, c->mode & 07777u, c->time,
                c->attrs);
        explain(c, tied);
    }
    rc = 0;
done:
    for (size_t i = 0; i < page.size; i++)
        free(page.items[i].path);
    free(page.items);
    return rc;
}

/* Bound memory independently of the size of the selected plan or alias sets.
 * The runner up is enough to detect an ambiguous highest-ranked original. */
int cc_review_originals(struct cc_project *p, char **args, struct cc_error *err)
{
    struct priorities rules = {0};
    uint64_t offset, limit;
    if (priorities(p, args[0], &rules, err)) {
        return -1;
    }
    if (p->missing || cc_decimal(args[1], &offset) || cc_decimal(args[2], &limit)) {
        return cc_fail(err, "Review requires the source catalogs and a valid page");
    }
    fprintf(cc_output(), "review\t%zu\n", p->n);
    for (uint64_t i = offset; i < p->n && limit; ++i, --limit) {
        const struct cc_selection *a = p->by_destination[i];
        if (cc_cancelled) {
            return cc_fail(err, "Ranking cancelled");
        }
        if (a->kind != CC_FILE || !a->key.size) {
            continue;
        }
        struct page page = {.end = 2};
        int rc = 0;
        for (size_t j = 0; !rc && j < p->count; j++) {
            rc = collect(&page, p, a, j, &rules, err);
        }
        if (!rc && page.size > 1) {
            qsort(page.items, page.size, sizeof(*page.items), order);
        }
        if (!rc && page.size) {
            const struct candidate *c = page.items;
            bool tied = page.size > 1 && tie(c, c + 1);
            const char *state = p->archive[0] && a->n_facts     ? "frozen"
                                : c->blocked                    ? "blocked"
                                : tied                          ? "tie"
                                : !strcmp(c->state, "selected") ? "keep"
                                                                : "offer";
            fputs("choice\t", cc_output());
            escaped(a->dest);
            fprintf(cc_output(), "\t%s\t%s\t", state, p->sources[a->source].uuid);
            escaped(a->path);
            fprintf(cc_output(), "\t%s\t", c->uuid);
            escaped(c->path);
            fprintf(cc_output(), "\t%04o\t%" PRId64 "\t%zu\t", c->mode & 07777u, c->time, c->attrs);
            explain(c, tied);
        } else if (!rc) {
            rc = cc_fail(err, "Missing planned content. Validate the plan again");
        }
        for (size_t j = 0; j < page.size; j++) {
            free(page.items[j].path);
        }
        free(page.items);
        if (rc) {
            return -1;
        }
    }
    return 0;
}
