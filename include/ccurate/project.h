#ifndef CC_PROJECT_H
#define CC_PROJECT_H
#include "ccurate/catalog.h"
#include "ccurate/scratch.h"
#include "ccurate/root.h"
#include "ccurate/transfer.h"

#include "ccurate/status.h"

struct cc_source {
    char *uuid, *token, *file, *binding, *label;
    struct cc_catalog *catalog;
    const struct cc_info *info;
    char volume[64];
    int64_t root_birth_ns;
    struct cc_root_hint observed;
    /* Discovery is transient. A view borrows the previous path from its image. */
    char *saved_binding;
    enum cc_connection connection;
    int pinned_root_plus_one; /* borrowed descriptor for one execution, zero if absent */
    int binding_error; /* transient errno from opening or observing this root */
    bool online, volume_conflict;
};
/* A stamp is shared by approvals from one source publication. No mutable
 * catalog row index or mount path participates in the approved result. */
struct cc_stamp {
    char *label, *root, *token;
    uint32_t source, stored;
};
struct cc_fact {
    char *alias; /* NULL for the selected path, owned by cc_selection */
    uint8_t *metadata;
    int64_t mtime_ns, atime_ns, ctime_ns, btime_ns;
    uint32_t stamp, mode, uid, gid, metadata_size, meta_flags;
};
/* Reserved for explicit output folders with no catalog or original path. */
#define CC_NO_SOURCE UINT32_MAX
struct cc_selection {
    char *path, *dest;
    struct cc_key key;
    struct cc_fact *facts; /* span in project-owned storage, valid across undo and redo */
    uint32_t source, kind, n_facts;
};
enum cc_edit { CC_EDIT_NONE, CC_EDIT_DROP, CC_EDIT_RESTORE, CC_EDIT_RENAME, CC_EDIT_ORIGIN,
               CC_EDIT_REPLACE };
struct cc_span {
    size_t first, length;
};
struct cc_delta {
    struct cc_scratch saved_rows, ranges;
    struct cc_selection *saved;
    struct cc_span *spans;
    char *from, *to;
    size_t n, n_spans;
    enum cc_edit op;
};
#define CC_MAX_EDITS 32
struct cc_history {
    struct cc_delta edits[CC_MAX_EDITS];
    size_t count, cursor;
};
enum cc_goal { CC_GOAL_ALL, CC_GOAL_SUBSET, CC_GOAL_DECIDE };
enum cc_decision_kind { CC_REVIEWED, CC_REJECTED, CC_TAG, CC_COLLECTION };
struct cc_decision {
    char *path, *name;
    struct cc_key *key; /* present only for labels on verified nonempty content */
    uint32_t source;
    enum cc_decision_kind kind;
};
struct cc_project {
    struct cc_project_image *image; /* immutable storage when reading a shared view */
    char *location; /* current project path for discovery guards, never serialized */
    uint64_t planned_bytes;
    struct cc_history history;
    struct cc_decision *decisions;
    size_t n_decisions;
    enum cc_goal goal;
    size_t duplicates;
    char *name, *layout, *notes;
    char archive[37], revision[37], snapshot[65];
    uint8_t prior[32];
    struct cc_source *sources;
    /* Process-local backing for the dense tables. A view borrows the
     * frozen image and owns only any tables it separately reconciles. */
    struct cc_scratch placements, destination_order, key_table, decision_rows;
    struct cc_fact_block *fact_blocks;
    struct cc_selection *items;
    struct cc_selection **by_destination; /* validated order, owned by a project image */
    struct cc_stamp *stamps;
    size_t n_stamps;
    size_t count, n, capacity, slots;
    size_t *index;
    bool approved, stale, missing;
};
void cc_project_close(struct cc_project *p);
int cc_project_read(const char *file, struct cc_project *p, struct cc_error *err);
/* Query only. Use cc_project_read for validation, writes and edit previews. */
int cc_project_view(const char *file, struct cc_project *p, struct cc_error *err);
int cc_project_store(const char *file, struct cc_project *p, bool create, struct cc_error *err);
int cc_guard(const char *key, bool exclusive, struct cc_error *err);
#ifdef __linux__
/* One-way transition for the calling media worker thread. */
int cc_prepare_review_guards(const struct cc_project *p, struct cc_error *err);
#endif
char *cc_canonical(const char *path);
bool cc_under(const char *root, const char *path);
int cc_source_id(struct cc_project *p, const char *uuid);
bool cc_rejected(const struct cc_project *p, size_t source, const char *path);
bool cc_reviewed(const struct cc_project *p, size_t source, const char *path);
int cc_decide(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err);
void cc_decision_detach(struct cc_project *p, size_t source);
int cc_decision_prune(struct cc_project *p, struct cc_error *err);
int cc_project_snapshot(const struct cc_project *p, const char revision[37], size_t count,
                        char snapshot[65], struct cc_error *err);
int cc_browse_sources(struct cc_project *p, struct cc_error *err);
int cc_open_sources(struct cc_project *p, struct cc_error *err);
int cc_path_order(const char *left, const char *right);
int cc_plan_check(struct cc_project *p, struct cc_error *err);
bool cc_covered(struct cc_project *p, const struct cc_entry *e, size_t source);
/* A preview owns copies of the requested page of omitted and duplicate names.
 * The private project image is discarded after every preview or failed edit. */
