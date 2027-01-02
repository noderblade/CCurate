#ifndef CC_QUEUE_INTERNAL_H
#define CC_QUEUE_INTERNAL_H
#include "ccurate/queue.h"
int cc_queue_begin(struct cc_queue_reply *reply, size_t total, uint64_t offset, uint64_t limit,
                   size_t suppliers, struct cc_error *err);
int cc_queue_eligible(struct cc_queue_row *row, const char *uuid, struct cc_error *err);
#endif
