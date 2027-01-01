#ifndef CC_CATALOG_FIELDS_H
#define CC_CATALOG_FIELDS_H
#include "ccurate/embedded.h"

enum { CC_HEADER_BYTES = 1024 * 1024 };
struct cc_sample {
    uint8_t prefix[32], *bytes;
    size_t kept, capacity;
    bool skipped;
    enum cc_header_issue issue;
    /* Top-level ISO BMFF framing, including headers split across reads. */
    uint64_t remaining;
    size_t omitted, header;
    bool movie, retain, to_end;
};

void cc_sample_input(struct cc_sample *sample, const uint8_t *bytes, size_t count);
void cc_sample_finish(struct cc_sample *sample, struct cc_entry *entry, uint8_t hint);
void cc_reuse_fields(const struct cc_entry *prior, struct cc_entry *entry, int fd);
#endif
