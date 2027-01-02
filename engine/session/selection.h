#ifndef CC_RESULT_SELECTION_H
#define CC_RESULT_SELECTION_H
#include "ccurate/project.h"

struct cc_unsecured;
struct cc_exception;
struct cc_exceptions {
    struct cc_scratch storage;
    struct cc_exception *rows;
    size_t count, remaining;
};
/* Optional selection prefix: --except COUNT UUID:PATH ... */
int cc_exception_prefix(int n, char **args, struct cc_error *err);
int cc_read_exceptions(struct cc_project *p, struct cc_exceptions *list, int n, char **args,
                       struct cc_error *err);
int cc_complete_exceptions(struct cc_exceptions *list, int rc, struct cc_error *err);
bool cc_exception_hit(struct cc_exceptions *list, size_t id, uint64_t row);
struct cc_search;
int cc_selected_search(struct cc_project *p, struct cc_search *query, int n, char **args,
                       cc_match_fn visit, void *ctx, struct cc_totals *total, struct cc_error *err);
int cc_filtered_entry(struct cc_project *p, int id, const struct cc_entry *row,
                      struct cc_unsecured *view, struct cc_error *err);
int cc_match_groups(struct cc_project *p, int n, char **args, cc_group_fn visit, void *ctx,
                    struct cc_error *err);
int cc_visit_selected(struct cc_project *p, int n, char **args, cc_match_fn visit, void *ctx,
                      struct cc_error *err);
int cc_review_paths(struct cc_project *p, int n, char **args, struct cc_error *err);
int cc_review_selected(struct cc_project *p, int n, char **args, struct cc_error *err);
int cc_result_selection(struct cc_project *p, int n, char **args, struct cc_batch *batch,
                        struct cc_error *err);
#endif
