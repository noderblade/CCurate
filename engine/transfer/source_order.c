#include "../compare/suppliers.h"
#include "../project/approval.h"
#include "internal.h"

#ifndef _WIN32
/* Match full frozen decisions before subtracting committed or staged reads.
 * Reuse one origin span even if the plan contains millions of placements. */
static int classify(struct cc_project *p, const struct cc_book *book, uint8_t *states,
                    struct cc_error *err)
{
    size_t capacity = 0;
    struct cc_placement item = {0};
    int rc = -1;
    if (book->db < 0 || strcmp(p->archive, book->uuid))
        return cc_fail(err, "Reconnect the bound destination before checking remaining reads");
    for (size_t i = 0; i < book->count; i++) {
        if (cc_cancelled) {
            cc_fail(err, "Source order cancelled");
            goto done;
        }
        const struct cc_operation *op = book->ops + i;
        const struct cc_selection *a = cc_destination(p, op->item.dest);
        if (!a || (!a->n_facts && a->source != CC_NO_SOURCE)) {
            cc_fail(err, "Review the plan against the archive at %s", op->item.dest);
            goto done;
        }
        size_t count = a->n_facts ? a->n_facts : 1;
        if (capacity < count) {
            if (count > SIZE_MAX / sizeof(*item.origins)) {
                cc_fail(err, "Too many approved aliases");
                goto done;
            }
            struct cc_origin *tmp = realloc(item.origins, count * sizeof(*item.origins));
            if (!tmp) {
                cc_fail(err, "Cannot allocate approved aliases");
                goto done;
            }
            item.origins = tmp;
            capacity = count;
        }
        memset(item.origins, 0, count * sizeof(*item.origins));
        if (cc_materialize(p, a, &item, false, err))
            goto done;
        if (!cc_same_approval(&item, &op->item)) {
            cc_fail(err, "Recorded approval differs at %s. Check migration first", a->dest);
            goto done;
        }
        if (op->state == CC_COMPLETE)
            states[a - p->items] = CC_READ_RECORDED;
        else if (op->state == CC_READY)
            states[a - p->items] = CC_READ_READY;
    }
    rc = cc_book_check(book, err);
done:
    free(item.origins);
    return rc;
}
#endif

int cc_source_order(struct cc_project *p, uint64_t slots, const char *target, uint64_t offset,
                    uint64_t limit, const char *source, struct cc_error *err)
{
    int filter = source ? cc_source_id(p, source) : -1;
    if (!slots || (source && filter < 0))
        return cc_fail(err, "Choose at least one source slot and an existing source UUID");
    struct cc_queue queue = {.slots = slots, .offset = offset, .limit = limit, .filter = filter};
    if (!target)
        return cc_rank_sources(p, &queue, err);
#ifndef _WIN32
    if (!p->n || !p->approved || !p->by_destination || !*p->archive)
        return cc_fail(err, "Select an approved plan and its bound archive, or omit the target");
    uint8_t *states = calloc(p->n, 1);
    if (!states)
        return cc_fail(err, "Cannot allocate read state");
    queue.states = states;
    struct cc_book book;
    int rc = cc_book_open(&book, target, false, err);
    if (!rc)
        rc = classify(p, &book, states, err);
    if (!rc) {
        queue.ledger_digest = book.digest;
        rc = cc_rank_sources(p, &queue, err);
    }
    if (!rc)
        rc = cc_book_check(&book, err);
    cc_book_close(&book);
    free(states);
    return rc;
#else
    return cc_fail(err, "Windows archive queue unavailable");
#endif
}
