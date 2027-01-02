#ifndef CC_CATALOG_PRIVATE_H
#define CC_CATALOG_PRIVATE_H

#include "ccurate/catalog.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* All persistent integers are little endian. Directory and posting addresses
 * are local to a single immutable publication. UINT32_MAX means no address. */
#define CC_PAGE 4096u
#define CC_HEADER 64u
#define CC_BODY (CC_PAGE - CC_HEADER)
#define CC_FRAME 128u
#define CC_FRAME_MAX (16u * 1024u * 1024u)
#define CC_STRING_MAX (64u * 1024u * 1024u)
#define CC_DESC 64u
#define CC_PREFIX 16u
#define CC_ENTRY_SIZE 64u
#define CC_ROW_NONE UINT32_MAX
#define CC_WIN_BINDING 336u
#define CC_WIN_BINDING_BYTES 48u
#define CC_LIMIT (1u << 30)
#define CC_DATA 1u
#define CC_DIGEST 2u
#define CC_FENCE 3u
#define CC_POST 4u
#define CC_REF 5u
#define CC_SECTIONS 6u
#define CC_SORT_COUNT 262144u

struct cc_section {
    uint64_t offset, count;
};
struct cc_disk {
    uint32_t root_count;
    struct cc_section section[CC_SECTIONS];
    uint64_t strings, end_frames;
    uint8_t tag[16];
};
struct cc_page {
    uint8_t data[CC_PAGE];
};
struct cc_catalog {
    struct cc_info info;
    struct cc_disk disk;
    int fd;
    struct cc_page cache[CC_SECTIONS];
    uint64_t cached[CC_SECTIONS];
    char *strings;
    const char **rules;
    uint8_t *fences, *names;
    unsigned name_probes, digest_probes;
    uint8_t *frame;
    struct ZSTD_DCtx_s *decoder;
    uint32_t frame_index, frame_size;
    char *parent;
    uint32_t parent_id;
};
struct cc_ref {
    uint32_t id, count;
};
struct cc_item {
    struct cc_key key;
    uint32_t row;
};
struct cc_sort {
    FILE *file;
    struct cc_item *items;
    uint32_t n;
    uint64_t total;
    struct cc_catalog *retained;
    uint32_t *positions;
};
struct cc_update {
    struct cc_entry entry;
    struct stat expected;
    const char *path;
    bool missing;
};
struct cc_builder {
    struct cc_info info;
    struct cc_disk disk;
    FILE *dest, *desc;
#ifdef _WIN32
    const wchar_t *scratch_dir;
#endif
    struct cc_ref *refs;
    uint32_t capacity;
    struct cc_sort sort;
    uint8_t *frame;
    uint32_t length, frame_rows;
    uint8_t first_name[CC_PREFIX];
    bool confirmed;
    /* Consecutive exact repeats can retain the original compressed range. */
    bool compare_frames, same_body;
    uint64_t pending_offset, pending_length;
    /* Borrowed only for the lifetime of an initial source publication. */
    const char *initial_file;
    int initial_dir;
    const uint8_t *manifest;
    bool resume;
    struct cc_checkpoint *checkpoint;
    const struct cc_root_hint *expected_root;
    struct cc_root_hint *observed_root;
    struct cc_update *updates;
    bool guarded;
    int source_fd;
    struct stat source_snapshot;
    const char *folder;
    struct stat folder_snapshot;
    size_t n_updates;
};
static inline void cc_prefix(uint8_t out[CC_PREFIX], const char *name, size_t len)
{
    memset(out, 0, CC_PREFIX);
    memcpy(out, name, len < CC_PREFIX ? len : CC_PREFIX);
}

static inline uint32_t cc_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline uint64_t cc_get64(const uint8_t *p)
{
    return cc_get32(p) | (uint64_t)cc_get32(p + 4) << 32;
}
static inline void cc_put32(uint8_t *p, uint32_t n)
{
    p[0] = (uint8_t)n;
    p[1] = (uint8_t)(n >> 8);
    p[2] = (uint8_t)(n >> 16);
    p[3] = (uint8_t)(n >> 24);
}
static inline void cc_put64(uint8_t *p, uint64_t n)
{
    cc_put32(p, (uint32_t)n);
    cc_put32(p + 4, (uint32_t)(n >> 32));
}
static inline uint64_t cc_div_up(uint64_t n, unsigned d)
{
    return n / d + !!(n % d);
}
static inline unsigned cc_slots(unsigned section)
{
    static const unsigned slots[CC_SECTIONS] = {0, CC_BODY / CC_DESC, 56, 504, 1008, 504};
    return slots[section];
}

#ifdef _WIN32
FILE *cc_catalog_scratch(const struct cc_builder *b);
#else
static inline FILE *cc_catalog_scratch(const struct cc_builder *b)
{
    (void)b;
    return tmpfile();
}
#endif
int cc_catalog_start(struct cc_builder *b, uint8_t *header, struct cc_error *err);
int cc_catalog_finish(struct cc_builder *b, uint8_t *header, struct cc_catalog *copy,
                      struct cc_error *err);
int cc_verify_body(struct cc_catalog *c, struct cc_error *err);
int cc_read_at(int fd, void *data, size_t n, uint64_t off, struct cc_error *err);
int cc_page_write(FILE *fp, uint8_t *data, unsigned type, uint64_t index, const uint8_t tag[16],
                  struct cc_error *err);
int cc_load_names(struct cc_catalog *c, struct cc_error *err);
int cc_load_fences(struct cc_catalog *c, struct cc_error *err);
const uint8_t *cc_page_read(struct cc_catalog *c, unsigned type, uint64_t row,
                            struct cc_error *err);
int cc_frame_read(struct cc_catalog *c, uint32_t row, struct cc_error *err);
int cc_read_entry(struct cc_catalog *c, uint32_t row, struct cc_entry *e, uint32_t *parent,
                  struct cc_error *err);
int cc_write_section(struct cc_builder *b, FILE *file, unsigned type, struct cc_error *err);
int cc_sort_push(struct cc_builder *b, const struct cc_key *key, uint32_t row,
                 struct cc_error *err);
int cc_sort_build(struct cc_builder *b, struct cc_error *err);
int cc_retain_begin(struct cc_builder *b, struct cc_catalog *old, struct cc_error *err);
int cc_retain_row(struct cc_builder *b, const struct cc_entry *e, uint32_t parent,
                  struct cc_error *err);
int cc_builder_push(struct cc_builder *b, const struct cc_entry *e, uint32_t parent,
                    const char *name, struct cc_error *err);
bool cc_omitted(const struct cc_info *info, const char *rel);
int cc_apply_corrections(const char *file, struct cc_catalog *old, struct cc_update *updates,
                         size_t count, int root, const struct stat *original, char published[37],
                         struct cc_error *err);
int cc_check_source(struct cc_builder *b, struct cc_error *err);
int cc_scan_inventory(struct cc_builder *b, struct cc_catalog *old, bool force,
                      struct cc_error *err);
int cc_enumerate(struct cc_builder *b, struct cc_catalog *old, bool force, struct cc_error *err);
#endif
