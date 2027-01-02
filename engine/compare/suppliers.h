#ifndef CC_SUPPLIERS_H
#define CC_SUPPLIERS_H

#include "ccurate/project.h"

enum cc_read_state { CC_READ_NEEDED, CC_READ_READY, CC_READ_RECORDED };

struct cc_queue {
    const uint8_t *states; /* one per plan item, NULL for an offline prediction */
    const uint8_t *ledger_digest; /* borrowed alongside states until the final ledger check */
    uint64_t slots, offset, limit;
    int filter; /* negative means all sources */
};

int cc_rank_sources(struct cc_project *p, const struct cc_queue *queue, struct cc_error *err);

#endif
