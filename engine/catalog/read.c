#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "private.h"
#include "ccurate/embedded.h"

#include <openssl/evp.h>
#include <stdlib.h>

int cc_read_entry(struct cc_catalog *c, uint32_t row, struct cc_entry *e, uint32_t *parent,
                  struct cc_error *err)
{
    memset(e, 0, sizeof(*e));
    if (cc_frame_read(c, row, err)) {
        return -1;
    }
    unsigned n = row % CC_FRAME;
    uint32_t l = cc_get32(c->frame + 4 * n);
    uint32_t r = n + 1 == CC_FRAME || row + 1 == c->info.rows ? c->frame_size
                                                              : cc_get32(c->frame + 4 * (n + 1));
    if (l < 4 * CC_FRAME || (n == 0 && l != 4 * CC_FRAME) || l >= r || r > c->frame_size ||
        r - l <= CC_ENTRY_SIZE) {
        return cc_fail(err, "Invalid frame offsets at row %u", row);
    }
    const uint8_t *p = c->frame + l;
    *parent = cc_get32(p);
    uint32_t flags = cc_get32(p + 4);
    e->kind = flags & 0xff;
    e->verified = (flags & 0x100) != 0;
    e->meta_flags = (flags >> 9) & (CC_META_PARTIAL | CC_META_LOCAL_OWNER);
    e->meta_flags |= (flags >> 21) & CC_META_EXTENDED;
    e->format_hint = (flags >> 11) & 31;
    e->read_issue = (flags >> 16) & 15;
    e->attribute_issue = (flags >> 20) & 15;
    e->row = row;
    e->mode = cc_get32(p + 8);
    e->uid = cc_get32(p + 12);
    e->gid = cc_get32(p + 16);
    e->metadata_size = cc_get32(p + 20);
    e->key.size = cc_get64(p + 24);
    e->mtime_ns = (int64_t)cc_get64(p + 32);
    e->atime_ns = (int64_t)cc_get64(p + 40);
    e->ctime_ns = (int64_t)cc_get64(p + 48);
    e->btime_ns = (int64_t)cc_get64(p + 56);
    if ((*parent != CC_ROW_NONE && *parent >= row) || !cc_format_name(e->format_hint) ||
        (flags >> 27) ||
        ((e->meta_flags & CC_META_NO_XATTR) && (e->meta_flags & CC_META_PARTIAL)) ||
        ((e->meta_flags & (CC_META_EMBEDDED | CC_META_HEADER_PARTIAL)) &&
         (!e->verified || !e->key.size || !e->format_hint)) ||
        ((e->meta_flags & CC_META_EMBEDDED) && !e->metadata_size) ||
        e->read_issue > CC_READ_STAT || e->attribute_issue > CC_ATTR_CHANGED ||
        (e->read_issue && (e->verified || e->kind != CC_FILE)) ||
        (e->attribute_issue && !(e->meta_flags & CC_META_PARTIAL)) ||
        (e->format_hint && (!e->verified || !e->key.size)) || e->kind < CC_FILE ||
        e->kind > CC_SPECIAL || (e->verified && e->kind != CC_FILE) ||
        e->metadata_size >= r - l - CC_ENTRY_SIZE) {
        return cc_fail(err, "Invalid catalog entry at row %u", row);
    }
    p += CC_ENTRY_SIZE;
    size_t namesz = r - l - CC_ENTRY_SIZE - e->metadata_size;
    if (memchr(p, 0, namesz) || memchr(p, '/', namesz) || (namesz == 1 && *p == '.') ||
        (namesz == 2 && !memcmp(p, "..", 2))) {
        return cc_fail(err, "Bad name at row %u", row);
    }
    e->path = malloc(namesz + 1);
    if (e->path) {
        memcpy(e->path, p, namesz);
        e->path[namesz] = 0;
    }
    p += namesz;
    if (e->metadata_size) {
        struct cc_entry view = *e;
        view.metadata = (uint8_t *)p;
        if (!cc_embedded_valid(&view)) {
            cc_entry_clear(e);
            return cc_fail(err, "Invalid embedded fields at row %u", row);
        }
        size_t at = 0;
        struct cc_field field;
        while (at < cc_attribute_size(&view)) {
            if (!cc_next_attribute(&view, &at, &field)) {
                cc_entry_clear(e);
                return cc_fail(err, "Invalid attributes at row %u", row);
            }
        }
        e->metadata = malloc(e->metadata_size);
        if (e->metadata) {
            memcpy(e->metadata, p, e->metadata_size);
        }
    }
    if (!e->path || (e->metadata_size && !e->metadata)) {
        cc_entry_clear(e);
        return cc_fail(err, "Out of memory reading row");
    }
    return 0;
}

