#ifndef CC_PROJECT_RESULTS_H
#define CC_PROJECT_RESULTS_H
#include "ccurate/project.h"

/* Same private plan and undo span as a mixed edit. Rows were resolved in the
 * unchanged publication before the first placement. Large selections use
 * an anonymous stream of local ordinals, never a list of path strings. */
struct cc_result_source {
    FILE *spill;
    bool directory;
};

int cc_plan_results(struct cc_project *p, struct cc_batch *batch, struct cc_result_source *source,
                    struct cc_error *err);
#endif
