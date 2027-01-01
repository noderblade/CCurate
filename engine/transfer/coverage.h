#ifndef CC_COVERAGE_PROOF_H
#define CC_COVERAGE_PROOF_H
#include "ccurate/coverage.h"

struct cc_coverage_proof;
int cc_proof_open(struct cc_coverage_proof **out, const char *target,
                  struct cc_coverage_page *page, struct cc_error *err);
int cc_proof_content(struct cc_coverage_proof *proof, const struct cc_key *key, bool *verified,
                     struct cc_error *err);
int cc_proof_origin(struct cc_coverage_proof *proof, const char *uuid, const struct cc_entry *row,
                    bool *name, bool *complete, struct cc_error *err);
int cc_proof_close(struct cc_coverage_proof *proof, struct cc_error *err);
#endif
