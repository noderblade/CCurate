/* Evaluate a whole-result selection without constructing a sorted path list.
 * The UI either receives a bounded, editable set of marks or a whole scope.
 * Only an explicit plan review or confirmation stores ordinal pairs. */
#include "selection.h"
#include "../project/decisions.h"
#include "../project/portable.h"
#include "../project/results.h"
#include "../transfer/unsecured.h"
#include "internal.h"
#include "search.h"
#include "ccurate/review_reply.h"
#include <stdlib.h>
#include <string.h>

int cc_selected_search(struct cc_project *p, struct cc_search *query, int n, char **args,
                       cc_match_fn visit, void *ctx, struct cc_totals *total, struct cc_error *err)
{
    struct cc_exceptions list = {0};
    int prefix = cc_read_exceptions(p, &list, n, args, err);
    int rc = -1;
    if (prefix >= 0) {
        cc_search_omit(query, list.count ? &list : NULL);
        rc = cc_search_run(query, 0, UINT64_MAX, visit, ctx, total, err);
        cc_search_omit(query, NULL);
    }
    return cc_complete_exceptions(&list, rc, err);
}

enum { MARK_LIMIT = 512 };

struct selected {
    struct cc_exceptions exceptions;
    struct cc_project *p;
    struct cc_batch *batch;
    struct cc_review_reply *reply;
    cc_match_fn visit;
    void *ctx;
    struct cc_result_source source;
    size_t marks, bytes;
    bool whole;
};

static int remember(struct selected *s, size_t id, uint64_t row, const char *path,
                    struct cc_error *err)
{
    struct cc_batch *batch = s->batch;
    if (!batch) {
        size_t bytes = strlen(path);
        if (s->marks == MARK_LIMIT || bytes > 4 * 1024 * 1024 - s->bytes) {
            s->whole = true;
            return -1;
        }
        ++s->marks;
        s->bytes += bytes;
        if (s->reply) {
            struct cc_review_reply *reply = s->reply;
            if (!reply->marks.items) {
                reply->marks.items = calloc(MARK_LIMIT, sizeof(*reply->marks.items));
                if (!reply->marks.items)
                    return cc_fail(err, "Cannot allocate selected rows");
            }
            struct cc_review_mark *item = reply->marks.items + reply->marks.count;
            item->path = strdup(path);
            if (!item->path)
                return cc_fail(err, "Cannot retain selected path");
            memcpy(item->uuid, s->p->sources[id].uuid, sizeof(item->uuid));
            ++reply->marks.count;
            return 0;
        }
        fprintf(cc_output(), "mark\t%s\t", s->p->sources[id].uuid);
        escaped(path);
        fputc('\n', cc_output());
        return ferror(cc_output()) ? cc_fail(err, "Cannot list selected paths") : 0;
    }
    if (batch->count == SIZE_MAX)
        return cc_fail(err, "Too many results for this process");
    if (batch->count == 65536) {
        s->source.spill = cc_scratch_file();
        if (!s->source.spill || fwrite(batch->results, sizeof(*batch->results), batch->count,
                                       s->source.spill) != batch->count)
            return cc_fail(err, "Cannot stage the matching rows. Check temporary space");
        free(batch->results);
        batch->results = NULL;
    }
    struct cc_result_row ref = {id, row};
    if (s->source.spill) {
        if (fwrite(&ref, sizeof(ref), 1, s->source.spill) != 1)
            return cc_fail(err, "Cannot stage the matching rows. Check temporary space");
    } else {
        if (batch->count == batch->capacity) {
            size_t cap = batch->capacity ? 2 * batch->capacity : 256;
            struct cc_result_row *rows = realloc(batch->results, cap * sizeof(*rows));
            if (!rows)
                return cc_fail(err, "Cannot allocate the file selection");
            batch->results = rows;
            batch->capacity = cap;
        }
        batch->results[batch->count] = ref;
    }
    ++batch->count;
    return 0;
}

static int file(void *data, size_t id, const struct cc_entry *row, uint64_t paths, size_t sources,
                bool covered, struct cc_error *err)
{
    (void)paths;
    (void)sources;
    (void)covered;
    struct selected *s = data;
    if (s->batch && row->kind != CC_FILE)
        return 0;
    return remember(s, id, row->row, row->path, err);
}

