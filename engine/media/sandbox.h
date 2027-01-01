#ifndef CC_MEDIA_SANDBOX_H
#define CC_MEDIA_SANDBOX_H
#include "ccurate/project.h"

#ifdef __linux__
/* The optional fourth descriptor carries local progress records only. */
int cc_media_descriptors(bool progress);
/* Supply exactly one of file or project. Returns 1 with additional Landlock
 * restrictions, 0 with the mandatory syscall filter, -1 on failure. */
int cc_media_sandbox(const char *file, const struct cc_project *project, struct cc_error *err);
#endif
#endif
