#ifndef CC_DECISIONS_H
#define CC_DECISIONS_H
#include "ccurate/project.h"

int cc_decision_order(const struct cc_decision *a, const struct cc_decision *b);
void cc_decision_clear(struct cc_decision *d);
void cc_revoke_donors(struct cc_project *p, size_t source, const char *path);
#endif
