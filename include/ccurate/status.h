#ifndef CC_STATUS_H
#define CC_STATUS_H
#include "ccurate/root.h"

enum cc_connection {
    CC_DISCONNECTED, CC_AVAILABLE, CC_UNCERTAIN, CC_MISSING_ROOT, CC_INACCESSIBLE,
    CC_OFFLINE, CC_CONFLICT, CC_AMBIGUOUS, CC_RECONNECTED
};

struct cc_binding_report {
    char token[65];
    struct cc_root_hint saved, live;
    enum cc_root_state evidence;
};

struct cc_source_status {
    char uuid[37], token[37];
    char *label, *note, *file, *saved, *live, *original;
    uint64_t files, groups, logical, distinct, pending, bytes, dirs, empty, incomplete;
    int64_t scanned;
    struct cc_root_hint expected, observed;
    enum cc_connection connection;
    bool missing, changed;
    size_t overlap; /* One-based example of another overlapping root, or zero. */
};

/* Owned by the caller. No project, file descriptor or catalog reference
 * survives the query. Initialize to zero and clear after the last use. */
struct cc_status {
    /* Notes and layout queries return just the requested field and revision.
     * Successful source registration returns only its durable identifier. */
    char *name, *notes, *layout;
    char registered[37];
    char snapshot[65], revision[37];
    struct cc_source_status *sources;
    size_t count, placements;
    uint64_t planned;
    bool approved;
};

const char *cc_connection_name(enum cc_connection state);
void cc_status_clear(struct cc_status *status);
#endif
