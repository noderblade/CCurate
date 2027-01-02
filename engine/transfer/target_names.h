#ifndef CC_TARGET_NAMES_H
#define CC_TARGET_NAMES_H

#include "ccurate/scratch.h"
#include "ccurate/transfer.h"

/* One private index per preflight. Existing paths are borrowed only during add. */
enum cc_target_policy { CC_EXACT_NAMES, CC_NORMALIZED_NAMES, CC_FOLDED_NAMES, CC_PORTABLE_NAMES };
struct cc_target_names {
    struct cc_scratch components, paths, strings;
    size_t count, used;
    enum cc_target_policy policy;
    struct _GHashTable *boundaries;
};

void cc_target_conflicts(size_t count);
enum cc_target_policy cc_restricted_names(int fd);
void cc_name_boundary(struct cc_target_names *names, const char *path, enum cc_target_policy policy);
int cc_existing_name(struct cc_target_names *names, const char *path, struct cc_error *err);
int cc_check_names(struct cc_target_names *names, const struct cc_placement *items,
                   const struct cc_placement **list, size_t n,
                   size_t total, const size_t *ids, struct cc_error *err);
void cc_target_names_clear(struct cc_target_names *names);
#endif
