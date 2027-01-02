#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "private.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zstd.h>

#ifdef _WIN32
#include "../windows/input.h"
#else
int cc_read_at(int fd, void *data, size_t n, uint64_t off, struct cc_error *err)
{
    uint8_t *p = data;
    while (n) {
        ssize_t got = pread(fd, p, n, (off_t)off);
        if (got < 0 && errno == EINTR && !cc_cancelled) {
            continue;
        }
        if (got <= 0) {
            return cc_fail(err, "Catalog read at %llu: %s", (unsigned long long)off,
                           got ? strerror(errno) : "unexpected EOF");
        }
        n -= (size_t)got;
        off += (uint64_t)got;
        p += got;
    }
    return 0;
}

#endif

int cc_page_write(FILE *fp, uint8_t *data, unsigned type, uint64_t index, const uint8_t tag[16],
                  struct cc_error *err)
{
    memcpy(data + 32, "CCC2", 4);
    cc_put32(data + 36, type);
    cc_put64(data + 40, index);
    memcpy(data + 48, tag, 16);
    if (cc_sha256(data + 32, CC_PAGE - 32, data) || fwrite(data, 1, CC_PAGE, fp) != CC_PAGE) {
        return cc_fail(err, "Cannot write checked page: %s", strerror(errno));
    }
    return 0;
}

static int validate_page(const uint8_t *data, unsigned type, uint64_t index, uint64_t pos,
                         const uint8_t *tag, struct cc_error *err)
{
    uint8_t check[32];
    if (memcmp(data + 32, "CCC2", 4) || cc_get32(data + 36) != type ||
        cc_get64(data + 40) != index || (tag && memcmp(data + 48, tag, 16)) ||
        cc_sha256(data + 32, CC_PAGE - 32, check) || memcmp(data, check, 32)) {
        return cc_fail(err, "Bad catalog page, section %u at %llu", type, (unsigned long long)pos);
    }
    return 0;
}

static int checked_page(int fd, uint8_t *data, unsigned type, uint64_t index, uint64_t pos,
                        const uint8_t *tag, struct cc_error *err)
{
    if (cc_read_at(fd, data, CC_PAGE, pos, err))
        return -1;
    return validate_page(data, type, index, pos, tag, err);
}

const uint8_t *cc_page_read(struct cc_catalog *c, unsigned type, uint64_t row, struct cc_error *err)
{
    unsigned slots = cc_slots(type);
    uint64_t page = row / slots;
    uint8_t *data = c->cache[type].data;
    if (row >= c->disk.section[type].count) {
        cc_fail(err, "Invalid reference %llu in section %u", (unsigned long long)row, type);
        return NULL;
    }
    if (c->cached[type] != page) {
        c->cached[type] = UINT64_MAX;
        if (checked_page(c->fd, data, type, page, c->disk.section[type].offset + page * CC_PAGE,
                         c->disk.tag, err)) {
            return NULL;
        }
        c->cached[type] = page;
    }
    if (type == CC_DIGEST) {
        return data + CC_HEADER;
    }
    return data + CC_HEADER + (row % slots) * (CC_BODY / slots);
}

