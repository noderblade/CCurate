#ifndef CC_CATALOG_LINKS_H
#define CC_CATALOG_LINKS_H
#include "ccurate/base.h"

/* A path hint from the local desktop has no authority. Decode the current
 * project file to confirm this exact catalog link and its dependencies. */
struct cc_link_effect {
    char *project;
    uint64_t placements;
};
int cc_link_effect(const char *project, const char *uuid, const char *catalog, const char *scope,
                   struct cc_link_effect *effect, struct cc_error *err);
/* impact-detach uses the same checked project edit as detach, without publishing it.
 * Initialize to zero. A blocked review owns the raw first destination until clear. */
struct cc_removal_impact {
    uint64_t blocked, affected, decisions, history;
    char snapshot[65];
    char *first;
};
void cc_removal_clear(struct cc_removal_impact *impact);
#endif
