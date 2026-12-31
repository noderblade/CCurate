#ifndef CC_PROJECT_H
#define CC_PROJECT_H
#include "ccurate/catalog.h"
#include "ccurate/transfer.h"

struct cc_source {
    char *uuid, *token, *file, *binding, *label;
    struct cc_catalog *catalog;
    const struct cc_info *info;
    bool online;
};
struct cc_selection {
    char *path, *dest;
    struct cc_key key;
    uint32_t source, kind;
};
enum cc_edit { CC_EDIT_NONE, CC_EDIT_DROP, CC_EDIT_RESTORE, CC_EDIT_RENAME };
struct cc_delta {
    struct cc_selection *saved;
    size_t *positions, n;
    enum cc_edit op;
    bool redo;
};
struct cc_project {
    struct cc_delta edit;
    size_t duplicates;
    char *name, *layout, *notes;
    char archive[37], revision[37], snapshot[65];
    uint8_t prior[32];
    struct cc_source *sources;
    struct cc_selection *items;
    size_t count, n, capacity, slots;
    size_t *index;
    bool approved, stale, missing;
};
void cc_project_close(struct cc_project *p);
int cc_project_read(const char *file, struct cc_project *p, struct cc_error *err);
int cc_project_store(const char *file, struct cc_project *p, bool create, struct cc_error *err);
int cc_guard(const char *key, bool exclusive, struct cc_error *err);
char *cc_canonical(const char *path);
bool cc_under(const char *root, const char *path);
int cc_source_id(struct cc_project *p, const char *uuid);
int cc_open_sources(struct cc_project *p, struct cc_error *err);
int cc_plan_check(struct cc_project *p, struct cc_error *err);
bool cc_covered(struct cc_project *p, const struct cc_entry *e, size_t source);
int cc_plan_batch(struct cc_project *p, size_t source, int n, char **pairs, bool preview,
                  struct cc_error *err);
void cc_forget(struct cc_project *p);
int cc_plan_swap(struct cc_project *p, bool redo, struct cc_error *err);
int cc_exposure(struct cc_project *p, int n, char **ids, struct cc_error *err);
int cc_donors(struct cc_project *p, struct cc_error *err);
int cc_plan_edit(struct cc_project *p, const char *old, const char *new_name, struct cc_error *err);
struct cc_target {
    const char *root, *file, *expected;
    int fd;
    bool execute;
};
int cc_plan_run(struct cc_project *p, const struct cc_target *target, struct cc_error *err);
typedef int (*cc_match_fn)(const char *uuid, struct cc_entry *entry, uint64_t paths, size_t sources,
                           void *context);
int cc_content(struct cc_project *p, uint64_t offset, uint64_t limit, cc_match_fn visit,
               void *context, struct cc_error *err);
int cc_capacity(struct cc_project *p, int n, char **ids, struct cc_error *err);
int cc_compare(struct cc_project *p, int n, char **ids, struct cc_error *err);
int cc_matches(struct cc_project *p, const struct cc_key *key, struct cc_placement *item,
               uint64_t *paths, uint64_t *sources, struct cc_error *err);
void cc_drop_placement(struct cc_placement *item);
#endif
