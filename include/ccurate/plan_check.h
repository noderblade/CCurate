#ifndef CC_PLAN_CHECK_H
#define CC_PLAN_CHECK_H
#include "ccurate/transfer.h"

/* A completed check can report discrepancies. An unavailable or cancelled
 * result never authorizes approval. Full per-path evidence stays in issues. */
struct cc_plan_source {
    char uuid[37];
    uint64_t chosen, available;
    bool online, missing;
};

struct cc_plan_check {
    char snapshot[65];
    bool validation, migration;
    uint64_t ok, bad, folders, created, empty, offline, alternatives;
    uint64_t paths, attrs, partial;
    struct cc_plan_source *sources;
    size_t count;
    struct cc_migration totals;
};

/* Zero-initialize before first use. Reusable across jobs. */
void cc_plan_check_clear(struct cc_plan_check *check);
#endif
