#ifndef CC_BASE_H
#define CC_BASE_H
#include <signal.h>
#include <stdatomic.h>
#include "ccurate/diagnostics.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

struct cc_error {
    char message[1024];
};
struct cc_key {
    uint8_t sha512[64];
    uint64_t size;
};
enum cc_kind { CC_FILE = 1, CC_DIR, CC_LINK, CC_SPECIAL };
#define CC_META_PARTIAL 1u
#define CC_META_LOCAL_OWNER 2u
/* Portable observation categories, independent of host errno numbers. */
enum cc_read_issue {
    CC_READ_OK,
    CC_READ_DENIED,
    CC_READ_MISSING,
    CC_READ_OPEN,
    CC_READ_BUSY,
    CC_READ_LOCK,
    CC_READ_CHANGED,
    CC_READ_DATA,
    CC_READ_LENGTH,
    CC_READ_STAT
};
enum cc_attribute_issue {
    CC_ATTR_OK,
    CC_ATTR_UNOBSERVED,
    CC_ATTR_DENIED,
    CC_ATTR_LIST,
    CC_ATTR_VALUE,
    CC_ATTR_LIMIT,
    CC_ATTR_MEMORY,
    CC_ATTR_CHANGED
};
struct cc_entry {
    uint64_t row;
    char *path; /* caller frees using cc_entry_clear */
    uint8_t *metadata;
    size_t metadata_size;
    struct cc_key key; /* size valid even if unverified */
    int64_t mtime_ns, atime_ns, ctime_ns, btime_ns;
    uint32_t mode, uid, gid, meta_flags;
    enum cc_kind kind;
    bool verified;
    uint8_t read_issue, attribute_issue;
    uint8_t format_hint; /* header observation only, never part of identity */
};
struct cc_group {
    struct cc_key key;
    uint64_t index, count, locator;
};
struct cc_info {
    char uuid[37], token[37];
    const char *root, *label, *note;
    const char *const *exclude;
    size_t n_exclude;
    uint64_t rows, files, groups, logical_bytes, unique_bytes, unverified, empty, dirs;
    uint64_t metadata_partial, issues;
    int64_t scanned;
};
void cc_entry_clear(struct cc_entry *entry);
int cc_fail(struct cc_error *err, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int cc_uuid(char out[37], struct cc_error *err);
#ifndef _WIN32
/* A successful lock is held for the lifetime of the open file description. */
bool cc_read_guard(int fd);
#endif
int cc_hash_fd(int fd, struct cc_key *out, struct cc_error *err); /* reads from current position */
int cc_hash_observed(int fd, struct cc_key *out, uint8_t *hint, struct cc_error *err);
/* Optional progress receives bytes processed at MiB boundaries during a read. */
int cc_hash_stream(int fd, struct cc_key *out, uint8_t *hint,
                   void (*progress)(void *context, uint64_t bytes), void *context,
                   struct cc_error *err);
uint8_t cc_format_hint(const unsigned char *prefix, size_t length);
const char *cc_format_name(unsigned int hint);
int cc_sha256(const void *data, size_t len, uint8_t out[32]);
int cc_key_cmp(const struct cc_key *a, const struct cc_key *b);
char *cc_join(const char *root, const char *rel);
bool cc_alternate_stream(const void *name, size_t length);
bool cc_valid_path(const char *rel); /* nonempty safe POSIX relative path */
void cc_hex(const uint8_t *in, size_t len, char *out);
extern _Thread_local atomic_int cc_interrupted;
extern _Thread_local atomic_int *cc_stop_token;
/* All nonzero values request a safe stop. Copy records the user's intent. */
enum cc_stop_reason { CC_STOP_PAUSE = 1, CC_STOP_CANCEL = 2 };
#define cc_cancelled (*(cc_stop_token ? cc_stop_token : &cc_interrupted))
typedef void (*cc_progress_fn)(void *context, const char *message);
void cc_progress(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
FILE *cc_output(void);
struct cc_review {
    int fd;
    bool portable_names;
    char uuid[37];
    char snapshot[65];
};
/* Optional, zero-initialized, single-owner aggregate cache. */
struct cc_compare_cache {
    struct cc_summary *last;
    uint64_t hits, merges;
};
void cc_compare_clear(struct cc_compare_cache *cache);
/* The caller zeroes the reply and frees sources after consumption.
 * Counts cover available catalogs only. A partial reply cannot establish
 * that content is exclusive to a source. */
struct cc_overlap_row {
    char uuid[37];
    uint64_t groups, bytes, unresolved;
};
struct cc_multiplicity {
    uint64_t copies, groups, bytes;
};
struct cc_overview {
    struct cc_overlap_row *sources;
    size_t count, requested;
    /* Nonempty buckets in ascending order, owned by sources. */
    const struct cc_multiplicity *by_source, *by_path;
    size_t source_bins, path_bins;
    uint64_t groups, bytes, outside, single, unresolved, pending;
};
/* Owned by one results or directory worker at a time. No catalog handles. */
struct cc_directory_cache {
    struct cc_directory_index *last;
    struct cc_search_index *results;
    struct cc_folder_index *ranking, *comparison;
    uint64_t hits, builds;
};
void cc_directory_clear(struct cc_directory_cache *cache);
/* Shared by concurrent readers. Initialize to zero. A retained revision
 * owns neither catalog handles nor observations of live source roots. */
struct cc_project_cache {
    struct cc_project_image *last;
    uint64_t hits, loads, generation;
    bool loading;
};
void cc_project_cache_clear(struct cc_project_cache *cache);
/* Ephemeral project ordinals for one visible row. The count shown by the
 * listing remains authoritative when more than twelve sources match. */
#define CC_ROW_SOURCES 12
struct cc_row_sources {
    uint32_t index[CC_ROW_SOURCES];
    size_t count;
};
/* Shared by new-source scans and a serialized refresh in one workspace.
 * Release after every cc_run using this batch has returned. */
struct cc_scan_batch;
struct cc_scan_batch *cc_scan_batch_new(void);
void cc_scan_batch_free(struct cc_scan_batch *batch);

/* Presentation only. One bit per source row observed in an explicit
 * destination check. Never a source of approval or transfer evidence. */
struct cc_directory_mask {
    char uuid[37], token[37], snapshot[65];
    uint64_t rows;
    uint8_t hidden[];
};
/* Supply zero-initialized storage with items and capacity set. Returned
 * paths belong to this page until cc_listing_clear or the next cc_run.
 * A failed request releases partial rows. No catalog handles are retained. */
struct cc_listing_item {
    char *path;
    /* Virtual output returns the destination in path, placement count in
     * paths and aggregate bytes in key.size. Synthetic folders lack an origin. */
    char *original_path;
    char uuid[37];
    struct cc_key key;
    uint64_t paths, sources;
    int64_t modified, created;
    uint32_t mode, uid, gid;
    enum cc_kind kind;
    bool verified, incomplete, planned, reviewed, rejected;
};
enum cc_listing_proof {
    CC_LIST_ALL,
    CC_LIST_UNCHECKED,
    CC_LIST_UNAVAILABLE,
    CC_LIST_CHECKED
};
struct cc_listing {
    struct cc_listing_item *items;
    size_t capacity, length;
    uint64_t matches, total, offset;
    bool ready, partial;
    enum cc_listing_proof proof;
    uint64_t hidden, uncertain;
    char token[65];
};

/* Release all paths and reset the header. The caller owns the item array. */
void cc_listing_clear(struct cc_listing *list);

struct cc_verification {
    char revision[37];
    bool project;
};

enum { CC_SCAN_MIN_MS = 100, CC_SCAN_DEFAULT_MS = 250, CC_SCAN_MAX_MS = 5000 };

static inline unsigned cc_scan_interval(unsigned ms)
{
    return ms >= CC_SCAN_MIN_MS && ms <= CC_SCAN_MAX_MS ? ms : CC_SCAN_DEFAULT_MS;
}

/* Optional live scanner observations. A path is borrowed only for the
 * callback. Empty regular files count, links and other entries do not.
 * Discovery is never evidence for publication or digest reuse. */
enum cc_scan_phase {
    CC_SCAN_IDLE, CC_SCAN_DISCOVER, CC_SCAN_LIST, CC_SCAN_READ, CC_SCAN_FILE,
    CC_SCAN_REUSED, CC_SCAN_PENDING, CC_SCAN_VERIFY
};
struct cc_scan_progress {
    enum cc_scan_phase phase;
    const char *path;
    bool total_known;
    uint64_t discovered, completed, size, bytes_read;
    uint64_t unverified, reused, retries, metadata_partial;
    double seconds, bytes_per_second, file_eta;
    /* Logical bytes per regular path, including reused and pending entries.
     * The current read contributes once, even on a retry. The traversal ETA
     * excludes discovery and publication. A negative ETA means unknown. */
    bool bytes_known;
    uint64_t processed_bytes, total_bytes;
    double scan_eta;
};

/* An opt-in, immutable Disk Usage snapshot. Positions are zero based. Each
 * row is a caller-owned, escaped TSV string with no terminating newline.
 * Out-of-range positions return NULL. The snapshot owns all path bytes. */
struct cc_usage_index;
size_t cc_usage_index_count(const struct cc_usage_index *index);
char *cc_usage_index_row(const struct cc_usage_index *index, size_t position);
void cc_usage_index_free(struct cc_usage_index *index);

struct cc_job {
    bool history_unavailable; /* Output for execute, independent of archive success. */
    struct cc_verification *verification; /* Filled only on a complete check. */
    const char *focus; /* optional catalog path to retain when reordering a directory */
    const char *focus_source; /* exact source UUID for an explicit result reorder */
    const struct cc_directory_mask *mask;
    struct cc_directory_mask **save_mask; /* optional caller-owned output, free after use */
    struct cc_scan_batch *scan_batch;
    struct cc_project_cache *project_cache;
    struct cc_directory_cache *directory;
    /* Read-only order from one explicit Files check, for scrolling only.
     * The owner retains it until this job finishes. Never a live check. */
    const struct cc_directory_cache *checked_directory;
    struct cc_compare_cache *comparisons;
    bool matrix_counts; /* Include exact two-source counts in every positive link. */
    bool native_usage; /* indexed GTK measurement, no formatted CLI rows */
    bool index_usage; /* index siblings, buckets, members or archive differences */
    struct cc_usage_index *usage_index; /* initialize to NULL, caller frees after use */
    struct cc_overview *overview; /* Explorer and capacity, without CLI rows */
    struct cc_folder_page *folders; /* optional folder ranking or difference page */
    struct cc_origin_page *origins; /* optional alias ranking or plan review */
    struct cc_review_reply *review_reply; /* report, manual scope or placement preview */
    struct cc_statistics_page *statistics; /* optional metric, location or evidence page */
    struct cc_pending_list *pending_list; /* optional catalog issues, ordered by row */
    struct cc_order_reply *source_order; /* optional source ranking and dependency page */
    struct cc_queue_reply *queue; /* local checkpoints or a checked archive queue */
    struct cc_inspection *inspection; /* optional catalog detail, checked path or live bytes */
    struct cc_listing *listing; /* optional directory, ordered or virtual output rows */
    struct cc_decision_reply *decisions; /* optional item, labels or bounded members */
    struct cc_plan_check *plan_check; /* optional catalog validation or archive reconciliation */
    struct cc_maintenance_reply *maintenance; /* optional archive review, mappings or inspection */
    struct cc_coverage_page *coverage; /* optional output for scoped coverage */
    struct cc_status *status; /* optional caller-owned status response */
    struct cc_folder_check *folder_check; /* optional direct child counts, valid on success */
    struct cc_binding_report *binding_report; /* optional root review */
    struct cc_exclusion_review *exclusion; /* optional catalog rules or impact review */
    struct cc_removal_impact *removal; /* optional source removal review */
    struct cc_review *target;
    const char *review_token; /* CLI cross-process review, empty until supplied */
    FILE *output;
    bool available_only, local_owner, all_originals, portable_names;
    FILE *issues; /* optional complete diagnostic stream, including rows beyond previews */
    FILE *exposure; /* optional private stream of every affected content key */
    FILE *links; /* optional private stream of reviewed archive mappings */
    const char *expected;
    atomic_int *cancel;
    cc_progress_fn progress;
    void (*scan_progress)(void *context, const struct cc_scan_progress *sample);
    unsigned scan_progress_ms; /* Snapshot per job, zero selects the default. */
    void *context;
    void (*visible_sources)(void *context, const struct cc_row_sources *row);
};
extern _Thread_local struct cc_job *cc_active_job;
int cc_run(struct cc_job *job, int argc, char **argv, struct cc_error *err);
#endif