struct cc_plan_notice {
    size_t source;
    char *path, *requested, *existing;
    const char *reason;
};
struct cc_result_row {
    size_t source;
    uint64_t row;
};

struct cc_conflict {
    const struct cc_selection *left, *right;
};
struct cc_batch {
    const char *folder;
    struct cc_result_row *results;
    size_t count, capacity;
    size_t before, skipped, empty, folders, shown;
    uint64_t logical, overlap, offset, limit;
    struct cc_plan_notice *notices;
    struct cc_conflict *conflicts;
    size_t collisions;
    uint8_t *seen;
    bool eligible, preview;
};
void cc_batch_clear(struct cc_batch *batch);
int cc_plan_mixed(struct cc_project *p, struct cc_batch *batch, int n, char **args,
                  struct cc_error *err);
int cc_plan_batch(struct cc_project *p, size_t source, int n, char **pairs, bool preview,
                  struct cc_error *err);
void cc_forget(struct cc_project *p);
void cc_approval_exclude(struct cc_project *p, size_t source, const char *path);
int cc_approved_donor(const struct cc_project *p, const struct cc_selection *a, uint32_t index,
                      struct cc_error *err);
int cc_plan_swap(struct cc_project *p, bool redo, struct cc_error *err);
const struct cc_selection *cc_destination(const struct cc_project *p, const char *dest);
int cc_prefer_many(struct cc_project *p, size_t n, char **args, struct cc_error *err);
int cc_prefer(struct cc_project *p, const char *dest, const char *uuid, const char *path,
              struct cc_error *err);
int cc_archive_folder(const struct cc_project *p, const char *target, char *path,
                      const char *token, struct cc_error *err);
int cc_manage_archive(struct cc_project *p, const char *target, int n, char **args,
                      struct cc_error *err);
int cc_exposure(struct cc_project *p, int n, char **ids, struct cc_error *err);
int cc_donors(struct cc_project *p, struct cc_error *err);
int cc_plan_mkdir(struct cc_project *p, const char *path, struct cc_error *err);
struct cc_replacement {
    const char *duplicate;
    char token[65], hash[129];
    uint64_t old_size, new_size, before, after, attrs;
    uint32_t mode;
    int64_t mtime;
};
int cc_plan_replace(struct cc_project *p, const char *dest, const char *target, const char *token,
                    struct cc_replacement *review, struct cc_error *err);
int cc_plan_edit(struct cc_project *p, const char *old, const char *new_name, struct cc_error *err);
struct cc_target {
    const char *root, *file, *expected;
    int fd;
    bool execute;
};
int cc_prepare_selection(struct cc_project *p, struct cc_selection *a, struct cc_error *err);
int cc_plan_run(struct cc_project *p, const struct cc_target *target, struct cc_error *err);
int cc_plan_status(struct cc_project *p, const char *target, int fd, uint64_t offset,
                   uint64_t limit, struct cc_error *err);
int cc_plan_verify(struct cc_project *p, const char *target, int fd, struct cc_migration *report,
                   struct cc_error *err);
typedef int (*cc_match_fn)(const char *uuid, struct cc_entry *entry, uint64_t paths, size_t sources,
                           void *context);
/* A digest-level view does not resolve a path until the result needs one.
 * Source and group are local references to this checked project snapshot. */
typedef int (*cc_group_fn)(void *ctx, size_t source, const struct cc_group *group,
                           uint64_t paths, size_t sources, struct cc_error *err);
int cc_visit_groups(struct cc_project *p, int n, char **ids, const char *dimension,
                    const char *value, cc_group_fn visit, void *ctx, struct cc_error *err);
int cc_filtered_content(struct cc_project *p, int n, char **ids, const char *dimension,
                        const char *value, uint64_t offset, uint64_t limit, cc_match_fn visit,
                        void *context, struct cc_error *err);
int cc_content(struct cc_project *p, uint64_t offset, uint64_t limit, cc_match_fn visit,
               void *context, struct cc_error *err);
int cc_capacity(struct cc_project *p, int n, char **ids, struct cc_error *err);
struct cc_totals {
    uint64_t groups, bytes, covered_groups, covered_bytes;
};
int cc_scope_totals(struct cc_project *p, int n, char **ids, struct cc_totals *out,
                    struct cc_error *err);
/* Catalog-local group positions are meaningful only in this open publication. */
struct cc_group_map {
    uint16_t *sources;
    uint64_t *paths;
    uint8_t *marked, *covered;
};
int cc_scope_maps(struct cc_project *p, int n, char **ids, struct cc_group_map *maps,
                  struct cc_totals *marked, struct cc_error *err);
int cc_group_maps(struct cc_project *p, struct cc_group_map *maps, struct cc_totals *marked,
                  struct cc_error *err);
int cc_combinations(struct cc_project *p, int n, char **ids, uint64_t offset, uint64_t limit,
                    struct cc_error *err);
int cc_compare(struct cc_project *p, int n, char **ids, struct cc_error *err);
int cc_matches(struct cc_project *p, const struct cc_key *key, struct cc_placement *item,
               uint64_t *paths, uint64_t *sources, struct cc_error *err);
int cc_matching_sources(struct cc_project *p, const struct cc_key *key, uint64_t *paths,
                        uint64_t *sources, struct cc_row_sources *row, struct cc_error *err);
void cc_drop_placement(struct cc_placement *item);
#endif
