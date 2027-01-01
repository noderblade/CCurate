#ifndef CC_COMPARE_MEMBERS_H
#define CC_COMPARE_MEMBERS_H
#include "ccurate/project.h"

/* In digest order, once per local group in a full-key match. Ordinals are
 * catalog-local. 'first' starts a new key and 'count' counts sources. */
typedef int (*cc_member_fn)(void *ctx, const struct cc_key *key, size_t source, uint64_t ordinal,
                            bool first, size_t count, struct cc_error *err);
/* For an explicit ordered subset, source is the index in ids. */
int cc_visit_scope_members(struct cc_project *p, int n, char **ids, cc_member_fn visit, void *ctx,
                           struct cc_error *err);
int cc_visit_members(struct cc_project *p, cc_member_fn visit, void *ctx, struct cc_error *err);
#endif
