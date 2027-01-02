#include "queue.h"
#include <stdlib.h>
#include <string.h>

void cc_queue_clear(struct cc_queue_reply *reply)
{
    if (!reply)
        return;
    for (size_t i = 0; i < reply->length; ++i) {
        free(reply->rows[i].dest);
        free(reply->rows[i].path);
        free(reply->rows[i].eligible);
    }
    free(reply->rows);
    free(reply->suppliers);
    *reply = (struct cc_queue_reply){0};
}

int cc_queue_begin(struct cc_queue_reply *reply, size_t total, uint64_t offset, uint64_t limit,
                   size_t suppliers, struct cc_error *err)
{
    size_t length = offset > total ? 0 : total - offset;
    if (length > limit)
        length = limit;
    if (length > 1000)
        return cc_fail(err, "Request at most 1000 queue rows");
    if (length && !(reply->rows = calloc(length, sizeof(*reply->rows))))
        return cc_fail(err, "Cannot allocate queue page");
    if (suppliers && !(reply->suppliers = calloc(suppliers, sizeof(*reply->suppliers))))
        return cc_fail(err, "Cannot allocate queue suppliers");
    reply->sources = suppliers;
    return 0;
}

int cc_queue_eligible(struct cc_queue_row *row, const char *uuid, struct cc_error *err)
{
    if (!(row->count & (row->count - 1))) {
        if (row->count > SIZE_MAX / 2 / sizeof(*row->eligible))
            return cc_fail(err, "Invalid supplier count");
        void *next = realloc(row->eligible, (row->count ? 2 * row->count : 1) * sizeof(*row->eligible));
        if (!next)
            return cc_fail(err, "Cannot allocate eligible sources");
        row->eligible = next;
    }
    memcpy(row->eligible[row->count++], uuid, 37);
    return 0;
}
