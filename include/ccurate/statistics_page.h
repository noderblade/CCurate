#ifndef CC_STATISTICS_PAGE_H
#define CC_STATISTICS_PAGE_H
#include "ccurate/inspection.h"

enum { CC_STATS_ROWS = 100, CC_STATS_METRICS = 18 };

struct cc_stat_metric {
    const char *key;
    uint64_t count, bytes;
};

struct cc_observed_source {
    char uuid[37];
    const char *state;
    bool inside, missing;
    int64_t scanned;
    uint64_t unverified, exclusions;
};

struct cc_stat_item {
    char uuid[37];
    char *path;
    uint64_t bytes;
};

struct cc_recorded_copy {
    const char *state;
    char *path, *supplier_label, *supplier_path;
    char supplier[37];
    enum cc_kind kind;
    uint64_t bytes, completed;
};

struct cc_stat_ledger {
    char uuid[37];
    uint8_t digest[32];
    bool connected;
    uint64_t count, bytes, pending, names, folders;
    int64_t verified;
};

/* Zero-initialize before the first query. A scope returns metric rows,
 * file locations, a live check or recorded placements. Rows own all paths,
 * including the original filename bytes. Keys and state labels are static.
 * Retain nothing past cc_statistics_clear or the next cc_run. */
struct cc_statistics_page {
    struct cc_stat_metric metrics[CC_STATS_METRICS];
    struct cc_observed_source *observed;
    size_t n_metrics, n_sources;
    struct cc_inspection inspection;
    struct cc_location locations[CC_STATS_ROWS];
    const char *availability;
    int64_t observed_at, verified_at;
    struct cc_stat_item items[CC_STATS_ROWS];
    struct cc_recorded_copy copies[CC_STATS_ROWS];
    struct cc_stat_ledger ledger;
    size_t length;
    uint64_t total, offset;
    bool partial, ready;
};
void cc_statistics_clear(struct cc_statistics_page *page);

#endif
