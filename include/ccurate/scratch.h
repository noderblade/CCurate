#ifndef CC_SCRATCH_H
#define CC_SCRATCH_H

#include <stdio.h>

/* Zero-initialize before first use. A grow can move the base pointer.
 * On failure the previous contents and allocation remain valid. */
struct cc_scratch {
    void *data;
    size_t bytes;
    FILE *file;
};

void *cc_scratch_grow(struct cc_scratch *s, size_t count, size_t unit);
/* Allocate a zero-filled table in an empty store. */
void *cc_scratch_table(struct cc_scratch *s, size_t count, size_t unit);
void cc_scratch_clear(struct cc_scratch *s);

#endif
