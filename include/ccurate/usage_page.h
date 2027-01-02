#ifndef CC_USAGE_PAGE_H
#define CC_USAGE_PAGE_H
#include "base.h"

/* A single immutable measurement owns the chart and its lazy sibling
 * list. All strings below are borrowed from that measurement. The folder
 * prefix is separate so millions of siblings share one allocation. */
enum cc_usage_kind { CC_USAGE_NONE, CC_USAGE_TREE, CC_USAGE_GROUPS, CC_USAGE_MEMBERS };

struct cc_usage_entry {
    const char *id, *prefix, *path, *original_id, *original_path;
    uint64_t bytes, files, distinct, unverified, growth, children;
    unsigned level;
    bool directory;
};

struct cc_usage_page {
    enum cc_usage_kind kind;
    struct cc_usage_entry total, tail;
    uint64_t pending, empty, covered, groups, remaining;
    const struct cc_usage_entry *nodes;
    size_t length;
};

const struct cc_usage_page *cc_usage_page(const struct cc_usage_index *index);
bool cc_usage_entry(const struct cc_usage_index *index, size_t position,
                    struct cc_usage_entry *row);
#endif
