#ifndef CC_COMPARE_SETS_H
#define CC_COMPARE_SETS_H
#include "ccurate/project.h"

struct cc_sets;

/* Sparse histogram of exact membership. Keys use the caller's checked
 * order. A table freezes after finish and can answer repeated pages. */
struct cc_sets *cc_sets_new(size_t sources, size_t budget);
void cc_sets_free(struct cc_sets *sets);
int cc_sets_add(struct cc_sets *sets, const size_t *members, size_t n, uint64_t bytes,
                struct cc_error *err);
int cc_sets_finish(struct cc_sets *sets, struct cc_error *err);
int cc_sets_page(struct cc_sets *sets, uint64_t offset, uint64_t limit, struct cc_error *err);
#endif
