#ifndef CC_BINDING_H
#define CC_BINDING_H
#include "ccurate/project.h"
#include "ccurate/root.h"

void cc_check_binding(struct cc_source *s);
void cc_discover_roots(struct cc_project *p);
int cc_binding_review(const struct cc_source *source, const char *path, const char *token,
                      struct cc_error *err);
void cc_remember_root(struct cc_source *s, const struct cc_root_hint *hint);
int cc_check_bound_folder(const struct cc_source *s, const char *folder,
                          struct cc_folder_check *result, struct cc_error *err);
int cc_refresh_bound(struct cc_source *s, const char *folder, bool force, bool confirmed,
                     struct cc_error *err);
int cc_correct_bound(const struct cc_source *s, const char *const *paths, size_t n,
                     char published[37], struct cc_error *err);
#endif
