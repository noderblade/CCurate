#ifndef CC_SESSION_H
#define CC_SESSION_H
#include "ccurate/project.h"

int cc_listing_add(struct cc_listing *list, struct cc_project *p, size_t id,
                   const struct cc_entry *entry, uint64_t paths, uint64_t sources, bool decisions,
                   struct cc_error *err);
int print_row(struct cc_project *p, int id, struct cc_entry *e, struct cc_error *err);
int cc_query_status(const struct cc_project *p, struct cc_error *err);
int cc_decimal(const char *s, uint64_t *v);
int cc_validate_plan(struct cc_project *p, struct cc_error *err);
int cc_review_originals(struct cc_project *p, char **args, struct cc_error *err);
int cc_originals(struct cc_project *p, char **args, struct cc_error *err);
int cc_report(struct cc_project *p, int n, char **args, struct cc_error *err);
int cc_batch_reply(struct cc_review_reply *reply, const struct cc_project *p,
                   struct cc_batch *batch, uint64_t before, uint64_t offset,
                   struct cc_error *err);
void cc_folder_index_clear(struct cc_folder_index *index);
int cc_folders(struct cc_project *p, bool detail, char **args, uint64_t offset, uint64_t limit,
               struct cc_error *err);
void escaped(const char *s);
int cc_edit_impact(struct cc_project *p, const char *from, const char *to, struct cc_error *err);
int cc_plan_tree(const struct cc_project *p, const char *dir, uint64_t offset, uint64_t limit,
                 const char *focus, struct cc_error *err);
int cc_visit_comparison(struct cc_project *p, const char *subject, int n, char **args, bool *scope,
                        cc_group_fn visit, void *ctx, struct cc_error *err);
int cc_usage_tree(struct cc_project *p, int n, char **args, struct cc_error *err);
int cc_usage_groups(struct cc_project *p, int id, const char *dir, const char *mode,
                    uint64_t offset, uint64_t limit, const char *filter, const char *expression,
                    bool eligible, const char *child, struct cc_error *err);
int query(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err);
int cc_locations(struct cc_project *p, int id, struct cc_entry *file, uint64_t offset,
                 uint64_t limit, bool details, const char *order, struct cc_error *err);
int cc_statistics(struct cc_project *p, int n, char **args, struct cc_error *err);
int cc_pending_rows(const struct cc_source *s, uint64_t start, bool details,
                    struct cc_error *err);
int cc_retry_pending(const struct cc_source *s, const char *const *paths, size_t count,
                     struct cc_error *err);
int cc_exclusion_impact(const struct cc_project *p, size_t id, const char *path,
                        struct cc_error *err);
#endif