static int group(void *data, size_t id, const struct cc_group *g, uint64_t paths, size_t sources,
                 struct cc_error *err)
{
    (void)paths;
    (void)sources;
    struct selected *s = data;
    struct cc_catalog *catalog = s->p->sources[id].catalog;
    uint64_t row;
    if (cc_occurrence(catalog, g, 0, &row, err))
        return -1;
    if (cc_exception_hit(&s->exceptions, id, row))
        return 0;
    if (s->batch)
        return remember(s, id, row, NULL, err);
    struct cc_entry e;
    if (cc_row(catalog, row, &e, err))
        return -1;
    int rc;
    if (!e.verified || cc_key_cmp(&g->key, &e.key))
        rc = cc_fail(err, "Invalid selected representative");
    else if (s->visit)
        rc = s->visit(s->p->sources[id].uuid, &e, 1, 1, s->ctx);
    else
        rc = remember(s, id, row, e.path, err);
    cc_entry_clear(&e);
    return rc;
}

static int walk_directory(struct selected *s, int id, char **args, bool eligible,
                          struct cc_unsecured *view, struct cc_error *err)
{
    struct cc_catalog *catalog = s->p->sources[id].catalog;
    uint64_t first, count;
    if (cc_children(catalog, args[2], &first, &count, err))
        return cc_fail(err, "Cannot read the selected folder");
    s->source.directory = true;
    for (uint64_t i = 0; i < count; ++i) {
        struct cc_entry e;
        if (cc_cancelled)
            return cc_fail(err, "Selection cancelled");
        if ((eligible || s->visit ? cc_row : cc_row_meta)(catalog, first + i, &e, err))
            return -1;
        const char *base = strrchr(e.path, '/');
        bool hit = !*args[3] || strstr(base ? base + 1 : e.path, args[3]);
        int pending = hit && eligible ? cc_filtered_entry(s->p, id, &e, view, err) : (int)hit;
        int rc = pending;
        if (pending > 0 && cc_exception_hit(&s->exceptions, id, first + i))
            rc = 0;
        else if (pending > 0)
            rc = s->visit ? s->visit(s->p->sources[id].uuid, &e, 1, 1, s->ctx)
                          : remember(s, id, first + i, e.path, err);
        cc_entry_clear(&e);
        if (rc)
            return rc;
    }
    return 0;
}

static int directory(struct selected *s, int n, char **args, struct cc_error *err)
{
    int id = cc_source_id(s->p, args[1]);
    bool unsecured = !strcmp(args[4], "unsecured");
    bool eligible = unsecured || !strcmp(args[4], "eligible");
    if (id < 0 || !s->p->sources[id].catalog || (!eligible && strcmp(args[4], "all")) ||
        (n == 7 && !unsecured))
        return cc_fail(err, "Choose an available folder and eligibility filter");
    struct cc_unsecured check = {0};
    if (n == 7)
        cc_unsecured_open(&check, s->p, id, args[5]);
    int rc = walk_directory(s, id, args, eligible, unsecured ? &check : NULL, err);
    if (!cc_unsecured_close(&check) ||
        (n == 7 && strcmp(args[6], *check.token ? check.token : "none"))) {
        s->whole = false;
        return cc_fail(err,
                       "Destination evidence changed. Refresh the folder and mark rows again.");
    }
    return rc;
}

/* An export of marked groups is a selection of representative paths. A
 * marked folder means the row itself, without recursive plan expansion. */
static int evaluate(struct selected *s, int n, char **args, struct cc_error *err)
{
    int prefix = cc_read_exceptions(s->p, &s->exceptions, n, args, err);
    if (prefix < 0)
        return -1;
    n -= prefix;
    args += prefix;
    if ((n == 5 || n == 7) && !strcmp(args[0], "directory"))
        return directory(s, n, args, err);
    if (n != 2 || strcmp(args[0], "search"))
        return cc_match_groups(s->p, n, args, group, s, err);
    struct cc_search *query = cc_search_open(s->p, args[1], err);
    if (!query)
        return -1;
    if (s->exceptions.count)
        cc_search_omit(query, &s->exceptions);
    int rc;
    if (s->visit) {
        struct cc_totals total = {0};
        rc = cc_search_run(query, 0, UINT64_MAX, s->visit, s->ctx, &total, err);
    } else
        rc = cc_search_collect(query, false, false, false, file, s, err);
    cc_search_close(query);
    return rc;
}

