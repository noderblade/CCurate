#ifndef CC_QUEUE_H
#define CC_QUEUE_H
#include "base.h"

/* A queue is evidence, never authority to resume a transfer. Initialize to
 * zero. The result owns paths, supplier arrays and rows until clear or reuse.
 * An absent optional checkpoint has neither local nor connected set. */
struct cc_queue_total {
    uint64_t count, bytes;
};
struct cc_queue_supplier {
    char uuid[37];
    struct cc_queue_total total;
};
struct cc_queue_row {
    char *dest, *path;
    char supplier[37], (*eligible)[37];
    size_t count;
    uint64_t bytes;
    const char *reason; /* immutable explanatory literal */
};
struct cc_queue_reply {
    bool local, connected, same, has_states;
    char archive[37], revision[37];
    uint8_t publication[32];
    uint64_t generation, checked_at, folders;
    const char *phase; /* immutable checkpoint name */
    struct cc_queue_total planned, copied, reused;
    /* Offline: finished, waiting, outstanding, uncertain.
     * Connected: planned, recorded, pending, conflicts, outside plan. */
    struct cc_queue_total states[5];
    struct cc_queue_supplier *suppliers;
    struct cc_queue_row *rows;
    size_t sources, length;
};
void cc_queue_clear(struct cc_queue_reply *reply);
#endif