/* Parent ids decrease strictly. Iteration avoids dependence on C stack depth. */
static int resolve_parent(struct cc_catalog *c, uint32_t id, struct cc_error *err)
{
    if (id == c->parent_id) {
        return 0;
    }
    uint32_t cursor = id;
    char *suffix = NULL;
    while (cursor != CC_ROW_NONE) {
        struct cc_entry part;
        if (cc_read_entry(c, cursor, &part, &cursor, err)) {
            free(suffix);
            return -1;
        }
        char *joined = NULL;
        if (part.kind == CC_DIR) {
            joined = suffix ? cc_join(part.path, suffix) : strdup(part.path);
        }
        cc_entry_clear(&part);
        free(suffix);
        if (!joined || strlen(joined) > CC_FRAME_MAX) {
            free(joined);
            return cc_fail(err, "Invalid parent chain for directory %u", id);
        }
        suffix = joined;
    }
    free(c->parent);
    c->parent = suffix;
    c->parent_id = id;
    return 0;
}

int cc_row_meta(struct cc_catalog *c, uint64_t i, struct cc_entry *out, struct cc_error *err)
{
    uint32_t parent;
    memset(out, 0, sizeof(*out));
    if (i >= c->info.rows) {
        return 1;
    }
    if (cc_read_entry(c, (uint32_t)i, out, &parent, err)) {
        return -1;
    }
    if (parent == CC_ROW_NONE) {
        return 0;
    }
    if (resolve_parent(c, parent, err)) {
        cc_entry_clear(out);
        return -1;
    }
    char *path = cc_join(c->parent, out->path);
    free(out->path);
    out->path = path;
    if (!path) {
        cc_entry_clear(out);
        return cc_fail(err, "Out of memory resolving path");
    }
    return 0;
}

int cc_group_ref(struct cc_catalog *c, uint64_t row, uint32_t *group, struct cc_error *err)
{
    if (!c || !group || row >= c->info.rows)
        return cc_fail(err, "Invalid source row");
    const uint8_t *ref = cc_page_read(c, CC_REF, row, err);
    if (!ref || cc_get32(ref) >= c->info.groups)
        return cc_fail(err, "Invalid group reference at row %llu", (unsigned long long)row);
    *group = cc_get32(ref);
    return 0;
}

int cc_row(struct cc_catalog *c, uint64_t i, struct cc_entry *out, struct cc_error *err)
{
    int rc = cc_row_meta(c, i, out, err);
    if (rc || !out->verified) {
        return rc;
    }
    if (!out->key.size) {
        if (EVP_Digest("", 0, out->key.sha512, NULL, EVP_sha512(), NULL) != 1) {
            cc_entry_clear(out);
            return cc_fail(err, "Cannot read empty digest");
        }
        return 0;
    }
    struct cc_group g;
    uint32_t group;
    if (cc_group_ref(c, i, &group, err) || cc_group(c, group, &g, err) ||
        g.key.size != out->key.size) {
        cc_entry_clear(out);
        return cc_fail(err, "Invalid group reference at row %llu", (unsigned long long)i);
    }
    out->key = g.key;
    return 0;
}

static int compare_name(const char *name, const char *target, size_t len)
{
    size_t n = strlen(name);
    int cmp = memcmp(name, target, n < len ? n : len);
    return cmp ? cmp : (n > len) - (n < len);
}

/* Only compare frame starts strictly inside this sibling range. The
 * preceding frame may start in a different directory. For tied prefixes,
 * fetch the actual boundary name before discarding either half. */
static int name_frame(struct cc_catalog *c, const char *path, size_t len, uint32_t *lo,
                      uint32_t *hi, struct cc_error *err)
{
    if (*lo == *hi) {
        return 0;
    }
    if (!c->names && ++c->name_probes >= 64 && cc_load_names(c, err))
        return -1;
    uint8_t prefix[CC_PREFIX];
    cc_prefix(prefix, path, len);
    uint32_t left = *lo / CC_FRAME + 1, right = (uint32_t)cc_div_up(*hi, CC_FRAME);
    while (left < right) {
        uint32_t mid = left + (right - left) / 2;
        const uint8_t *entry = c->names ? c->names + mid * CC_PREFIX
                                        : cc_page_read(c, CC_DATA, mid, err);
        if (!entry)
            return -1;
        int cmp = memcmp(c->names ? entry : entry + 48, prefix, CC_PREFIX);
        if (!cmp && len >= CC_PREFIX) {
            uint32_t parent;
            struct cc_entry boundary;
            if (cc_read_entry(c, mid * CC_FRAME, &boundary, &parent, err)) {
                return -1;
            }
            cmp = compare_name(boundary.path, path, len);
            cc_entry_clear(&boundary);
        }
        if (cmp <= 0) {
            left = mid + 1;
        } else {
            right = mid;
        }
    }
    uint32_t start = (left - 1) * CC_FRAME;
    if (*lo < start) {
        *lo = start;
    }
    if (*hi > start + CC_FRAME) {
        *hi = start + CC_FRAME;
    }
    return 0;
}

