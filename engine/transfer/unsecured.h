#ifndef CC_UNSECURED_H
#define CC_UNSECURED_H

#include "ccurate/project.h"

/* A view is local to one request. A nonempty target always requires a
 * new observation. The digest only detects changes between requests. */
struct cc_unsecured {
    struct cc_proof_index *index;
    struct cc_directory_mask *mask;
    uint64_t verified, uncertain;
    const char *state;
    char token[65];
};

void cc_unsecured_open(struct cc_unsecured *view, const struct cc_project *p, int id,
                       const char *target);
bool cc_secured(struct cc_unsecured *view, const struct cc_entry *row);
bool cc_unsecured_close(struct cc_unsecured *view);
#endif
