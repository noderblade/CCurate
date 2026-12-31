#ifndef CC_DIRECTORY_H
#define CC_DIRECTORY_H

#include "ccurate/project.h"

int cc_directory_scope(struct cc_project *p, int id, bool eligible, const char *path,
                       const char *order, const char *filter, uint64_t offset, uint64_t limit,
                       struct cc_error *err);
int cc_directory(struct cc_project *p, int id, const char *path, const char *order,
                 const char *filter, uint64_t offset, uint64_t limit, struct cc_error *err);

#endif
