#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef CC_TRANSFER_INTERNAL_H
#define CC_TRANSFER_INTERNAL_H

#include "ccurate/transfer.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#define CC_CONTROL ".ccurate"
#define CC_LEDGER "archive.ccr"
#define CC_DIR_FLAGS (O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW)
#define CC_READ_FLAGS (O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)

enum cc_record_kind { CC_INTENT = 1, CC_READY, CC_COMPLETE, CC_MAPPING };
struct cc_operation {
    struct cc_placement item;
    uint32_t supplier; /* one-based. Zero means reuse or no payload */
    enum cc_record_kind state;
    char stage[37];
    bool borrowed;
    uint64_t completed, serial;
    char *executed;
};

struct cc_event {
    struct cc_event *next;
    char *from, *to;
    uint64_t when, end;
    struct cc_operation retired;
};

struct cc_book_source {
    char uuid[37];
    bool borrowed;
    char *label;
    char *root;
};

struct cc_book {
    const char *path;
    int root, control, db;
    char uuid[37];
    struct stat publication;
    uint64_t sequence, end;
    uint8_t digest[32], previous_digest[32];
    uint8_t *block;
    struct cc_book_source *sources;
    size_t nsources;
    struct cc_operation *ops;
    struct cc_event *events, *last_event;
    uint64_t next_serial;
    size_t count, cap;
};

bool cc_safe_dest(const char *rel);
int cc_map_event(struct cc_book *book, const char *from, const char *to, uint64_t when,
                 struct cc_error *err);
bool cc_same_approval(const struct cc_placement *a, const struct cc_placement *b);
bool cc_same_record(const struct cc_entry *a, const struct cc_entry *b);
bool cc_valid_placement(const struct cc_placement *p);
int cc_check_unique(const struct cc_placement **items, size_t n, struct cc_error *err);
int cc_transfer_order(const char *a, const char *b);
int cc_check_originals(const struct cc_placement **items, size_t n, struct cc_error *err);
int cc_placement_order(const void *left, const void *right);
int cc_read_ledger(struct cc_book *book, uint64_t size, struct cc_error *err);
void cc_release_ledger(struct cc_book *book);

#ifndef _WIN32
struct cc_parent {
    int fd;
    const char *leaf;
};

bool cc_same_object(int a, int b);
bool cc_unchanged(const struct stat *a, const struct stat *b);
bool cc_bound(int root, const char *path);
bool cc_overlap(const char *a, const char *b);
int cc_walk_parent(int root, const char *rel, bool create, struct cc_parent *parent);
int cc_restore_parent(int root, const char *rel, struct cc_parent *parent, gid_t *group,
                      struct cc_error *names);
/* Keep the deepest existing ancestor open even when a parent is missing. */
int cc_target_parent(int root, const char *rel, struct cc_parent *parent, gid_t *group,
                     struct cc_error *names);
int cc_open_read(int parent, const char *name);
int cc_open_input(int root, const char *rel);
int cc_verify_fd(int fd, const struct cc_entry *entry, struct cc_error *err);
enum cc_check_reason {
    CC_CHECK_OK,
    CC_CHECK_PENDING,
    CC_CHECK_ACCESS,
    CC_CHECK_BYTES,
    CC_CHECK_METADATA,
    CC_CHECK_UNSTABLE,
    CC_CHECK_REASONS
};
int cc_verify_observation(int root, const char *path, const struct cc_entry *entry, bool metadata,
                          enum cc_check_reason *reason, struct cc_error *err);
int cc_verify_path(int root, const char *path, const struct cc_entry *entry, bool metadata,
                   struct cc_error *err);
int cc_parent_time(struct cc_book *book, int parent, const char *path, struct cc_error *err);
int cc_metadata(int fd, const struct cc_entry *entry, bool apply, struct cc_error *err);
int cc_sync(int fd);
bool cc_log_only(const struct cc_entry *e);
bool cc_applied_attributes(const struct cc_entry *e);
bool cc_metadata_supported(const struct cc_entry *entry);
int cc_stream(int src, int dst, const struct cc_entry *entry, bool *changed, struct cc_error *err);
int cc_open_archive(struct cc_book *book, const char *path, struct cc_error *err);
bool cc_archive_in_scope(const char *subtree, const char *path);
int cc_book_open(struct cc_book *book, const char *target, bool exclusive, struct cc_error *err);
int cc_book_snapshot(struct cc_book *book, const char *target, struct cc_error *err);
int cc_snapshot_check(const struct cc_book *book, struct cc_error *err);
int cc_book_create(struct cc_book *book, struct cc_error *err);
int cc_publish_event(struct cc_book *book, struct cc_error *err);
void cc_book_close(struct cc_book *book);
int cc_ledger_growth(const struct cc_book *book, const struct cc_placement *items, size_t n,
                     const size_t *ids, size_t reuse, uint64_t *growth, struct cc_error *err);
int cc_book_check(const struct cc_book *book, struct cc_error *err);
int cc_book_review(const struct cc_book *book, uint8_t digest[32], struct cc_error *err);
/* Keep the placement and its source strings alive until cc_book_close(). */
int cc_intent(struct cc_book *book, const struct cc_placement *item, size_t *id,
              struct cc_error *err);
int cc_ready(struct cc_book *book, size_t id, uint32_t donor, const char *stage,
             struct cc_error *err);
int cc_complete(struct cc_book *book, size_t id, struct cc_error *err);
int cc_write_folder(struct cc_book *book, size_t id, int parent, struct cc_error *err);
bool cc_pending_directory(int fd, const struct cc_operation *op);
int cc_inspect(struct cc_book *book, const struct cc_placement *items, size_t n, size_t *ids,
               struct cc_error *err);
int cc_stage(int dir, char name[37], struct cc_error *err);
int cc_discard(int dir, const char *name, int owned);
bool cc_under_parent(int root, const char *path, int fd);
int cc_space(int root, uint64_t need, struct cc_error *err);
typedef int (*cc_observe_fn)(void *ctx, int fd, const char *path, const struct stat *st,
                             struct cc_error *err);
int cc_visit_folder(int fd, const char *path, cc_observe_fn observe, void *ctx, struct cc_error *err);
int cc_managed_tree(struct cc_book *book, int fd, const char *path, struct cc_error *err);
int cc_affected_links(struct cc_book *book, const char *prefix, struct cc_error *err);
void cc_relocation_paths(const char *phase, const char *from, const char *to);
int cc_walk_target(struct cc_book *book, cc_observe_fn observe, void *ctx, struct cc_error *err);
#endif

#endif
