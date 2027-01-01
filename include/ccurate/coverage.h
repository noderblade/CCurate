#ifndef CC_COVERAGE_H
#define CC_COVERAGE_H
#include "ccurate/base.h"

/* Content buckets count distinct verified nonempty keys. All other buckets
 * count original paths, exclusion rules or scopes with unknown coverage. */
enum cc_coverage_bucket {
    CC_COV_PLANNED,
    CC_COV_OMITTED,
    CC_COV_REVIEWED,
    CC_COV_UNREVIEWED,
    CC_COV_UNRESOLVED,
    CC_COV_EXCLUDED,
    CC_COV_UNAVAILABLE,
    CC_COV_OUTSIDE,
    CC_COV_VERIFIED,
    CC_COV_PENDING,
    CC_COV_MISSING,
    CC_COV_NAMES,
    CC_COV_MARKERS,
    CC_COV_METADATA,
    CC_COV_COUNT
};

static inline const char *cc_coverage_name(enum cc_coverage_bucket category)
{
    static const char *const names[CC_COV_COUNT] = {
        "planned", "omitted", "reviewed", "unreviewed", "unresolved", "excluded", "unavailable",
        "outside", "verified", "pending", "missing", "path-gaps", "marker-gaps", "metadata-gaps"};
    return names[category];
}

#define CC_COVERAGE_LIMIT 100
struct cc_coverage_total {
    uint64_t count, bytes;
};

struct cc_coverage_item {
    char uuid[37], *path;
    uint64_t bytes;
};

/* An explicit check can lend its observations to subsequent pages of that
 * calculation. This is display evidence only. No job can authorize writes
 * or suppress an audit with it. Validate the publication before use. */
struct cc_coverage_evidence {
    char uuid[37];
    uint8_t digest[32];
    size_t count;
    uint8_t outcomes[];
};

enum cc_goal_progress {
    CC_GOAL_UNKNOWN,
    CC_GOAL_UNCHECKED,
    CC_GOAL_EMPTY,
    CC_GOAL_INCOMPLETE,
    CC_GOAL_MET
};

struct cc_coverage_page {
    enum cc_goal_progress all, subset, decisions;
    struct cc_coverage_total totals[CC_COV_COUNT];
    enum cc_coverage_bucket filter;
    struct cc_coverage_item rows[CC_COVERAGE_LIMIT];
    uint64_t offset;
    size_t length;
    bool archive, stale;
    char archive_id[37];
    struct cc_coverage_evidence *observed;
    const struct cc_coverage_evidence *prior;
};

void cc_coverage_clear(struct cc_coverage_page *page);
#endif
