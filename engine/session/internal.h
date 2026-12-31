#ifndef CC_SESSION_H
#define CC_SESSION_H
#include "ccurate/project.h"

int print_row(struct cc_project *p, int id, struct cc_entry *e, struct cc_error *err);
void escaped(const char *s);
int query(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err);
#endif
