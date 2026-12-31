#ifndef CC_MANUAL_H
#define CC_MANUAL_H
#include "ccurate/project.h"

/* A null visitor counts the reviewed scope without opening any live files. */
typedef int (*cc_manual_fn)(void *ctx, struct cc_source *s, struct cc_entry *entry,
                            struct cc_error *err);
int cc_manual_walk(struct cc_project *p, const char *tool, int n, char **args, const char *review,
                   cc_manual_fn visit, void *ctx, struct cc_error *err);
int cc_manual_priority(struct cc_error *err);
#endif
