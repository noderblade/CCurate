#ifndef CC_STATISTICS_H
#define CC_STATISTICS_H
#include "ccurate/project.h"

/* A statistics query never modifies a source catalog, plan or archive.
 * Live checks require an explicit selector and use the exact current key. */
void cc_statistics_availability(const struct cc_source *s, const struct cc_entry *e);
int cc_statistics_evidence(struct cc_project *p, int n, char **args, struct cc_error *err);
#endif
