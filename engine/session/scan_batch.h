#ifndef CC_SCAN_BATCH_H
#define CC_SCAN_BATCH_H
#include "ccurate/project.h"

int cc_scan_enter(struct cc_scan_batch *batch, const char *file, struct cc_error *err);
void cc_scan_leave(struct cc_scan_batch *batch, const struct cc_project *p, bool published,
                   bool append);
bool cc_scan_matches(struct cc_scan_batch *batch, const struct cc_project *p, const char *expected);
int cc_new_source(struct cc_project *p, const char *path, const char *root, int n, char **args,
                  bool resume, struct cc_root_hint *observed, struct cc_error *err);
#endif
