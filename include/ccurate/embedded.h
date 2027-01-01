#ifndef CC_EMBEDDED_H
#define CC_EMBEDDED_H
#include "ccurate/base.h"

/* Embedded observations travel with the original metadata, never with
 * filesystem attributes applied to the destination. 4 is used by new
 * output folders. Optional header coverage never invalidates file bytes. */
#define CC_META_EMBEDDED 8u
#define CC_META_HEADER_PARTIAL 16u
#define CC_META_NO_XATTR 32u
#define CC_META_EXTENDED (CC_META_EMBEDDED | CC_META_HEADER_PARTIAL | CC_META_NO_XATTR)
#define CC_META_SAVED (CC_META_PARTIAL | CC_META_LOCAL_OWNER | CC_META_EXTENDED)
#define CC_META_INCOMPLETE (CC_META_PARTIAL | CC_META_HEADER_PARTIAL)

enum cc_field_type { CC_TEXT = 1, CC_BINARY, CC_NUMBER, CC_UNAVAILABLE };
enum cc_header_issue {
    CC_HEADER_OK, CC_HEADER_INVALID, CC_HEADER_LIMIT, CC_HEADER_COMPRESSED, CC_HEADER_MEMORY,
    CC_HEADER_READ, CC_HEADER_UNSUPPORTED
};

enum { CC_TAG_BYTES = 65535, CC_TAG_COUNT = 256 };
struct cc_field {
    const uint8_t *name, *data;
    enum cc_field_type type;
    size_t name_size, size;
};
size_t cc_attribute_size(const struct cc_entry *e);
bool cc_next_attribute(const struct cc_entry *e, size_t *at, struct cc_field *field);
bool cc_embedded_valid(const struct cc_entry *e);
bool cc_next_field(const struct cc_entry *e, size_t *at, struct cc_field *field);
const char *cc_read_problem(const struct cc_entry *e);
const char *cc_attribute_problem(const struct cc_entry *e);
const char *cc_header_problem(const struct cc_entry *e);

/* A scan may observe early hash input without reopening the source or
 * reading it twice. Other consumers retain the ordinary stream API. */
int cc_hash_capture(int fd, struct cc_key *out, uint8_t *hint,
                    void (*progress)(void *, uint64_t), void *context,
                    void (*observe)(void *, const uint8_t *, size_t), struct cc_error *err);
#endif
