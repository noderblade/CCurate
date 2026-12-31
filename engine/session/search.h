#ifndef CC_SEARCH_H
#define CC_SEARCH_H
#include "ccurate/project.h"

struct cc_search;
struct cc_search *cc_search_open(struct cc_project *p, const char *query, struct cc_error *err);
bool cc_search_source(const struct cc_search *q, size_t id);
void cc_search_close(struct cc_search *q);
int cc_search_run(struct cc_search *q, uint64_t offset, uint64_t limit, cc_match_fn visit,
                  void *context, struct cc_totals *totals, struct cc_error *err);
#endif
