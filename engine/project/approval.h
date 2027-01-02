#ifndef CC_APPROVAL_H
#define CC_APPROVAL_H
#include "ccurate/project.h"

int cc_path_order(const char *left, const char *right);
int cc_reconcile_approval(struct cc_project *p, struct cc_error *err);
int cc_private_selections(struct cc_project *p, struct cc_error *err);
int cc_any_donor(const struct cc_project *p, const struct cc_selection *a,
                 const struct cc_placement *attempt, struct cc_error *err);
struct cc_fact_block {
    struct cc_scratch rows;
    struct cc_fact_block *next;
    size_t used;
};
struct cc_fact *cc_fact_rows(struct cc_project *p, uint32_t count);
void cc_drop_facts(struct cc_selection *a);
int cc_capture(struct cc_project *p, struct cc_selection *a, struct cc_placement *item,
               struct cc_error *err);
/* Fill the caller's zeroed origin span from an immutable decision.
 * Attributes and strings are borrowed for the duration of this call's job. */
int cc_materialize(const struct cc_project *p, const struct cc_selection *a,
                   struct cc_placement *item, bool live, struct cc_error *err);
#endif
