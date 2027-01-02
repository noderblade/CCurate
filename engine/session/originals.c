/* Rank only aliases of one planned content key. Retain the requested page
 * from the nearer end of the ranking, plus one row for tie detection. */
#include "internal.h"
#include "ccurate/originals.h"
#include "ccurate/scratch.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

void cc_origin_page_clear(struct cc_origin_page *page)
{
    if (!page)
        return;
    for (size_t i = 0; i < page->length; ++i) {
        struct cc_origin_row *item = &page->rows[i];
        free(item->dest);
        free(item->current_path);
        free(item->path);
        *item = (struct cc_origin_row){0};
    }
    free(page->selected_path);
    *page = (struct cc_origin_page){.rows = page->rows, .capacity = page->capacity};
}

struct priorities {
    size_t count;
    char rules[CC_ORIGIN_RULES][37];
};

static int priorities(struct cc_project *p, const char *input, struct priorities *r,
                      struct cc_error *err)
{
    for (;;) {
        size_t length = strcspn(input, ",");
        if (r->count == CC_ORIGIN_RULES || !length || length >= sizeof(r->rules[0])) {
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
    size_t position;
    const char *uuid, *reason[CC_ORIGIN_RULES];
    enum cc_origin_state state;
    uint64_t rank[CC_ORIGIN_RULES];
    int64_t time;
    size_t attrs;
    uint32_t mode;
    bool blocked;
};

struct page {
    struct candidate *items;
    struct cc_scratch heap, names;
    size_t used, discarded;
    size_t size, cap;
    uint64_t end, count;
    bool reverse;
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
    for (size_t i = 0; i < CC_ORIGIN_RULES; i++) {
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

static int save_row(struct cc_origin_page *reply, const struct cc_project *p,
                    const struct cc_selection *a, struct candidate *c,
                    enum cc_origin_state state, bool tied, struct cc_error *err)
{
    if (!reply->rows || reply->length >= reply->capacity)
        return cc_fail(err, "Originals exceed the supplied page");
    struct cc_origin_row *item = &reply->rows[reply->length++];
    *item = (struct cc_origin_row){.state = state, .tied = tied};
    if (reply->batch) {
        item->dest = strdup(a->dest);
        if (!item->dest)
            return cc_fail(err, "Cannot allocate output path");
        if (!c)
            return 0;
        memcpy(item->current_uuid, p->sources[a->source].uuid, sizeof(item->current_uuid));
        item->current_path = strdup(a->path);
        if (!item->current_path)
            return cc_fail(err, "Cannot allocate selected path");
    }
    item->path = strdup(c->path);
    if (!item->path)
        return cc_fail(err, "Cannot retain original path");
    memcpy(item->uuid, c->uuid, sizeof(item->uuid));
    memcpy(item->reasons, c->reason, sizeof(item->reasons));
    item->mode = c->mode & 07777u;
    item->modified = c->time;
    item->attributes = c->attrs;
    return 0;
}

static void explain(const struct candidate *c, bool tied)
{
    for (size_t i = 0; i < CC_ORIGIN_RULES && c->reason[i]; i++) {
        fprintf(cc_output(), "%s%s", i ? " / " : "", c->reason[i]);
    }
    fputs(tied ? " (tie)\n" : "\n", cc_output());
}

static int compare(const struct page *p, const struct candidate *a, const struct candidate *b)
{
    return p->reverse ? order(b, a) : order(a, b);
}

/* Keep paths in a separate arena for deep ranks. Scratch growth can move
 * both mappings. Rebind the live pointers from offsets only after success.
 * Repack before growing if replacements left more holes than live names. */
static int store_name(struct page *p, struct candidate *c, struct cc_error *err)
{
    size_t bytes = strlen(c->path) + 1;
    if (bytes > p->names.bytes - p->used) {
        if (p->discarded > p->used / 2) {
            struct cc_scratch next = {0};
            char *data = cc_scratch_grow(&next, p->names.bytes, 1);
            if (!data)
                return cc_fail(err, "Cannot compact ranking paths");
            size_t pos = 0;
            for (size_t i = 0; i < p->size; ++i) {
                struct candidate *v = p->items + i;
                size_t len = strlen(v->path) + 1;
                memcpy(data + pos, v->path, len);
                v->path = data + pos;
                v->position = pos;
                pos += len;
            }
            cc_scratch_clear(&p->names);
            p->names = next;
            p->discarded = 0;
            p->used = pos;
        }
        if (bytes > p->names.bytes - p->used) {
            size_t capacity = p->names.bytes ? p->names.bytes : 32768;
            while (capacity - p->used < bytes) {
                if (capacity > SIZE_MAX / 2)
                    return cc_fail(err, "Ranking paths exceed addressable storage");
                capacity *= 2;
            }
            char *data = cc_scratch_grow(&p->names, capacity, 1);
            if (!data)
                return cc_fail(err, "Cannot reserve ranking path storage");
            for (size_t i = 0; i < p->size; ++i)
                p->items[i].path = data + p->items[i].position;
        }
    }
    char *name = (char *)p->names.data + p->used;
    memcpy(name, c->path, bytes);
    free(c->path);
    c->path = name;
    c->position = p->used;
    p->used += bytes;
    return 0;
}

static void clear_ranking(struct page *p)
{
    if (!p->names.data)
        for (size_t i = 0; i < p->size; ++i)
            free(p->items[i].path);
    cc_scratch_clear(&p->names);
    cc_scratch_clear(&p->heap);
}

/* The least useful retained candidate is the root of a max heap. */
static void replace_top(struct page *p, struct candidate c, size_t length)
{
    size_t i = 0;
    while (2 * i + 1 < length) {
        size_t child = 2 * i + 1;
        if (child + 1 < length && compare(p, p->items + child, p->items + child + 1) < 0)
            child++;
        if (compare(p, p->items + child, &c) <= 0)
            break;
        p->items[i] = p->items[child];
        i = child;
    }
    p->items[i] = c;
}

static int retain(struct page *p, struct candidate c, struct cc_error *err)
{
    p->count++;
    if (p->size == p->end && (!p->size || compare(p, &c, p->items) >= 0)) {
        free(c.path);
        return 0;
    }
    if (p->end >= 4096 && store_name(p, &c, err)) {
        free(c.path);
        return -1;
    }
    if (p->size == p->end) {
        if (p->names.data)
            p->discarded += strlen(p->items[0].path) + 1;
        else
            free(p->items[0].path);
        replace_top(p, c, p->size);
        return 0;
    }
    if (p->size == p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 32;
        if (cap > p->end)
            cap = (size_t)p->end;
        struct candidate *next = cc_scratch_grow(&p->heap, cap, sizeof(*next));
        if (!next) {
            if (!p->names.data)
                free(c.path);
            return cc_fail(err, "Cannot allocate candidate page");
        }
        p->items = next;
        p->cap = cap;
    }
    size_t i = p->size++;
    while (i && compare(p, &c, p->items + (i - 1) / 2) > 0) {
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
    if (cc_cancelled)
        return cc_fail(err, "Origin ranking cancelled");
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
            c.state = CC_ORIGIN_REJECTED;
            c.reason[0] = "Rejected by project policy";
            c.blocked = true;
        } else if (e.meta_flags & CC_META_PARTIAL) {
            c.state = CC_ORIGIN_PARTIAL;
            c.reason[0] = "Incomplete metadata";
            c.blocked = true;
        } else {
            for (size_t i = 0; i < rules->count; i++) {
                score(&c, a->dest, rules->rules[i], i, e.btime_ns);
            }
            c.state = source == a->source && !strcmp(a->path, e.path) ? CC_ORIGIN_SELECTED
                                                                     : CC_ORIGIN_AVAILABLE;
        }
        e.path = NULL;
        cc_entry_clear(&e);
        if (retain(page, c, err))
            return -1;
    }
    return 0;
}

/* A scroll to the last few matches should not allocate every preceding
 * alias. Group headers give exact counts without reading the path lists. */
static int nearer_end(struct page *page, const struct cc_project *p, const struct cc_selection *a,
                      uint64_t offset, struct cc_error *err)
{
    uint64_t total = 0;
    for (size_t i = 0; i < p->count; ++i) {
        if (cc_cancelled)
            return cc_fail(err, "Origin ranking cancelled");
        struct cc_group g;
        int rc = cc_find(p->sources[i].catalog, &a->key, &g, err);
        if (rc < 0)
            return -1;
        if (!rc) {
            if (g.count > UINT64_MAX - total)
                return cc_fail(err, "Too many original locations");
            total += g.count;
        }
    }
    if (offset >= total)
        page->end = 0;
    else if (total - offset < page->end - 1) {
        page->reverse = true;
        page->end = total - offset + 1;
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
    struct cc_origin_page *reply = cc_active_job ? cc_active_job->origins : NULL;
    if (reply && limit > reply->capacity)
        return cc_fail(err, "Originals exceed the supplied page");
    struct page page = {.end = limit ? offset + limit + 1 : 0};
    if (offset && limit && nearer_end(&page, p, a, offset, err))
        return -1;
    int rc = -1;
    for (size_t i = 0; i < p->count; i++)
        if (collect(&page, p, a, i, &rules, err))
            goto done;
    /* Pop only the requested window and its neighbors. The prefix heap
     * yields largest first, the suffix heap smallest first. In particular
     * a deep seek does not require sorting the skipped half of a huge set. */
    size_t take = limit >= page.size ? page.size : (size_t)limit;
    if (page.size - take >= 2)
        take += 2;
    else
        take = page.size;
    size_t start = page.size - take;
    for (size_t n = page.size; n > start && n > 1; --n) {
        if (cc_cancelled) {
            cc_fail(err, "Origin ranking cancelled");
            goto done;
        }
        struct candidate top = page.items[0];
        replace_top(&page, page.items[n - 1], n - 1);
        page.items[n - 1] = top;
    }
    if (page.reverse) {
        for (size_t i = 0; i < take / 2; ++i) {
            struct candidate tmp = page.items[start + i];
            page.items[start + i] = page.items[page.size - 1 - i];
            page.items[page.size - 1 - i] = tmp;
        }
    }
    if (reply) {
        reply->offset = offset;
        reply->total = page.count;
        reply->bytes = a->key.size;
        reply->frozen = p->archive[0] && a->n_facts;
        memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
        memcpy(reply->selected_uuid, p->sources[a->source].uuid, sizeof(reply->selected_uuid));
        reply->selected_path = strdup(a->path);
        if (!reply->selected_path) {
            cc_fail(err, "Cannot allocate selected path");
            goto done;
        }
    } else {
        fprintf(cc_output(), "originals\t%" PRIu64 "\t%s\t", page.count, p->sources[a->source].uuid);
        escaped(a->path);
        fprintf(cc_output(), "\t%" PRIu64 "\n", a->key.size);
    }
    /* A suffix includes the preceding record, used only to detect ties. */
    uint64_t first = page.reverse ? start + 1 : offset;
    for (uint64_t i = first; i < page.size && i - first < limit; i++) {
        if (cc_cancelled) {
            cc_fail(err, "Origin ranking cancelled");
            goto done;
        }
        struct candidate *c = page.items + i;
        bool tied = (i && tie(c, c - 1)) || (i + 1 < page.size && tie(c, c + 1));
        if (reply) {
            if (save_row(reply, p, a, c, c->state, tied, err))
                goto done;
            continue;
        }
        fprintf(cc_output(), "origin\t%s\t", c->uuid);
        escaped(c->path);
        fprintf(cc_output(), "\t%s\t%04o\t%" PRId64 "\t%zu\t", cc_origin_name(c->state),
                c->mode & 07777u, c->time, c->attrs);
        explain(c, tied);
    }
    rc = cc_cancelled ? cc_fail(err, "Origin ranking cancelled") : 0;
    if (!rc && reply)
        reply->ready = true;
done:
    clear_ranking(&page);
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
    struct cc_origin_page *reply = cc_active_job ? cc_active_job->origins : NULL;
    if (reply) {
        if (limit > reply->capacity)
            return cc_fail(err, "Originals exceed the supplied page");
        reply->batch = true;
        reply->offset = offset;
        reply->total = p->n;
        memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
    } else
        fprintf(cc_output(), "review\t%zu\n", p->n);
    for (uint64_t i = offset; i < p->n && limit; ++i, --limit) {
        const struct cc_selection *a = p->by_destination[i];
        if (cc_cancelled) {
            return cc_fail(err, "Ranking cancelled");
        }
        if (a->kind != CC_FILE || !a->key.size) {
            enum cc_origin_state state = a->kind == CC_FILE ? CC_ORIGIN_EMPTY : CC_ORIGIN_FOLDER;
            if (reply && save_row(reply, p, a, NULL, state, false, err))
                return -1;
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
            struct candidate *c = page.items;
            bool tied = page.size > 1 && tie(c, c + 1);
            enum cc_origin_state state = p->archive[0] && a->n_facts   ? CC_ORIGIN_FROZEN
                                         : c->blocked                   ? CC_ORIGIN_BLOCKED
                                         : tied                         ? CC_ORIGIN_TIE
                                         : c->state == CC_ORIGIN_SELECTED ? CC_ORIGIN_KEEP
                                                                          : CC_ORIGIN_OFFER;
            if (reply)
                rc = save_row(reply, p, a, c, state, tied, err);
            else {
                fputs("choice\t", cc_output());
                escaped(a->dest);
                fprintf(cc_output(), "\t%s\t%s\t", cc_origin_name(state), p->sources[a->source].uuid);
                escaped(a->path);
                fprintf(cc_output(), "\t%s\t", c->uuid);
                escaped(c->path);
                fprintf(cc_output(), "\t%04o\t%" PRId64 "\t%zu\t", c->mode & 07777u, c->time,
                        c->attrs);
                explain(c, tied);
            }
        } else if (!rc) {
            rc = cc_fail(err, "Missing planned content. Validate the plan again");
        }
        clear_ranking(&page);
        if (rc) {
            return -1;
        }
    }
    if (cc_cancelled)
        return cc_fail(err, "Ranking cancelled");
    if (reply)
        reply->ready = true;
    return 0;
}
