#ifndef CC_LOCAL_JOB_H
#define CC_LOCAL_JOB_H
#include "ccurate/project.h"

struct cc_local_job {
    const struct cc_project *project;
    const struct cc_target *target;
    int directory;
    char name[65];
    bool disabled;
};

void cc_save_checkpoint(struct cc_local_job *cache, const struct cc_checkpoint *counts);
#endif