int cc_visit_selected(struct cc_project *p, int n, char **args, cc_match_fn visit, void *ctx,
                      struct cc_error *err)
{
    struct selected s = {.p = p, .visit = visit, .ctx = ctx};
    int rc = evaluate(&s, n, args, err);
    return cc_complete_exceptions(&s.exceptions, rc, err);
}

int cc_result_selection(struct cc_project *p, int n, char **args, struct cc_batch *batch,
                        struct cc_error *err)
{
    /* A scope either resolves in full or remains a compact whole scope.
     * Keep partial paths private until the snapshot and exclusions pass. */
    struct cc_review_reply *reply = !batch && cc_active_job ? cc_active_job->review_reply : NULL;
    struct cc_review_reply pending = {.kind = CC_REVIEW_MARKS};
    struct selected s = {.p = p, .batch = batch, .reply = reply ? &pending : NULL};
    int rc = evaluate(&s, n, args, err);
    rc = cc_complete_exceptions(&s.exceptions, rc, err);
    if (reply) {
        if (rc || s.whole)
            cc_review_reply_clear(&pending);
        if (rc && !s.whole)
            return rc;
        pending.kind = CC_REVIEW_MARKS;
        pending.marks.whole = s.whole;
        memcpy(pending.snapshot, p->snapshot, sizeof(pending.snapshot));
        *reply = pending;
        return 0;
    }
    if (s.whole) {
        fputs("whole\n", cc_output());
        return 0;
    }
    if (!rc && batch) {
        if (!batch->count)
            rc = cc_fail(err, "No regular files match this query");
        else
            rc = cc_plan_results(p, batch, &s.source, err);
    }
    if (s.source.spill)
        fclose(s.source.spill);
    return rc;
}

/* Evaluate every predicate, including status:unreviewed, against the same
 * unchanged decisions. Only new persistent labels need path storage.
 * Clearing a scope needs one bit per existing decision. */
struct bulk_review {
    struct cc_project *p;
    struct cc_error *err;
    struct cc_scratch rows;
    struct cc_decision *added;
    size_t count, capacity;
    bool unsorted;
    uint8_t *remove;
};

static int review_row(const char *uuid, struct cc_entry *row, uint64_t paths, size_t sources,
                      void *context)
{
    (void)paths;
    (void)sources;
    struct bulk_review *batch = context;
    struct cc_project *p = batch->p;
    int id = cc_source_id(p, uuid);
    if (id < 0 || cc_cancelled)
        return cc_fail(batch->err, "Batch review cancelled");
    struct cc_decision key = {.kind = CC_REVIEWED, .source = (size_t)id, .path = row->path};
    size_t at = cc_decision_position(p, &key);
    bool exists = at < p->n_decisions && !cc_decision_order(p->decisions + at, &key);
    if (batch->remove) {
        if (exists)
            batch->remove[at / 8] |= 1u << (at % 8);
        return 0;
    }
    if (exists)
        return 0;
    if (batch->count == batch->capacity) {
        if (batch->capacity > SIZE_MAX / 2 / sizeof(key))
            return cc_fail(batch->err, "Too many review decisions");
        size_t cap = batch->capacity ? 2 * batch->capacity : 256;
        struct cc_decision *list = cc_scratch_grow(&batch->rows, cap, sizeof(key));
        if (!list)
            return cc_fail(batch->err, "Cannot allocate review decisions");
        batch->added = list;
        batch->capacity = cap;
    }
    key.path = strdup(row->path);
    if (!key.path)
        return cc_fail(batch->err, "Cannot store a reviewed path");
    if (batch->count && cc_decision_order(batch->added + batch->count - 1, &key) > 0)
        batch->unsorted = true;
    batch->added[batch->count++] = key;
    return 0;
}

static int decision_order(const void *a, const void *b)
{
    return cc_decision_order(a, b);
}