static int read_manifest(struct cc_catalog *c, struct cc_error *err)
{
    uint8_t h[CC_PAGE], check[32];
    struct cc_disk *d = &c->disk;
    struct cc_info *m = &c->info;
    uint64_t length;
#ifdef _WIN32
    if (cc_windows_size(c->fd, &length, err))
        return -1;
#else
    struct stat st;
    if (fstat(c->fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0) {
        return cc_fail(err, "Expected a regular catalog file");
    }
    length = (uint64_t)st.st_size;
#endif
    if (checked_page(c->fd, h, 0, 0, 0, NULL, err)) {
        return -1;
    }
    memcpy(d->tag, h + 48, 16);
    memcpy(m->uuid, h + 64, 37);
    memcpy(m->token, h + 101, 37);
    m->rows = cc_get64(h + 144);
    m->files = cc_get64(h + 152);
    m->dirs = cc_get64(h + 160);
    m->groups = cc_get64(h + 168);
    m->logical_bytes = cc_get64(h + 176);
    m->unique_bytes = cc_get64(h + 184);
    m->unverified = cc_get64(h + 192);
    m->empty = cc_get64(h + 200);
    m->metadata_partial = cc_get64(h + 320);
    m->issues = cc_get64(h + 328);
    m->scanned = (int64_t)cc_get64(h + 208);
    m->n_exclude = cc_get32(h + 216);
    d->root_count = cc_get32(h + 220);
    d->strings = cc_get64(h + 224);
    d->end_frames = cc_get64(h + 232);
    if (strnlen(m->uuid, 37) != 36 || strnlen(m->token, 37) != 36 || m->rows >= CC_LIMIT ||
        m->files > m->rows || m->dirs > m->rows - m->files || m->groups > m->files ||
        m->empty > m->files || m->unverified > m->files || m->unique_bytes > m->logical_bytes ||
        m->issues > m->rows || m->issues < m->unverified || m->issues < m->metadata_partial ||
        m->issues > m->unverified + m->metadata_partial ||
        d->root_count > m->rows || d->strings > CC_STRING_MAX || m->n_exclude > d->strings / 2 ||
        d->end_frames < CC_PAGE + d->strings || d->end_frames > length) {
        return cc_fail(err, "Invalid catalog manifest");
    }
    uint64_t off = cc_div_up(d->end_frames, CC_PAGE) * CC_PAGE;
    for (unsigned t = CC_DATA; t < CC_SECTIONS; ++t) {
        d->section[t].offset = off;
        uint64_t count = d->section[t].count = cc_get64(h + 240 + 8 * t);
        if (count > UINT32_MAX) {
            return cc_fail(err, "Invalid catalog section size");
        }
        off += cc_div_up(count, cc_slots(t)) * CC_PAGE;
    }
    if (off != length || d->section[CC_DATA].count != cc_div_up(m->rows, CC_FRAME) ||
        d->section[CC_DIGEST].count != m->groups || d->section[CC_REF].count != m->rows ||
        d->section[CC_FENCE].count != cc_div_up(m->groups, cc_slots(CC_DIGEST))) {
        return cc_fail(err, "Catalog length or section count mismatch");
    }
    c->strings = malloc(d->strings + 1);
    c->rules = calloc(m->n_exclude + 1, sizeof(*c->rules));
    if (!c->strings || !c->rules || cc_read_at(c->fd, c->strings, d->strings, CC_PAGE, err) ||
        cc_sha256(c->strings, d->strings, check) || memcmp(h + 288, check, 32)) {
        return cc_fail(err, "Invalid catalog manifest text");
    }
    const char *p = c->strings, *end = p + d->strings;
    for (size_t i = 0; i < m->n_exclude + 3; ++i) {
        const char *q = memchr(p, 0, (size_t)(end - p));
        if (!q || (i > 2 && !cc_valid_path(p))) {
            return cc_fail(err, "Invalid manifest string or exclusion");
        }
        if (i == 0) {
            m->root = p;
        } else if (i == 1) {
            m->label = p;
        } else if (i == 2) {
            m->note = p;
        } else {
            c->rules[i - 3] = p;
        }
        p = q + 1;
    }
    m->exclude = c->rules;
    if (p != end || !*m->root) {
        return cc_fail(err, "Invalid root or extra manifest data");
    }
    return 0;
}

/* Keep name and digest routing independent. A Files page asks all sources
 * for matches, but only its own source needs to resolve a directory name.
 * Each promotion publishes a complete table or leaves the paged path intact. */
/* Read adjacent pages together. Publish only a complete, checked table.
 * Lazy browser handles keep the one-page route until probes justify this. */
static int routing_table(struct cc_catalog *c, unsigned type, uint8_t **out, struct cc_error *err)
{
    if (*out)
        return 0;
    const struct cc_section *section = &c->disk.section[type];
    const unsigned slots = cc_slots(type);
    const unsigned stride = type == CC_DATA ? CC_PREFIX : 8;
    const uint64_t pages = cc_div_up(section->count, slots);
    enum { batch = 32 };
    uint8_t *table = malloc(section->count * stride + 1);
    uint8_t *block = malloc((pages < batch ? pages : batch) * CC_PAGE + 1);
    if (!table || !block) {
        cc_fail(err, "Cannot allocate catalog routing table");
        goto fail;
    }
    for (uint64_t page = 0; page < pages; page += batch) {
        uint64_t pos = section->offset + page * CC_PAGE;
        size_t count = pages - page < batch ? pages - page : batch;
        if (cc_cancelled) {
            cc_fail(err, "Catalog routing cancelled");
            goto fail;
        }
        if (cc_read_at(c->fd, block, count * CC_PAGE, pos, err))
            goto fail;
        for (size_t j = 0; j < count; ++j) {
            const uint8_t *p = block + j * CC_PAGE;
            if (validate_page(p, type, page + j, pos + j * CC_PAGE, c->disk.tag, err))
                goto fail;
            p += CC_HEADER;
            uint64_t first = (page + j) * slots;
            size_t n = section->count - first < slots ? section->count - first : slots;
            uint8_t *dest = table + first * stride;
            if (type == CC_DATA) {
                for (size_t k = 0; k < n; ++k)
                    memcpy(dest + k * CC_PREFIX, p + k * CC_DESC + 48, CC_PREFIX);
            } else {
                memcpy(dest, p, n * 8);
                for (uint64_t i = first ? first : 1; i < first + n; ++i) {
                    if (memcmp(table + i * 8, table + (i - 1) * 8, 8) < 0) {
                        cc_fail(err, "Unordered digest fence");
                        goto fail;
                    }
                }
            }
        }
    }
    free(block);
    *out = table;
    return 0;
fail:
    free(block);
    free(table);
    return -1;
}

int cc_load_names(struct cc_catalog *c, struct cc_error *err)
{
    return routing_table(c, CC_DATA, &c->names, err);
}

int cc_load_fences(struct cc_catalog *c, struct cc_error *err)
{
    return routing_table(c, CC_FENCE, &c->fences, err);
}

static int load_routes(struct cc_catalog *c, struct cc_error *err)
{
    return cc_load_names(c, err) ? -1 : cc_load_fences(c, err);
}

void cc_catalog_close(struct cc_catalog *c)
{
    if (!c) {
        return;
    }
    if (c->fd >= 0) {
        close(c->fd);
    }
    ZSTD_freeDCtx(c->decoder);
    free(c->frame);
    free(c->parent);
    free(c->rules);
    free(c->strings);
    free(c->fences);
    free(c->names);
    free(c);
}

const struct cc_info *cc_catalog_info(struct cc_catalog *c)
{
    return &c->info;
}

int cc_catalog_browse(const char *file, struct cc_catalog **out, struct cc_error *err)
{
    *out = NULL;
    struct cc_catalog *c = calloc(1, sizeof(*c));
    if (!c) {
        return cc_fail(err, "Out of memory opening catalog");
    }
#ifdef _WIN32
    c->fd = cc_windows_open(file, err);
#else
    c->fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (c->fd < 0)
        cc_fail(err, "Open catalog %s: %s", file, strerror(errno));
#endif
    if (c->fd < 0) {
        free(c);
        return -1;
    }
    memset(c->cached, 0xff, sizeof(c->cached));
    c->frame_index = c->parent_id = CC_ROW_NONE;
    if (read_manifest(c, err)) {
        cc_catalog_close(c);
        return -1;
    }
    *out = c;
    return 0;
}

int cc_catalog_open(const char *file, struct cc_catalog **out, struct cc_error *err)
{
    if (cc_catalog_browse(file, out, err))
        return -1;
    if (load_routes(*out, err)) {
        cc_catalog_close(*out);
        *out = NULL;
        return -1;
    }
    return 0;
}

int cc_frame_read(struct cc_catalog *c, uint32_t row, struct cc_error *err)
{
    uint32_t n = row / CC_FRAME;
    if (n == c->frame_index) {
        return 0;
    }
    const uint8_t *p = cc_page_read(c, CC_DATA, n, err);
    if (!p) {
        return -1;
    }
    uint64_t off = cc_get64(p);
    uint32_t raw = cc_get32(p + 8), packed = cc_get32(p + 12);
    if (off < c->disk.strings + CC_PAGE || off > c->disk.end_frames ||
        packed > c->disk.end_frames - off || !packed || packed > raw || raw > CC_FRAME_MAX ||
        raw < 4 * CC_FRAME) {
        return cc_fail(err, "Invalid offsets in catalog frame %u", n);
    }
    uint8_t check[32], *buf = malloc(packed);
    if (!buf || cc_read_at(c->fd, buf, packed, off, err) || cc_sha256(buf, packed, check) ||
        memcmp(check, p + 16, 32)) {
        free(buf);
        return cc_fail(err, "Unreadable catalog frame %u at %llu", n, (unsigned long long)off);
    }
    if (raw != packed) {
        uint8_t *decoded = malloc(raw);
        if (!c->decoder)
            c->decoder = ZSTD_createDCtx();
        if (!decoded || !c->decoder ||
            ZSTD_decompressDCtx(c->decoder, decoded, raw, buf, packed) != raw) {
            free(decoded);
            free(buf);
            return cc_fail(err, "Cannot decode catalog frame %u", n);
        }
        free(buf);
        buf = decoded;
    }
    free(c->frame);
    c->frame = buf;
    c->frame_size = raw;
    c->frame_index = n;
    return 0;
}

int cc_catalog_verify(struct cc_catalog *c, struct cc_error *err)
{
    /* Reopen the pinned inode. Cached pages must not hide a later fault,
     * and a concurrent rename must not switch the generation under test. */
    struct cc_catalog *v = calloc(1, sizeof(*v));
    if (!v) {
        return cc_fail(err, "Cannot allocate verification handle");
    }
    v->fd = dup(c->fd);
    memset(v->cached, 0xff, sizeof(v->cached));
    v->frame_index = v->parent_id = CC_ROW_NONE;
    int rc = read_manifest(v, err);
    if (!rc)
        rc = load_routes(v, err);
    if (!rc) {
        if (strcmp(v->info.token, c->info.token) || strcmp(v->info.uuid, c->info.uuid)) {
            rc = cc_fail(err, "Pinned catalog changed");
        } else {
            rc = cc_verify_body(v, err);
        }
    }
    cc_catalog_close(v);
    return rc;
}
