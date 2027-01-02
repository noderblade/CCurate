#include "ccurate/review_reply.h"
#include "internal.h"
#include <stdlib.h>
#include <string.h>

void cc_review_reply_clear(struct cc_review_reply *reply)
{
    if (!reply)
        return;
    if (reply->kind == CC_REVIEW_PLACEMENTS) {
        for (size_t i = 0; i < reply->placements.length; ++i) {
            struct cc_placement_row *item = reply->placements.rows + i;
            free(item->dest);
            free(item->path);
            free(item->original_label);
            free(item->supplier_label);
        }
        free(reply->placements.rows);
    } else if (reply->kind == CC_REVIEW_MATRIX) {
        free(reply->matrix.edges);
        free(reply->matrix.bins);
        free(reply->matrix.sets);
    } else if (reply->kind == CC_REVIEW_MARKS) {
        for (size_t i = 0; i < reply->marks.count; ++i)
            free(reply->marks.items[i].path);
        free(reply->marks.items);
    } else if (reply->kind == CC_REVIEW_PREFLIGHT) {
        for (size_t i = 0; i < reply->preflight.examples; ++i)
            free(reply->preflight.matches[i]);
    } else if (reply->kind == CC_REVIEW_EDIT) {
        for (size_t i = 0; i < reply->edit.parents; ++i)
            free(reply->edit.parent[i].path);
    } else if (reply->kind == CC_REVIEW_REPLACEMENT) {
        free((void *)reply->replacement.duplicate);
    } else if (reply->kind == CC_REVIEW_REPORT) {
        for (size_t i = 0; i < reply->report.count; ++i)
            free(reply->report.examples[i].path);
    } else if (reply->kind == CC_REVIEW_BATCH || reply->kind == CC_REVIEW_CONFLICTS) {
        struct cc_batch_impact *page = &reply->impact;
        for (size_t i = 0; i < page->length; ++i) {
            free(page->notices[i].path);
            free(page->notices[i].requested);
            free(page->notices[i].existing);
        }
        for (size_t i = 0; i < page->collisions; ++i)
            for (int j = 0; j < 2; ++j) {
                free(page->conflicts[i].side[j].path);
                free(page->conflicts[i].side[j].dest);
            }
        free(page->notices);
        free(page->conflicts);
    }
    *reply = (struct cc_review_reply){0};
}

/* Conflict pairs borrow the transient project, while notices already own
 * their native path strings. Retain only the requested page. */
int cc_batch_reply(struct cc_review_reply *reply, const struct cc_project *p,
                   struct cc_batch *batch, uint64_t before, uint64_t offset,
                   struct cc_error *err)
{
    struct cc_batch_impact *page = &reply->impact;
    memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
    if (batch->collisions) {
        reply->kind = CC_REVIEW_CONFLICTS;
        page->conflicts = calloc(batch->collisions, sizeof(*page->conflicts));
        if (!page->conflicts)
            goto fail;
        page->collisions = batch->collisions;
        for (size_t i = 0; i < page->collisions; ++i) {
            const struct cc_conflict *pair = batch->conflicts + i;
            for (int j = 0; j < 2; ++j) {
                struct cc_review_side *side = &page->conflicts[i].side[j];
                const struct cc_selection *item = j ? pair->right : pair->left;
                side->planned = item < p->items + batch->before;
                if (item->source != CC_NO_SOURCE)
                    memcpy(side->uuid, p->sources[item->source].uuid, sizeof(side->uuid));
                side->path = strdup(item->path);
                side->dest = strdup(item->dest);
                if (!side->path || !side->dest)
                    goto fail;
            }
        }
        return 0;
    }
    reply->kind = CC_REVIEW_BATCH;
    page->added = p->n - batch->before;
    page->total = p->planned_bytes;
    page->extra = page->total - before;
    page->duplicates = p->duplicates;
    page->skipped = batch->skipped;
    page->logical = batch->logical;
    page->overlap = batch->overlap;
    page->distinct = page->extra + page->overlap;
    page->empty = batch->empty;
    page->folders = batch->folders;
    page->offset = offset;
    if (batch->shown) {
        page->notices = calloc(batch->shown, sizeof(*page->notices));
        if (!page->notices)
            goto fail;
    }
    page->length = batch->shown;
    for (size_t i = 0; i < batch->shown; ++i) {
        struct cc_review_notice *out = page->notices + i;
        struct cc_plan_notice *row = batch->notices + i;
        memcpy(out->uuid, p->sources[row->source].uuid, sizeof(out->uuid));
        out->path = row->path;
        out->requested = row->requested;
        out->existing = row->existing;
        out->reason = row->existing ? NULL : row->reason;
        out->planned = row->existing && !strcmp(row->reason, "planned");
        row->path = row->requested = row->existing = NULL;
    }
    return 0;
fail:
    cc_review_reply_clear(reply);
    return cc_fail(err, "Cannot allocate placement review");
}
