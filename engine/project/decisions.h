#ifndef CC_DECISIONS_H
#define CC_DECISIONS_H
#include "ccurate/project.h"

int cc_decision_order(const struct cc_decision *a, const struct cc_decision *b);
void cc_decision_clear(struct cc_decision *d);
void cc_revoke_donors(struct cc_project *p, size_t source, const char *path);
void cc_apply_rules(struct cc_project *p, size_t source, const char *const *rules, size_t count);
bool cc_has_decision(const struct cc_project *p, const struct cc_decision *key);
int cc_current_decision(struct cc_project *p, const struct cc_decision *d, struct cc_error *err);
int cc_set_decision(struct cc_project *p, const char *op, size_t source, struct cc_entry *e,
                    int n, char **args, struct cc_error *err);
int cc_set_goal(struct cc_project *p, const char *goal, struct cc_error *err);
#endif
