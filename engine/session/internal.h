#ifndef CC_SESSION_H
#define CC_SESSION_H
#include "ccurate/project.h"

int print_row(struct cc_project *p, int id, struct cc_entry *e, struct cc_error *err);
int cc_decimal(const char *s, uint64_t *v);
void escaped(const char *s);
int cc_plan_tree(const struct cc_project *p, const char *dir, uint64_t offset, uint64_t limit,
                 struct cc_error *err);
int query(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err);
#endif
