#ifndef CC_SESSION_H
#define CC_SESSION_H
#include "ccurate/project.h"

void escaped(const char *s);
int query(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err);
#endif