static int path_index(struct cc_catalog *c, const char *path, uint32_t *row, struct cc_error *err)
{
    if (!cc_valid_path(path)) {
        return cc_fail(err, "Expected a safe relative path");
    }
    uint32_t lo = 0, hi = c->disk.root_count, parent = CC_ROW_NONE;
    for (;;) {
        const char *slash = strchr(path, '/');
        size_t len = slash ? (size_t)(slash - path) : strlen(path);
        bool hit = false;
        if (name_frame(c, path, len, &lo, &hi, err)) {
            return -1;
        }
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2, actual;
            struct cc_entry e;
            if (cc_read_entry(c, mid, &e, &actual, err)) {
                return -1;
            }
            int cmp = compare_name(e.path, path, len);
            bool dir = e.kind == CC_DIR;
            cc_entry_clear(&e);
            if (actual != parent) {
                return cc_fail(err, "Invalid sibling range");
            }
            if (cmp < 0) {
                lo = mid + 1;
            } else if (cmp > 0) {
                hi = mid;
            } else {
                if (!slash) {
                    *row = mid;
                    return 0;
                }
                if (!dir) {
                    return 1;
                }
                const uint8_t *ref = cc_page_read(c, CC_REF, mid, err);
                if (!ref) {
                    return -1;
                }
                lo = cc_get32(ref);
                uint32_t n = cc_get32(ref + 4);
                if (lo <= mid || (uint64_t)lo + n > c->info.rows) {
                    return cc_fail(err, "Invalid child range");
                }
                hi = lo + n;
                parent = mid;
                path = slash + 1;
                hit = true;
                break;
            }
        }
        if (!hit) {
            return 1;
        }
    }
}

int cc_lookup(struct cc_catalog *c, const char *rel, struct cc_entry *out, struct cc_error *err)
{
    uint32_t i;
    memset(out, 0, sizeof(*out));
    int rc = path_index(c, rel, &i, err);
    return rc ? rc : cc_row(c, i, out, err);
}

int cc_children(struct cc_catalog *c, const char *rel, uint64_t *first, uint64_t *count,
                struct cc_error *err)
{
    *first = *count = 0;
    if (!*rel) {
        *count = c->disk.root_count;
        return 0;
    }
    uint32_t row, parent;
    int rc = path_index(c, rel, &row, err);
    if (rc) {
        return rc;
    }
    struct cc_entry e;
    if (cc_read_entry(c, row, &e, &parent, err)) {
        return -1;
    }
    rc = cc_child_range(c, &e, first, count, err);
    cc_entry_clear(&e);
    return rc;
}

int cc_child_range(struct cc_catalog *c, const struct cc_entry *directory, uint64_t *first,
                   uint64_t *count, struct cc_error *err)
{
    *first = *count = 0;
    if (directory->kind != CC_DIR)
        return 1;
    uint64_t row = directory->row;
    if (row >= c->info.rows)
        return cc_fail(err, "Invalid directory row");
    const uint8_t *ref = cc_page_read(c, CC_REF, row, err);
    if (!ref) {
        return -1;
    }
    *first = cc_get32(ref);
    *count = cc_get32(ref + 4);
    if (*first <= row || *first + *count > c->info.rows) {
        return cc_fail(err, "Bad directory range");
    }
    return 0;
}

static int posting(struct cc_catalog *c, uint64_t index, uint32_t *value, struct cc_error *err)
{
    const uint8_t *p = cc_page_read(c, CC_POST, index, err);
    if (!p) {
        return -1;
    }
    *value = cc_get32(p);
    return 0;
}

