#ifndef CCURATE_LOSS_H
#define CCURATE_LOSS_H

#include "source_order.h"

/* A simulation counts distinct, verified nonempty keys. Optional details
 * use cc_job.exposure, a private seekable spool independent of the catalogs. */
struct cc_loss_review {
    struct cc_read_total total, lost, reduced, unaffected;
    struct cc_read_total planned, outside, verified, exposed;
    uint64_t removed_pending, remaining_pending, pending_ops;
    char archive[37];
    int64_t checked;
};

enum cc_loss_archive { CC_LOSS_UNKNOWN, CC_LOSS_VERIFIED, CC_LOSS_UNCOVERED };
struct cc_loss_row {
    struct cc_key key;
    char uuid[37], *path; /* caller frees native path after each successful read */
    enum cc_loss_archive archive;
    bool reduced, planned;
};

bool cc_loss_read(FILE *stream, struct cc_loss_row *row);
bool cc_loss_export(FILE *stream, FILE *out, const struct cc_loss_review *loss);

#endif
