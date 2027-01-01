#ifndef CC_DIRECTORY_H
#define CC_DIRECTORY_H

#include "ccurate/project.h"

int cc_check_directory_mask(const struct cc_project *p, int id, struct cc_error *err);
static inline bool cc_masked(uint64_t row)
{
    const struct cc_directory_mask *mask = cc_active_job ? cc_active_job->mask : NULL;
    return mask && row < mask->rows && (mask->hidden[row / 8] & (1u << (row % 8)));
}

int cc_directory_scope(struct cc_project *p, int id, bool eligible, const char *target,
                       const char *path, const char *order, const char *filter, uint64_t offset,
                       uint64_t limit, struct cc_error *err);
int cc_directory(struct cc_project *p, int id, const char *path, const char *order,
                 const char *filter, uint64_t offset, uint64_t limit, struct cc_error *err);

#endif
