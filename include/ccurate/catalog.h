#ifndef CC_CATALOG_H
#define CC_CATALOG_H

#include "ccurate/base.h"

/* Opaque single-reader handle for one immutable publication. Give each worker
 * an independent handle. The catalog retains ownership of its manifest.
 * Status is 0 for success, 1 for an absent item and -1 for an error. */
struct cc_catalog;

int cc_scan(const char *file, const char *root, const char *label, const char *note,
            const char *const *exclude, size_t n, bool force, struct cc_error *err);
/* Explicit owner confirmation after reviewing the mounted root and losses. */
int cc_scan_confirmed(const char *file, const char *root, const char *label, const char *note,
                      const char *const *exclude, size_t n, bool force, struct cc_error *err);
int cc_catalog_correct(const char *file, const char *binding, const char *const *paths,
                       size_t count, struct cc_error *err);
/* Offline manifest edit. NULL preserves a field, "" clears it. */
int cc_catalog_describe(const char *file, const char *label, const char *note,
                        struct cc_error *err);
/* Remove this exact rule offline. A zero scan time requires a root scan. */
int cc_include(const char *file, const char *rel, struct cc_error *err);
int cc_exclude(const char *file, const char *rel, struct cc_error *err);
int cc_catalog_open(const char *file, struct cc_catalog **out, struct cc_error *err);
/* Interactive views validate the manifest first and check routing pages
 * on demand. Verification always opens a fresh, complete set of routes. */
int cc_catalog_browse(const char *file, struct cc_catalog **out, struct cc_error *err);
void cc_catalog_close(struct cc_catalog *c);
const struct cc_info *cc_catalog_info(struct cc_catalog *c);
int cc_catalog_verify(struct cc_catalog *c, struct cc_error *err);
/* Same as cc_row except SHA bytes are omitted. Use cc_row for content identity. */
int cc_row_meta(struct cc_catalog *c, uint64_t i, struct cc_entry *out, struct cc_error *err);
/* Use only for a verified non-empty file in this catalog publication. */
int cc_group_ref(struct cc_catalog *c, uint64_t row, uint32_t *group, struct cc_error *err);
int cc_row(struct cc_catalog *c, uint64_t i, struct cc_entry *out, struct cc_error *err);
int cc_lookup(struct cc_catalog *c, const char *rel, struct cc_entry *out, struct cc_error *err);
int cc_children(struct cc_catalog *c, const char *rel, uint64_t *first, uint64_t *count,
                struct cc_error *err);
/* Direct child range of a directory returned by this catalog. */
int cc_child_range(struct cc_catalog *c, const struct cc_entry *directory, uint64_t *first,
                   uint64_t *count, struct cc_error *err);
/* Stable folder-first order of one sibling range. Free the returned
 * index with free(). A NULL index on success denotes identity order. */
struct cc_folder_order;
int cc_folder_order(struct cc_catalog *c, uint64_t first, uint32_t count,
                    struct cc_folder_order **out, uint32_t *folders, struct cc_error *err);
uint32_t cc_sibling_row(const struct cc_folder_order *order, uint32_t rank);
int cc_group(struct cc_catalog *c, uint64_t i, struct cc_group *out, struct cc_error *err);
int cc_find(struct cc_catalog *c, const struct cc_key *key, struct cc_group *out,
            struct cc_error *err);
int cc_occurrence(struct cc_catalog *c, const struct cc_group *g, uint64_t nth, uint64_t *row,
                  struct cc_error *err);

#endif
