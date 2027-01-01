#ifndef CC_TRANSFER_H
#define CC_TRANSFER_H

#include "ccurate/base.h"
#include <stdio.h>

/* Caller owns all fields. live is an independently confirmed mount or NULL.
 * Execution reports observations back to the catalog owner via observed_change.
 * The first occurrence supplies the approved metadata regardless of donor. */
struct cc_origin {
    char uuid[37];
    char *label, *root, *live;
    struct cc_entry entry;
    int pinned_root_plus_one; /* borrowed descriptor for one execution, zero if absent */
    bool eligible;
    uint8_t unavailable; /* cc_donor_issue when the root or catalog could not be used */
    bool observed_change;
    bool waiting; /* result for this execution, set on the first origin only */
};

struct cc_placement {
    char *dest;
    struct cc_origin *origins;
    size_t count;
};

/* Only a user-created directory has zero origins. Reserve one in-memory
 * entry to hold its local mode policy. It borrows the destination path and
 * never enters a source registry, a restore map or a supplier list. */
#define CC_META_NEW_FOLDER 4u
void cc_new_folder_policy(struct cc_placement *item);
/* Atomic publication to a new name. Never replaces an existing path. */
int cc_move_new(int src, const char *from, int dst, const char *to);
bool cc_metadata_valid(const struct cc_entry *entry);
/* Opens every component relative to the supplied descriptor, no symlinks. */
int cc_open_input(int root, const char *rel);
bool cc_bound(int root, const char *path);
int cc_preflight(const char *target, const struct cc_placement *items, size_t n,
                 struct cc_error *err);
/* Require the selected directory and archive UUID under the preflight lock. */
int cc_preflight_bound(const char *target, const struct cc_placement *items, size_t n,
                       const char *expected, int target_fd, struct cc_error *err);
/* 0 complete, 2 waiting on missing or changed sources, -1 error or uncertainty. */
int cc_execute(const char *target, const struct cc_placement *items, size_t n,
               struct cc_error *err);
/* Check the session's archive identity and, when nonnegative, the caller's
 * pinned destination descriptor under the writer lock. An empty expected
 * UUID requires an uninitialized target. bind must persist the resulting
 * identity before any placements are published and return zero on success. */
int cc_execute_bound(const char *target, const struct cc_placement *items, size_t n,
                     const char *expected, int target_fd,
                     int (*bind)(const char *uuid, void *ctx, struct cc_error *err), void *ctx,
                     struct cc_error *err);
/* Returns the exact nonempty keys read from completed destinations during
 * this invocation. Caller frees the sorted array. Never consults a cache. */
int cc_archive_evidence(const char *target, const char *expected, struct cc_key **keys,
                        size_t *count, size_t *pending, struct cc_error *err);
/* Historical counts only. No observation authorizes publication or reuse. */
enum cc_job_phase { CC_COPYING, CC_WAITING, CC_PAUSED, CC_ATTENTION, CC_RECORDED, CC_CANCELLED };
/* Two bits per placement, indexed only within this exact approved revision. */
enum cc_record_state { CC_OUTSTANDING, CC_FINISHED, CC_NEED_SOURCE, CC_UNSETTLED };
/* Copy stops at the first blocking output. Only its unsettled row can
 * carry this diagnostic. Previous completions remain ledger observations. */
enum cc_copy_issue {
    CC_COPY_UNCERTAIN,
    CC_COPY_STAGE,
    CC_COPY_BYTES,
    CC_COPY_METADATA,
    CC_COPY_PUBLISH,
    CC_COPY_ISSUES
};
/* For each waiting file, in placement order. The little-endian index is
 * into this revision's immutable origins, never a current catalog row. */
enum cc_donor_issue {
    CC_DONOR_NONE,
    CC_DONOR_REJECTED,
    CC_DONOR_OFFLINE,
    CC_DONOR_STALE,
    CC_DONOR_IO,
    CC_DONOR_ACCESS,
    CC_DONOR_LOCKED,
    CC_DONOR_CHANGED
};
struct cc_wait {
    uint8_t reason, index[4];
};
struct cc_checkpoint {
    uint64_t copied, copied_bytes, reused, reused_bytes, folders;
    enum cc_job_phase phase;
    enum cc_copy_issue issue;
    uint8_t *map; /* borrowed during callback, size ceil(placement count / 4) */
    struct cc_wait *waits;
    size_t n_waits;
    /* Each intermediate callback after the initial snapshot changes one row. */
    size_t row;
    bool supplied;
};

