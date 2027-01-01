#ifndef CC_FOLDERS_H
#define CC_FOLDERS_H

#include "base.h"

struct cc_folder_total {
    uint64_t groups, bytes;
};

enum cc_difference {
    CC_FOLDER_UNKNOWN,
    CC_FOLDER_EXTRA,
    CC_FOLDER_MISSING,
    CC_FOLDER_RENAMED,
    CC_FOLDER_CONFLICT,
    CC_FOLDER_SAME
};

static inline const char *cc_difference_name(enum cc_difference state)
{
    static const char *const names[] = {"unknown", "extra",    "missing",
                                        "renamed", "conflict", "same"};
    return names[state];
}

struct cc_folder_row {
    char *path[2]; /* Candidate path, or relative reference and candidate names. */
    union {
        struct {
            char uuid[37];
            struct cc_folder_total all, shared;
            uint64_t unknown;
        } candidate;
        struct {
            uint64_t bytes[2];
            int64_t modified[2];
            enum cc_difference state;
            bool metadata_changed;
        } pair;
    };
};

/* Supply a zero-initialized page with caller-owned rows and capacity. Each
 * path belongs to this page until cc_folder_page_clear or the next run. */
struct cc_folder_page {
    struct cc_folder_row *rows;
    size_t capacity, length, total;
    struct cc_folder_total left, right, shared;
    uint64_t unknown;
    size_t left_count, right_count, matched;
    bool detail, ready;
};

void cc_folder_page_clear(struct cc_folder_page *page);

#endif