/* Additions were compared against the immutable old set. Only the new
 * rows may need sorting or deduplication. Reuse an entire batch in an
 * empty project, otherwise merge backwards into the resized old table. */
static int merge_reviews(struct bulk_review *batch)
{
    struct cc_project *p = batch->p;
    struct cc_decision *rows = batch->added;
    if (batch->unsorted)
        qsort(rows, batch->count, sizeof(*rows), decision_order);
    size_t n = 0;
    for (size_t i = 0; i < batch->count; i++) {
        if (n && !cc_decision_order(rows + n - 1, rows + i))
            cc_decision_clear(rows + i);
        else
            rows[n++] = rows[i];
    }
    batch->count = n;
    if (cc_cancelled)
        return cc_fail(batch->err, "Batch review cancelled");
    if (!p->n_decisions) {
        cc_scratch_clear(&p->decision_rows);
        p->decision_rows = batch->rows;
        p->decisions = rows;
        batch->rows = (struct cc_scratch){0};
    } else {
        size_t old = p->n_decisions;
        if (n > SIZE_MAX / sizeof(*rows) - old)
            return cc_fail(batch->err, "Too many review decisions");
        struct cc_decision *all = cc_scratch_grow(&p->decision_rows, old + n, sizeof(*all));
        if (!all)
            return cc_fail(batch->err, "Cannot store the reviewed selection");
        p->decisions = all;
        while (n) {
            size_t out = old + n - 1;
            if (old && cc_decision_order(all + old - 1, rows + n - 1) > 0)
                all[out] = all[--old];
            else
                all[out] = rows[--n];
        }
    }
    p->n_decisions += batch->count;
    batch->count = 0;
    return 0;
}

static int review(struct cc_project *p, int n, char **args, bool explicit_paths,
                  struct cc_error *err)
{
    if (p->image || n < 2 || (strcmp(args[0], "on") && strcmp(args[0], "off")))
        return cc_fail(err, "Specify on or off followed by a result selection");
    struct bulk_review batch = {.p = p, .err = err};
    if (!strcmp(args[0], "off")) {
        batch.remove = calloc(p->n_decisions / 8 + 1, 1);
        if (!batch.remove)
            return cc_fail(err, "Cannot allocate the review decision map");
    }
    int rc = 0;
    if (!explicit_paths) {
        rc = cc_visit_selected(p, n - 1, args + 1, review_row, &batch, err);
    } else {
        for (int i = 1; !rc && i < n; i += 2) {
            const char *path = args[i + 1];
            int id = cc_source_id(p, args[i]);
            struct cc_entry row = {0};
            if (cc_cancelled)
                rc = cc_fail(err, "Batch review cancelled");
            else if (id < 0 || !p->sources[id].catalog || !cc_valid_path(path) ||
                     cc_lookup(p->sources[id].catalog, path, &row, err))
                rc = cc_fail(err, "Cannot locate the selected entry");
            else
                rc = review_row(args[i], &row, 1, 1, &batch);
            cc_entry_clear(&row);
        }
    }
    if (!rc && cc_cancelled)
        rc = cc_fail(err, "Batch review cancelled");
    if (!rc && batch.remove) {
        size_t keep = 0;
        for (size_t i = 0; i < p->n_decisions; ++i) {
            if (batch.remove[i / 8] & (1u << (i % 8)))
                cc_decision_clear(p->decisions + i);
            else
                p->decisions[keep++] = p->decisions[i];
        }
        p->n_decisions = keep;
    } else if (!rc && batch.count) {
        rc = merge_reviews(&batch);
    }
    for (size_t i = 0; i < batch.count; ++i)
        cc_decision_clear(batch.added + i);
    cc_scratch_clear(&batch.rows);
    free(batch.remove);
    return rc;
}

int cc_review_selected(struct cc_project *p, int n, char **args, struct cc_error *err)
{
    return review(p, n, args, false, err);
}

int cc_review_paths(struct cc_project *p, int n, char **args, struct cc_error *err)
{
    if (n < 3 || !(n % 2))
        return cc_fail(err, "Choose on or off followed by source and path pairs");
    return review(p, n, args, true, err);
}
