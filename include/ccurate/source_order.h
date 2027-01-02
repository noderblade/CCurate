#ifndef CC_SOURCE_ORDER_H
#define CC_SOURCE_ORDER_H

#include "ccurate/base.h"

struct cc_read_total {
    uint64_t count, bytes;
};

struct cc_order_donor {
    char uuid[37];
    bool online;
    struct cc_read_total sole, replaceable, marginal;
    uint64_t rank, round, slot; /* zero for optional or unused sources */
};

struct cc_dependency {
    char *destination; /* original path bytes */
    uint64_t bytes;
    char owner[37];
    char (*suppliers)[37]; /* zero, one or several eligible source UUIDs */
    size_t count;
};

/* Zero-initialize before the first request. The reply owns the ranked
 * donors and only the requested range of dependencies. A source filter
 * narrows total and items, leaving the global ranking and totals intact. */
struct cc_order_reply {
    struct cc_read_total planned, recorded, ready, remaining;
    struct cc_read_total available, offline, unavailable, sole, replaceable;
    uint64_t slots, rounds, total, offset;
    struct cc_order_donor *donors;
    size_t donor_count;
    struct cc_dependency *items;
    size_t length;
    char source[37], archive[37]; /* empty without a filter or archive */
    uint8_t ledger_digest[32];
};

void cc_source_order_clear(struct cc_order_reply *reply);

#endif