typedef void (*cc_checkpoint_fn)(const struct cc_checkpoint *, void *ctx);
/* Called synchronously after a discrepant source read, before trying an
 * alternate or publishing the staged output. A nonzero result stops the job.
 * The owner may replace its live catalog but must preserve frozen origins. */
typedef int (*cc_donor_change_fn)(const struct cc_origin *, void *ctx, struct cc_error *err);
int cc_execute_tracked(const char *target, const struct cc_placement *items, size_t n,
                       const char *expected, int target_fd,
                       int (*bind)(const char *uuid, void *ctx, struct cc_error *err),
                       cc_checkpoint_fn record, cc_donor_change_fn correct, void *ctx,
                       struct cc_error *err);
int cc_unrecorded(const char *target, const char *archive, const char *dest, struct cc_error *err);
int cc_archive_verify(const char *target, bool audit, struct cc_error *err);
/* Inventory the live archive against the ledger without a project. A matching
 * untracked file is evidence only. Return 2 for discrepancies, -1 on error. */
int cc_archive_inspect(const char *target, uint64_t offset, uint64_t limit, struct cc_error *err);
struct cc_project;
/* With no target, show the full plan. A bound target restricts suggestions
 * to unfulfilled source reads. A UUID filter applies only to detail rows. */
int cc_source_order(struct cc_project *p, uint64_t slots, const char *target, uint64_t offset,
                    uint64_t limit, const char *source, struct cc_error *err);
/* Compare catalog observations without opening source files. Only an
 * explicit live check reads completed outputs from an active archive. */
int cc_compare_archive(struct cc_project *p, const char *target, uint64_t offset, uint64_t limit,
                       bool live, FILE *out, struct cc_error *err);
/* An audit covers recorded operations. Migration verification additionally
 * reconciles the complete approved plan and actual files under the root.
 * 0 exact match, 2 discrepancies, -1 unable to complete the check. */
struct cc_migration {
    uint64_t expected, verified, missing, pending, unexpected, mismatch;
    uint64_t expected_bytes, verified_bytes, missing_bytes, pending_bytes;
    uint64_t unexpected_bytes, mismatch_bytes;
};
int cc_verify_migration(const char *target, const struct cc_placement *items, size_t n,
                        const char *expected, int target_fd, struct cc_migration *report,
                        struct cc_error *err);
/* Read the durable job state without streaming destination contents. */
int cc_migration_status(const char *target, const struct cc_placement *items, size_t n,
                        const char *expected, int target_fd, uint64_t offset, uint64_t limit,
                        FILE *out, struct cc_error *err);
/* Scope is a nonempty relative archive destination path. A file selects
 * one placement, a directory also selects descendants at component boundaries. */
int cc_audit_scope(const char *target, const char *subtree, struct cc_error *err);
/* Hold the local state lock exclusively for configuration or an explicit run.
 * A NULL target reads local status. Positive days configures the schedule. */
struct cc_check_request {
    const char *file, *target, *scope, *path, *filter;
    uint64_t days, offset, limit;
    bool all;
};
int cc_schedule(const struct cc_check_request *query, struct cc_error *err);
int cc_archive_export(const char *target, FILE *out, struct cc_error *err);
/* One row per known occurrence. Accepted formats are jsonl, csv and html. */
int cc_archive_report(const char *target, FILE *out, const char *format, struct cc_error *err);
int cc_restore_check(const char *target, const char *uuid, const char *to, struct cc_error *err);
int cc_restore(const char *target, const char *uuid, const char *to, struct cc_error *err);

/* Scope is relative to the original source. Restored paths retain the
 * prefix. Pass false for a read-only check, true to validate and restore. */
int cc_restore_scope(const char *target, const char *uuid, const char *subtree, const char *to,
                     bool execute, struct cc_error *err);

/* Read-only: 0 existing archive, 1 new target (empty uuid), -1 unsafe. */
int cc_archive_exchange(const char *target, const char *file, bool importing,
                        struct cc_error *err);
int cc_archive_activate(const char *target, struct cc_error *err);
int cc_archive_file(const char *target, const char *identity, const char *path, struct cc_error *err);
/* A non-NULL archive identity requests a live check of the visible file
 * mappings only. It never activates an imported index. */
int cc_archive_names(const char *target, const char *uuid, const char *folder,
                     uint64_t offset, uint64_t limit, const char *identity, struct cc_error *err);
int cc_archive_identity(const char *target, char uuid[37], struct cc_error *err);

#endif
