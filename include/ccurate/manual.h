#ifndef CC_MANUAL_H
#define CC_MANUAL_H
#include "ccurate/project.h"

/* Local progress only. The optional helper pipe is nonblocking and one
 * report fits an atomic POSIX write even at the minimum PIPE_BUF. */
struct cc_manual_progress {
    uint64_t examined, findings, skipped;
    char uuid[37], path[400];
    uint8_t rebuilding;
};

/* A null visitor counts the reviewed scope without opening any live files. */
typedef int (*cc_manual_fn)(void *ctx, struct cc_source *s, struct cc_entry *entry,
                            struct cc_error *err);
int cc_manual_walk(struct cc_project *p, const char *tool, int n, char **args, const char *review,
                   cc_manual_fn visit, void *ctx, struct cc_error *err);
int cc_manual_priority(struct cc_error *err);
#endif
