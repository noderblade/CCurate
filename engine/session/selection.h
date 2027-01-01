#ifndef CC_RESULT_SELECTION_H
#define CC_RESULT_SELECTION_H
#include "ccurate/project.h"

struct cc_unsecured;
int cc_filtered_entry(struct cc_project *p, int id, const struct cc_entry *row,
                      struct cc_unsecured *view, struct cc_error *err);
int cc_match_groups(struct cc_project *p, int n, char **args, cc_group_fn visit, void *ctx,
                    struct cc_error *err);
int cc_visit_selected(struct cc_project *p, int n, char **args, cc_match_fn visit, void *ctx,
                      struct cc_error *err);
int cc_result_selection(struct cc_project *p, int n, char **args, struct cc_batch *batch,
                        struct cc_error *err);
#endif
