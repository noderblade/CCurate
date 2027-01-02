#ifndef CC_INPUT_H
#define CC_INPUT_H
#include "ccurate/base.h"
#include "ccurate/scratch.h"

/* A NUL-terminated field stream preserves empty fields and arbitrary path
 * bytes. Reserve space before the fields for an in-process command prefix. */
struct cc_input {
    struct cc_scratch bytes, pointers;
    char **fields;
    size_t length;
};
int cc_input_read(struct cc_input *input, FILE *file, int prefix, struct cc_error *err);
void cc_input_clear(struct cc_input *input);

#endif
