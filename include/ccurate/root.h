#ifndef CC_ROOT_H
#define CC_ROOT_H

#include "ccurate/base.h"

/* Evidence about a bound directory. Neither field is a source identifier. */
struct cc_root_hint {
    char volume[64];
    int64_t birth_ns;
};

enum cc_root_state { CC_ROOT_CONFLICT, CC_ROOT_UNKNOWN, CC_ROOT_MATCH };
struct cc_catalog;
struct stat;
bool cc_stat_unchanged(const struct stat *a, const struct stat *b);
bool cc_stat_matches(const struct stat *st, const struct cc_entry *entry);
int cc_root_observe(int fd, struct cc_root_hint *out);
enum cc_root_state cc_root_compare(const struct cc_root_hint *saved,
                                   const struct cc_root_hint *observed);

/* Only initial source registration can create or consume an interruption checkpoint. */
int cc_scan_initial(const char *file, const char *root, const char *label, const char *note,
                    const char *const *exclude, size_t n, bool resume,
                    struct cc_root_hint *observed, struct cc_error *err);
int cc_scan_guarded(const char *file, const char *root, const char *label, const char *note,
                    const char *const *exclude, size_t n, bool force, bool confirmed,
                    const struct cc_root_hint *expected, struct cc_root_hint *observed,
                    struct cc_error *err);
int cc_scan_folder(const char *file, struct cc_catalog *old, const char *root, const char *folder,
                   bool force, const struct cc_root_hint *expected, struct cc_root_hint *observed,
                   struct cc_error *err);
struct cc_folder_check {
    uint64_t added, missing, changed, same, unresolved;
    bool trusted;
};
int cc_check_folder(struct cc_catalog *old, const char *root, const char *folder,
                    const struct cc_root_hint *expected, struct cc_folder_check *result,
                    struct cc_error *err);
/* Borrow the exact catalog being corrected. The optional output token
 * identifies a new durable publication and stays empty for a skipped edit. */
int cc_correct_open(const char *file, struct cc_catalog *old, const char *binding,
                    const char *const *paths, size_t count, const struct cc_root_hint *expected,
                    int pinned_root, char published[37], struct cc_error *err);
/* Explicit retries can replace stale positive evidence with a pending
 * observation. Automatic donor corrections require a new verified read. */
int cc_retry_open(const char *file, struct cc_catalog *old, const char *binding,
                  const char *const *paths, size_t count, const struct cc_root_hint *expected,
                  struct cc_error *err);
int cc_correct_guarded(const char *file, const char *binding, const char *const *paths,
                       size_t count, const struct cc_root_hint *expected, int pinned_root,
                       struct cc_error *err);
#endif
