#ifndef CC_USAGE_GROUPS_H
#define CC_USAGE_GROUPS_H
#include "ccurate/project.h"

struct cc_usage_bucket {
    const char *name;
    uint64_t bytes, files, distinct, pending, growth, groups, outside, unknown, empty;
    uint64_t stamp;
    uint32_t next;
};

/* A report streams every matched member before the sorted buckets. The
 * final bucket (NULL name) is an independently deduplicated union. A
 * member-only consumer (NULL summary) computes its own totals. */
struct cc_usage_writer {
    void *context;
    int (*member)(void *ctx, const struct cc_source *s, const struct cc_entry *row,
                  const char *bucket, bool covered);
    int (*summary)(void *ctx, const struct cc_usage_bucket *bucket);
};

/* The portable reader has no project selection engine. Native sessions inject
 * the same resolver used by Statistics, reports and plan operations. */
typedef int (*cc_resolve_fn)(struct cc_project *p, int n, char **args, cc_match_fn visit, void *ctx,
                             struct cc_error *err);
int cc_usage_matches(struct cc_project *p, int n, char **args, cc_match_fn visit, void *ctx,
                     struct cc_error *err);
int cc_usage_tree_resolved(struct cc_project *p, int n, char **args, cc_resolve_fn resolve,
                           struct cc_error *err);
typedef int (*cc_usage_fn)(void *ctx, size_t id, const struct cc_entry *row, struct cc_error *err);
int cc_usage_walk(struct cc_project *p, int focus, const char *dir, bool eligible, int n,
                  char **args, cc_usage_fn member, void *ctx, cc_resolve_fn resolve,
                  struct cc_error *err);
int cc_usage_scoped(struct cc_project *p, int id, const char *dir, const char *mode,
                    uint64_t offset, uint64_t limit, const char *filter, bool eligible, int n,
                    char **args, const struct cc_usage_writer *writer, struct cc_error *err);
int cc_usage_export(struct cc_project *p, int id, const char *dir, const char *mode,
                    const char *filter, const char *expression, bool eligible, const char *child,
                    const struct cc_usage_writer *writer, struct cc_error *err);
#endif
