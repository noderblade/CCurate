#ifndef CC_PORTABLE_PROJECT_H
#define CC_PORTABLE_PROJECT_H

#include "ccurate/project.h"

/* Detached images own their complete decoded state. These routines never
 * resolve or access catalog paths, source roots or destination names. */
int cc_project_decode(FILE *file, uint64_t length, struct cc_project *p, struct cc_error *err);
/* Validate undo/redo entries while streaming them out of a read-only image. */
int cc_project_decode_view(FILE *file, uint64_t length, struct cc_project *p, struct cc_error *err);
int cc_project_encode(FILE *file, struct cc_project *p, uint8_t digest[32]);
int cc_project_digest(struct cc_project *p, uint8_t digest[32]);
void cc_project_release(struct cc_project *p);
int cc_check_selections(struct cc_project *p, void (*escaped)(const char *), struct cc_error *err);
int cc_approve_selections(struct cc_project *p, struct cc_error *err);
int cc_checked_replacement(struct cc_project *p, const char *dest, const char *target,
                           const char *token, struct cc_replacement *review,
                           int (*unrecorded)(const char *, const char *, const char *, struct cc_error *),
                           struct cc_error *err);

const struct cc_selection *cc_covering_item(struct cc_project *p, const struct cc_entry *e,
                                            size_t source);
size_t cc_slot_for(struct cc_project *p, const struct cc_key *key);
int cc_index_item(struct cc_project *p, size_t i, struct cc_error *err);
int cc_reindex(struct cc_project *p, struct cc_error *err);
int cc_check_destinations(struct cc_project *p, struct cc_batch *batch, struct cc_error *err);
void cc_release_delta(struct cc_delta *d);
int cc_apply_delta(struct cc_project *p, struct cc_delta *d, struct cc_error *err);
struct cc_delta *cc_remember_edit(struct cc_project *p, enum cc_edit op, size_t n,
                                  size_t spans, struct cc_error *err);
size_t cc_decision_position(const struct cc_project *p, const struct cc_decision *key);
const char *cc_rejection(const struct cc_project *p, size_t source, const char *path);
int cc_subject_order(const struct cc_decision *a, const struct cc_decision *b);

#endif
