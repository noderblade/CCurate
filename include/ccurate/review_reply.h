#ifndef CCURATE_REVIEW_REPLY_H
#define CCURATE_REVIEW_REPLY_H

#include "project.h"
#include "loss.h"

/* Optional read-only desktop replies. The caller zeroes the reply and owns it
 * until clear or the next cc_run. Paths are native bytes. A failed placement
 * preview can still return a bounded page of conflict pairs for correction. */
enum cc_review_kind {
    CC_REVIEW_NONE,
    CC_REVIEW_REPORT,
    CC_REVIEW_MANUAL,
    CC_REVIEW_LOSS,
    CC_REVIEW_BATCH,
    CC_REVIEW_CONFLICTS,
    CC_REVIEW_MARKS,
    CC_REVIEW_PLACEMENTS,
    CC_REVIEW_MATRIX,
    CC_REVIEW_EDIT,
    CC_REVIEW_PREFLIGHT,
    CC_REVIEW_REPLACEMENT
};

struct cc_report_preview {
    struct {
        char uuid[37], *path;
    } examples[5];
    size_t count;
    uint64_t files, logical, bytes, covered_bytes, groups, covered_groups;
    uint64_t empty, sources, unknown, unresolved, pending;
    bool usage;
};

struct cc_manual_review {
    uint64_t files, bytes, incomplete, offline, readable;
    char token[65];
};

struct cc_review_notice {
    char uuid[37], *path, *requested, *existing;
    const char *reason; /* static omission reason */
    bool planned;
};

struct cc_review_side {
    char uuid[37], *path, *dest;
    bool planned;
};

struct cc_review_conflict {
    struct cc_review_side side[2];
};

struct cc_batch_impact {
    uint64_t added, extra, total, duplicates, skipped, logical, distinct, empty, folders, overlap;
    uint64_t offset;
    size_t length, collisions;
    struct cc_review_notice *notices;
    struct cc_review_conflict *conflicts;
};

enum cc_placement_state {
    CC_PLACEMENT_DRAFT,
    CC_PLACEMENT_NEW_FOLDER,
    CC_PLACEMENT_DIRECTORY,
    CC_PLACEMENT_SELECTED,
    CC_PLACEMENT_ALTERNATE,
    CC_PLACEMENT_OFFLINE,
    CC_PLACEMENT_MISSING,
    CC_PLACEMENT_REVIEW
};

struct cc_placement_row {
    char uuid[37], *path, *dest, *original_label, *supplier_label;
    uint64_t bytes, paths;
    int64_t modified;
    uint32_t mode;
    enum cc_placement_state state;
};

struct cc_placement_page {
    struct cc_placement_row *rows;
    size_t length;
    uint64_t total, offset;
    bool approved;
};

struct cc_matrix_link {
    uint32_t a, b;
    uint64_t groups, bytes, exclusive, elsewhere;
};
struct cc_matrix_set {
    uint8_t members[4096 / 8]; /* bit i names checked source i */
    uint64_t groups, bytes;
};
struct cc_matrix_page {
    size_t count, links, path_bins, length;
    uint64_t combinations, groups, bytes, unverified, single_groups, single_bytes;
    struct cc_matrix_link *edges;
    struct cc_multiplicity *bins; /* count source bins, then path bins */
    struct cc_matrix_set *sets;
};

struct cc_review_mark {
    char uuid[37], *path;
};

struct cc_preflight_review {
    uint64_t payload, rounded, block, attrs, ledger, growth, available;
    size_t files, reuse, staged, dirs, completed, folders, local_owners, log_only, conflicts;
    long link_limit;
    bool no_attrs, readable_attrs, space_known;
    size_t examples;
    char *matches[100];
};

struct cc_edit_review {
    uint64_t count, bytes, empty, folders, before, after;
    size_t parents;
    struct {
        char *path;
        uint64_t before, after;
    } parent[2];
};

struct cc_review_reply {
    enum cc_review_kind kind;
    char snapshot[65];
    union {
        struct cc_report_preview report;
        struct cc_manual_review manual;
        struct cc_loss_review loss;
        struct cc_batch_impact impact;
        struct cc_replacement replacement;
        struct cc_edit_review edit;
        struct cc_preflight_review preflight;
        struct cc_placement_page placements;
        struct cc_matrix_page matrix;
        struct {
            struct cc_review_mark *items;
            size_t count;
            bool whole;
        } marks;
    };
};

void cc_review_reply_clear(struct cc_review_reply *reply);

#endif
