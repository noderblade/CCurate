#ifndef CC_USAGE_INDEX_H
#define CC_USAGE_INDEX_H

#include "usage_groups.h"

struct cc_usage_index *cc_usage_index_new(struct cc_error *err);
int cc_usage_index_match(struct cc_usage_index *index, const char *uuid, const char *path,
                         uint64_t bytes, struct cc_error *err);
int cc_usage_index_diff(struct cc_usage_index *index, const char *category, const char *uuid,
                        const char *source, const char *dest, uint64_t bytes, struct cc_error *err);
int cc_usage_index_bucket(struct cc_usage_index *index, const struct cc_usage_bucket *bucket,
                          bool extended, struct cc_error *err);

struct cc_usage_node {
    const char *id, *path, *original_id, *original_path;
    uint64_t bytes, files, distinct, unverified, children;
    bool directory;
};
int cc_usage_index_node(struct cc_usage_index *index, const struct cc_usage_node *node,
                        uint64_t weight, struct cc_error *err);
int cc_usage_index_sort(struct cc_usage_index *index, bool reverse, struct cc_error *err);

#endif