int cc_group(struct cc_catalog *c, uint64_t i, struct cc_group *out, struct cc_error *err)
{
    memset(out, 0, sizeof(*out));
    if (i >= c->info.groups) {
        return 1;
    }
    const uint8_t *p = cc_page_read(c, CC_DIGEST, i, err);
    if (!p) {
        return -1;
    }
    uint32_t slot = (uint32_t)(i % 56);
    memcpy(out->key.sha512, p + 64 * slot, 64);
    out->key.size = cc_get32(p + 56 * 64 + 4 * slot);
    uint32_t ref = cc_get32(p + 56 * 68 + 4 * slot);
    uint32_t tag = ref >> 30, off = ref & (CC_LIMIT - 1), count = 1;
    if (tag == 3) {
        uint32_t lo, hi;
        if (posting(c, off++, &lo, err) || posting(c, off++, &hi, err)) {
            return -1;
        }
        out->key.size = lo | (uint64_t)hi << 32;
    }
    if (tag >= 2) {
        if (posting(c, off++, &count, err)) {
            return -1;
        }
    } else if (tag == 1) {
        count = 2;
    }
    if (!out->key.size || !count || count > c->info.files || (!tag && off >= c->info.rows) ||
        (tag && (uint64_t)off + count > c->disk.section[CC_POST].count)) {
        return cc_fail(err, "Bad reverse index in group %llu", (unsigned long long)i);
    }
    out->count = count;
    out->index = i;
    out->locator = tag ? (1ull << 32) + off : off;
    return 0;
}

int cc_occurrence(struct cc_catalog *c, const struct cc_group *g, uint64_t nth, uint64_t *row,
                  struct cc_error *err)
{
    *row = 0;
    if (nth >= g->count) {
        return 1;
    }
    uint32_t id = (uint32_t)g->locator;
    if (g->locator >> 32 && posting(c, (uint64_t)id + nth, &id, err)) {
        return -1;
    }
    const uint8_t *ref = cc_page_read(c, CC_REF, id, err);
    if (!ref || cc_get32(ref) != g->index) {
        return cc_fail(err, "Nonreciprocal occurrence %u", id);
    }
    *row = id;
    return 0;
}

static const uint8_t *fence(struct cc_catalog *c, uint64_t index, struct cc_error *err)
{
    return c->fences ? c->fences + 8 * index : cc_page_read(c, CC_FENCE, index, err);
}

/* Fences route only. Starting one page before the first matching prefix
 * covers runs of equal prefixes straddling a page boundary. */
int cc_find(struct cc_catalog *c, const struct cc_key *key, struct cc_group *out,
            struct cc_error *err)
{
    uint64_t pages = c->disk.section[CC_FENCE].count;
    uint64_t lo = 0, hi = pages;
    memset(out, 0, sizeof(*out));
    /* Avoid rechecking the upper fence pages for each visible file.
     * Keep single lookups lazy. Delay tables larger than 4 MiB until
     * the caller has actually issued a sustained series of queries. */
    unsigned promote = pages <= (4u * 1024 * 1024) / 8 ? 8 : 64;
    if (!c->fences && ++c->digest_probes >= promote && cc_load_fences(c, err))
        return -1;
    while (lo < hi) {
        uint64_t mid = (lo + hi) / 2;
        const uint8_t *boundary = fence(c, mid, err);
        if (!boundary)
            return -1;
        if (memcmp(boundary, key->sha512, 8) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    uint64_t first = lo ? lo - 1 : 0;
    /* Only a prefix tie can extend the range beyond the preceding page. */
    if (lo < pages) {
        const uint8_t *boundary = fence(c, lo, err);
        if (!boundary)
            return -1;
        if (!memcmp(boundary, key->sha512, 8))
            hi = pages;
    }
    while (lo < hi) {
        uint64_t mid = (lo + hi) / 2;
        const uint8_t *boundary = fence(c, mid, err);
        if (!boundary)
            return -1;
        if (memcmp(boundary, key->sha512, 8) <= 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    hi = lo * 56;
    lo = first * 56;
    if (hi > c->info.groups) {
        hi = c->info.groups;
    }
    while (lo < hi) {
        uint64_t mid = (lo + hi) / 2;
        const uint8_t *p = cc_page_read(c, CC_DIGEST, mid, err);
        if (!p) {
            return -1;
        }
        int cmp = memcmp(p + mid % 56 * 64, key->sha512, 64);
        if (cmp > 0) {
            hi = mid;
        } else if (cmp < 0) {
            lo = mid + 1;
        } else {
            if (cc_group(c, mid, out, err) || out->key.size != key->size) {
                return cc_fail(err, "Inconsistent digest or length");
            }
            return 0;
        }
    }
    return 1;
}
