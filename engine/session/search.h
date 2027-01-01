#ifndef CC_SEARCH_H
#define CC_SEARCH_H
#include "ccurate/project.h"

struct cc_search;
struct cc_exceptions;
void cc_search_omit(struct cc_search *q, struct cc_exceptions *list);
struct cc_search *cc_search_open(struct cc_project *p, const char *query, struct cc_error *err);
struct cc_search *cc_search_browse(struct cc_project *p, const char *query, bool paged,
                                   struct cc_error *err);
bool cc_search_source(const struct cc_search *q, size_t id);
void cc_search_close(struct cc_search *q);
int cc_search_run(struct cc_search *q, uint64_t offset, uint64_t limit, cc_match_fn visit,
                  void *context, struct cc_totals *totals, struct cc_error *err);
typedef int (*cc_search_fn)(void *ctx, size_t source, const struct cc_entry *row, uint64_t paths,
                            size_t sources, bool covered, struct cc_error *err);
int cc_search_collect(struct cc_search *q, bool paths, bool sources, bool plan, cc_search_fn fn,
                      void *ctx, struct cc_error *err);
typedef int (*cc_location_fn)(const char *uuid, const struct cc_entry *entry, struct cc_error *err);
int cc_order_locations(struct cc_project *p, int id, const struct cc_entry *file, uint64_t offset,
                       uint64_t limit, const char *order,
                       cc_location_fn match, struct cc_error *err);
int cc_ordered(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err);
void cc_search_index_clear(struct cc_search_index *index);
#endif
