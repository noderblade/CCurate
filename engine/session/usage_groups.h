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
 * final bucket (NULL name) is an independently deduplicated union. */
struct cc_usage_writer {
    void *context;
    int (*member)(void *ctx, const struct cc_source *s, const struct cc_entry *row,
                  const char *bucket, bool covered);
    int (*summary)(void *ctx, const struct cc_usage_bucket *bucket);
};

int cc_usage_export(struct cc_project *p, int id, const char *dir, const char *mode,
                    const char *filter, const char *expression, bool eligible, const char *child,
                    const struct cc_usage_writer *writer, struct cc_error *err);
#endif
