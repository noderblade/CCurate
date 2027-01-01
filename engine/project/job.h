#ifndef CC_LOCAL_JOB_H
#define CC_LOCAL_JOB_H
#include "ccurate/project.h"

struct cc_local_job {
    const struct cc_project *project;
    const struct cc_target *target;
    int directory;
    char name[65];
    bool failed;
    int journal;
    uint8_t previous[32];
    size_t snapshot, tail;
    int64_t last_flush;
};

void cc_save_checkpoint(struct cc_local_job *cache, const struct cc_checkpoint *counts);
enum cc_job_option { CC_JOB_TOTALS = 1, CC_JOB_IF_PRESENT = 2 };
int cc_job_details(const char *file, const struct cc_project *p, uint64_t offset, uint64_t limit,
                   unsigned options, struct cc_error *err);
#endif
