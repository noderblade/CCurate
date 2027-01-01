#ifndef CC_MANUAL_H
#define CC_MANUAL_H
#include "ccurate/project.h"

/* Private POSIX helper input. Only the reviewed argument vector follows
 * this header, in token order with one terminating NUL per raw field. */
enum { CC_MANUAL_SCOPE_BYTES = 16 * 1024 * 1024, CC_MANUAL_SCOPE_FIELDS = 1024 * 1024 };
#define CC_MANUAL_SCOPE_MAGIC "CCMS0001"
struct cc_manual_scope_header {
    char magic[8];
    uint32_t fields_le, bytes_le;
};

/* Local progress only. The optional helper pipe is nonblocking and one
 * report fits an atomic POSIX write even at the minimum PIPE_BUF. */
struct cc_manual_progress {
    uint64_t examined, findings, skipped;
    char uuid[37], path[400];
    uint8_t rebuilding;
};

enum cc_quality_checks {
    CC_CHECK_DATES = 1,
    CC_CHECK_FIELDS = 2,
    CC_CHECK_EMBEDDED = 4,
    CC_CHECK_TYPE = 8,
    CC_CHECK_LIVE = CC_CHECK_EMBEDDED | CC_CHECK_TYPE,
    CC_CHECK_ALL = CC_CHECK_DATES | CC_CHECK_FIELDS | CC_CHECK_LIVE
};
unsigned cc_quality_checks(const char *list);

/* A null visitor counts the reviewed scope without opening any live files. */
typedef int (*cc_manual_fn)(void *ctx, struct cc_source *s, struct cc_entry *entry,
                            struct cc_error *err);
int cc_manual_walk(struct cc_project *p, const char *tool, int n, char **args, const char *review,
                   cc_manual_fn visit, void *ctx, struct cc_error *err);
int cc_manual_priority(struct cc_error *err);
#endif
