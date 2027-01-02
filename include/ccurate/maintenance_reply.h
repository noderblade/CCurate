#ifndef CC_MAINTENANCE_REPLY_H
#define CC_MAINTENANCE_REPLY_H
#include "base.h"

/* Optional, zero-initialized cc_run result. Paths own their original bytes.
 * Clear after use or reuse for another job. Discrepancies may return a
 * complete names page, inspection or restore report but never a write grant. */
enum cc_maintenance_kind {
    CC_MAINT_NONE, CC_MAINT_NAMES, CC_MAINT_FILE, CC_MAINT_REVIEW, CC_MAINT_DONE,
    CC_MAINT_INDEX, CC_MAINT_IMPORT, CC_MAINT_ACTIVATE, CC_MAINT_INSPECT, CC_MAINT_RESTORE,
    CC_MAINT_COMPARE, CC_MAINT_VERIFY, CC_MAINT_AUDIT, CC_MAINT_SCHEDULE, CC_MAINT_SAVED
};
static inline bool cc_maintenance_published(enum cc_maintenance_kind result)
{
    return result == CC_MAINT_DONE || result == CC_MAINT_INDEX ||
           result == CC_MAINT_IMPORT || result == CC_MAINT_ACTIVATE || result == CC_MAINT_SAVED;
}

enum cc_archive_category {
    CC_DIFF_COVERED, CC_DIFF_NEW_CONTENT, CC_DIFF_ARCHIVE_ONLY, CC_DIFF_NEW_NAME,
    CC_DIFF_METADATA, CC_DIFF_NEW_MARKER, CC_DIFF_ARCHIVE_MARKER, CC_DIFF_UNKNOWN,
    CC_DIFF_PENDING, CC_DIFF_UNCONFIRMED, CC_DIFF_LIVE_OK, CC_DIFF_LIVE_ACCESS,
    CC_DIFF_LIVE_BYTES, CC_DIFF_LIVE_METADATA, CC_DIFF_LIVE_UNSTABLE, CC_DIFF_CATEGORIES
};
struct cc_archive_total {
    uint64_t records, bytes;
};
/* Borrowed raw paths. The immutable index owns the bytes for as long
 * as a list row is visible, even after the job and catalogs are gone. */
struct cc_archive_difference {
    enum cc_archive_category category;
    const char *uuid, *path, *destination;
    uint64_t bytes;
};
bool cc_archive_difference(const struct cc_usage_index *index, size_t position,
                           struct cc_archive_difference *difference);

enum cc_archive_step { CC_MOVE_NONE, CC_MOVE_CANCEL, CC_MOVE_MAPPING, CC_MOVE_CLEANUP };
enum cc_archive_subject { CC_NAME_SOURCE, CC_NAME_FOLDER, CC_NAME_FILE };
enum cc_archive_state { CC_NAME_UNCHECKED, CC_NAME_RECORDED, CC_NAME_PENDING };
enum cc_archive_result {
    CC_NAME_UNTESTED, CC_NAME_MATCHED, CC_NAME_INACCESSIBLE, CC_NAME_TYPE,
    CC_NAME_CONTENT, CC_NAME_METADATA, CC_NAME_INCOMPLETE, CC_NAME_UNSTABLE
};
struct cc_archive_name {
    enum cc_archive_subject kind;
    enum cc_archive_state state;
    enum cc_archive_result result;
    char uuid[37], *leaf, *label, *destination;
    uint64_t bytes, completed;
};

struct cc_restore_example {
    char *reason, *path, *destination;
};

struct cc_restore_reply {
    uint64_t files, directories, empty, skipped, omitted, skipped_files;
    uint64_t missing, conflicts, unsupported, recorded_only, bytes, omitted_bytes;
    uint64_t available_bytes;
    bool all, available_only, local_owner, space_known;
    struct cc_restore_example examples[32];
    size_t samples;
};

enum cc_check_reason {
    CC_CHECK_OK,
    CC_CHECK_PENDING,
    CC_CHECK_ACCESS,
    CC_CHECK_BYTES,
    CC_CHECK_METADATA,
    CC_CHECK_UNSTABLE,
    CC_CHECK_REASONS
};
/* The first four states and run modes use the existing schedule wire order. */
enum cc_schedule_state {
    CC_SCHEDULE_DUE, CC_SCHEDULE_FAILED, CC_SCHEDULE_SKIPPED, CC_SCHEDULE_VERIFIED, CC_SCHEDULE_STATES
};
enum cc_schedule_mode {
    CC_SCHEDULE_CONFIGURED, CC_SCHEDULE_DUE_ONLY, CC_SCHEDULE_COMPLETE_SCOPE,
    CC_SCHEDULE_ONE_PATH, CC_SCHEDULE_MODES
};
struct cc_schedule_row {
    char *path;
    uint64_t bytes, success, attempt, serial, last_read, deadline;
    enum cc_check_reason reason;
    enum cc_schedule_state state;
};
struct cc_schedule_run {
    uint64_t started, finished, requested, checked, failures, skips;
    enum cc_schedule_mode mode;
    bool interrupted;
};
struct cc_schedule_version {
    uint8_t publication[32];
    uint64_t totals[CC_SCHEDULE_STATES];
};
struct cc_schedule_page {
    struct cc_schedule_run run;
    struct cc_schedule_version version;
    uint64_t days, count, selected, earliest, checked, oldest, scope_success, scope_read;
    struct cc_schedule_row *rows;
    size_t length;
};

struct cc_maintenance_reply {
    enum cc_maintenance_kind kind;
    char uuid[37], snapshot[65], token[65];
    uint8_t digest[32];
    uint64_t placements, links;
    bool has_links, untracked;
    enum cc_archive_step step;
    char *from, *to, *target, *scope;
    struct {
        struct cc_archive_total totals[CC_DIFF_CATEGORIES];
        uint64_t missing, differences;
        bool live, unverified;
    } comparison;
    struct cc_archive_name *names;
    size_t length;
    uint64_t total, offset, checked, failed;
    bool verifying;
    struct {
        uint64_t verified, missing, changed, pending, extras, candidates, ambiguous, count;
    } inspection;
    struct cc_restore_reply restore;
    struct cc_schedule_page schedule;
};

void cc_maintenance_clear(struct cc_maintenance_reply *reply);

/* Optional private result streams. One record at a time, never an on-disk
 * archive format. cc_job.links supplies the mapping stream. Inspection
 * findings use cc_job.output. The caller owns both streams. */
enum cc_detail_kind {
    CC_DETAIL_MAPPING, CC_DETAIL_FINDING, CC_DETAIL_FILE, CC_DETAIL_FOLDER, CC_DETAIL_OMITTED
};
struct cc_archive_detail {
    enum cc_detail_kind kind;
    char *path, *destination;
    char *source, *finding;
    uint64_t bytes;
    int64_t mtime_ns;
    uint32_t mode, uid, gid;
    char *availability, *conflict, *metadata;
};
bool cc_archive_detail_read(FILE *stream, struct cc_archive_detail *row);
void cc_archive_detail_clear(struct cc_archive_detail *row);
#endif
