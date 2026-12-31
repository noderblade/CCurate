#ifndef CC_ROOT_H
#define CC_ROOT_H

#include "ccurate/base.h"

/* Evidence about a bound directory. Neither field is a source identifier. */
struct cc_root_hint {
    char volume[64];
    int64_t birth_ns;
};

enum cc_root_state { CC_ROOT_CONFLICT, CC_ROOT_UNKNOWN, CC_ROOT_MATCH };
int cc_root_observe(int fd, struct cc_root_hint *out);
enum cc_root_state cc_root_compare(const struct cc_root_hint *saved,
                                   const struct cc_root_hint *observed);

int cc_scan_guarded(const char *file, const char *root, const char *label, const char *note,
                    const char *const *exclude, size_t n, bool force, bool confirmed,
                    const struct cc_root_hint *expected, struct cc_root_hint *observed,
                    struct cc_error *err);
int cc_correct_guarded(const char *file, const char *binding, const char *const *paths,
                       size_t count, const struct cc_root_hint *expected, int pinned_root,
                       struct cc_error *err);
#endif
