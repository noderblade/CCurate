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
/* The exclusions and exclusion-impact replies own raw path bytes, including
 * optional --projects hints in request order. Initialize to zero and clear
 * after the last use. A NULL path identifies the saved rules reply. */
struct cc_exclusion_project {
    char *file;
    enum { CC_LINKED, CC_UNLINKED, CC_LINK_UNKNOWN } state;
    struct cc_link_effect effect;
};
struct cc_exclusion_review {
    char uuid[37], token[37], snapshot[65];
    char **rules;
    size_t count;
    char *path;
    uint64_t paths, files, bytes, groups, placements;
    struct cc_exclusion_project *projects;
    size_t n_projects;
};
void cc_exclusion_clear(struct cc_exclusion_review *reply);

/* impact-detach uses the same checked project edit as detach, without publishing it.
 * Initialize to zero. A blocked review owns the raw first destination until clear. */
struct cc_removal_impact {
    uint64_t blocked, affected, decisions, history;
    char snapshot[65];
    char *first;
};
void cc_removal_clear(struct cc_removal_impact *impact);
#endif
