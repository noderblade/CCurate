#ifndef CC_INSPECTION_H
#define CC_INSPECTION_H
#include "ccurate/embedded.h"
#include <sys/stat.h>

enum { CC_INSPECT_ATTRIBUTES = 64, CC_HEX_BYTES = 256 };

struct cc_location {
    char uuid[37];
    char *path;
};

/* A caller supplies zero-initialized storage and, for location queries,
 * the items array and its capacity. The reply owns the paths and metadata.
 * Field slices refer to file.metadata or static text. No references into a
 * project, catalog or worker survive cc_run. A failed job clears the reply. */
struct cc_inspection {
    struct cc_location *items;
    size_t capacity, length;
    uint64_t paths, sources, offset;
    struct cc_entry file;
    bool partial, planned, approved, bound;
    char owner[37], *destination, *original, *supplier;
    const char *supply;
    size_t attribute_bytes, attributes, embedded;
    bool more_attributes;
    const char *read_problem, *attribute_problem, *header_scope;
    struct cc_field fields[CC_INSPECT_ATTRIBUTES + CC_TAG_COUNT];

    /* A checked live or archive path, or a single checked live range. */
    char *live_path;
    uint64_t size;
    size_t count;
    struct stat observation; /* transient identity across adjacent live ranges */
    bool changed, range;
    uint8_t bytes[CC_HEX_BYTES];
};

void cc_inspection_clear(struct cc_inspection *reply);
#endif
