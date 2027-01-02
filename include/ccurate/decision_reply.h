#ifndef CC_DECISION_REPLY_H
#define CC_DECISION_REPLY_H
#include "ccurate/project.h"

/* Labels and names are one immutable, spillable result per subject.
 * Offsets survive storage growth. Member reads use a bounded page instead. */
struct cc_label_ref {
    size_t name;
    enum cc_decision_kind kind;
    bool content;
};

struct cc_label_member {
    char uuid[37];
    char *path;
    uint64_t bytes;
};

#define CC_MEMBER_LIMIT 101
struct cc_decision_reply {
    enum cc_goal goal;
    bool reviewed, rejected;
    struct cc_scratch labels, names;
    size_t count, used;
    struct cc_label_member members[CC_MEMBER_LIMIT];
    size_t length;
};

/* Zero-initialize before the first request. No borrowed project pointers. */
void cc_decision_reply_clear(struct cc_decision_reply *reply);
#endif
