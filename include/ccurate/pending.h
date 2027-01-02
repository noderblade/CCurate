#ifndef CC_PENDING_H
#define CC_PENDING_H
#include "ccurate/base.h"

/* A read batch is independent of the number of files selected for retry.
 * Paths are owned by the reply. The three diagnostics use static text. */
enum { CC_PENDING_BATCH = 64 };
struct cc_pending_row {
    char *path;
    uint64_t size;
    const char *reason, *attributes, *header;
    bool file, unverified;
};

struct cc_pending_list {
    char token[37];
    uint64_t total, next;
    unsigned count;
    struct cc_pending_row rows[CC_PENDING_BATCH];
};
void cc_pending_clear(struct cc_pending_list *list);

#endif
