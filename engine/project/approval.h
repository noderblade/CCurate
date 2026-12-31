#ifndef CC_APPROVAL_H
#define CC_APPROVAL_H
#include "ccurate/project.h"

int cc_path_order(const char *left, const char *right);
int cc_reconcile_approval(struct cc_project *p, struct cc_error *err);
int cc_any_donor(const struct cc_project *p, const struct cc_selection *a,
                 const struct cc_placement *attempt, struct cc_error *err);
void cc_drop_facts(struct cc_selection *a);
int cc_capture(struct cc_project *p, struct cc_selection *a, struct cc_placement *item,
               struct cc_error *err);
/* Borrow the immutable project strings and attributes. Free only item->origins. */
int cc_materialize(const struct cc_project *p, const struct cc_selection *a,
                   struct cc_placement *item, struct cc_error *err);
#endif
