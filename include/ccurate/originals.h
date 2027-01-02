#ifndef CC_ORIGINALS_H
#define CC_ORIGINALS_H

#include "base.h"

enum { CC_ORIGIN_RULES = 8 };

enum cc_origin_state {
    CC_ORIGIN_SELECTED, CC_ORIGIN_AVAILABLE, CC_ORIGIN_REJECTED, CC_ORIGIN_PARTIAL,
    CC_ORIGIN_FROZEN, CC_ORIGIN_BLOCKED, CC_ORIGIN_TIE, CC_ORIGIN_KEEP, CC_ORIGIN_OFFER,
    CC_ORIGIN_FOLDER, CC_ORIGIN_EMPTY
};

static inline const char *cc_origin_name(enum cc_origin_state state)
{
    static const char *const names[] = {"selected", "available", "rejected", "partial",
                                        "frozen", "blocked", "tie", "keep", "offer",
                                        "folder", "empty file"};
    return names[state];
}

struct cc_origin_row {
    char *dest, *current_path; /* Plan review only. */
    char current_uuid[37], uuid[37];
    char *path;
    enum cc_origin_state state;
    const char *reasons[CC_ORIGIN_RULES]; /* Immutable literals, in priority order. */
    int64_t modified;
    size_t attributes;
    uint32_t mode;
    bool tied;
};

/* The caller zeroes the page and supplies rows and capacity. The page owns
 * all raw path bytes until cc_origin_page_clear or the next cc_run. A plan
 * review has one row per placement, including unrankable folders and empty
 * files with only dest and state. A single-file view has one row per alias. */
struct cc_origin_page {
    struct cc_origin_row *rows;
    size_t capacity, length;
    uint64_t offset, total, bytes;
    char snapshot[65], selected_uuid[37], *selected_path;
    bool ready, batch, frozen;
};

void cc_origin_page_clear(struct cc_origin_page *page);

#endif
