#ifndef CC_MOUNTS_H
#define CC_MOUNTS_H
#include "ccurate/project.h"

/* Process a complete local mount table. The caller owns the stream.
 * The observation function takes a borrowed directory descriptor. */
void cc_resolve_mounts(struct cc_project *p, FILE *mounts,
                       int (*observe)(int, struct cc_root_hint *));
#endif
