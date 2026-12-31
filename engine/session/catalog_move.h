#ifndef CC_CATALOG_MOVE_H
#define CC_CATALOG_MOVE_H
#include "ccurate/project.h"

int cc_move_catalog(struct cc_project *p, const char *project, struct cc_source *s,
                    const char *destination, struct cc_error *err);
#endif
