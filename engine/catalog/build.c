#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ccurate/root.h"
#include "private.h"
#include "checkpoint.h"
#include "ccurate/embedded.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zstd.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif
#ifdef _WIN32
#include <io.h>
#endif

bool cc_omitted(const struct cc_info *info, const char *rel)
{
    for (size_t i = 0; i < info->n_exclude; ++i) {
        const char *rule = info->exclude[i];
        size_t n = strlen(rule);
        if (!strncmp(rule, rel, n) && (!rel[n] || rel[n] == '/')) {
            return true;
        }
    }
    return false;
}

static int compress_frame(struct cc_builder *b, struct cc_error *err)
{
    uint8_t d[CC_DESC], *out = malloc(b->length);
    if (!out) {
        return cc_fail(err, "Cannot allocate frame buffer");
    }
    size_t n = ZSTD_compress(out, b->length, b->frame, b->length, 3);
    const uint8_t *p = out;
    if (ZSTD_isError(n) || n >= b->length) {
        p = b->frame;
        n = b->length;
    }
    off_t pos = ftello(b->dest);
    cc_put64(d, (uint64_t)pos);
    cc_put32(d + 8, b->length);
    cc_put32(d + 12, (uint32_t)n);
    memcpy(d + 48, b->first_name, CC_PREFIX);
    int failed = pos < 0 || cc_sha256(p, n, d + 16) || fwrite(p, 1, n, b->dest) != n ||
                 fwrite(d, 1, sizeof(d), b->desc) != sizeof(d);
    free(out);
    if (failed) {
        return cc_fail(err, "Cannot write directory frame: %s", strerror(errno));
    }
    return 0;
}

#ifndef _WIN32
static int copy_range(FILE *dest, int source, uint64_t pos, uint64_t left, struct cc_error *err)
{
    uint8_t block[65536];
    while (left) {
        size_t n = left < sizeof(block) ? (size_t)left : sizeof(block);
        if (cc_cancelled || cc_read_at(source, block, n, pos, err) ||
            fwrite(block, 1, n, dest) != n)
            return cc_fail(err, "Cannot copy catalog frames");
        pos += n;
        left -= n;
    }
    return 0;
}

static int flush_pending(struct cc_builder *b, struct cc_error *err)
{
    if (b->pending_length && copy_range(b->dest, b->sort.retained->fd, b->pending_offset,
                                        b->pending_length, err))
        return -1;
    b->pending_length = 0;
    return 0;
}

/* Compare every encoded byte, including names, parent row IDs and optional
 * fields. A matching compressed frame says nothing about digest identity.
 * The separate posting map still determines which old keys can survive. */
static int retain_frame(struct cc_builder *b, struct cc_error *err)
{
    struct cc_catalog *old = b->sort.retained;
    uint64_t n = b->disk.section[CC_DATA].count;
    if (!b->compare_frames || !old || n >= old->disk.section[CC_DATA].count)
        return 0;
    if (cc_frame_read(old, (uint32_t)(n * CC_FRAME), err))
        return -1;
    if (old->frame_size != b->length || memcmp(old->frame, b->frame, b->length))
        return 0;
    const uint8_t *prior = cc_page_read(old, CC_DATA, n, err);
    if (!prior)
        return -1;
    off_t pos = ftello(b->dest);
    if (pos < 0)
        return cc_fail(err, "Cannot locate retained catalog frame");
    uint8_t desc[CC_DESC];
    memcpy(desc, prior, sizeof(desc));
    cc_put64(desc, (uint64_t)pos + b->pending_length);
    if (fwrite(desc, 1, sizeof(desc), b->desc) != sizeof(desc))
        return cc_fail(err, "Cannot retain catalog descriptor");
    if (!b->pending_length)
        b->pending_offset = cc_get64(prior);
    b->pending_length += cc_get32(prior + 12);
    return 1;
}
#endif

static int flush_frame(struct cc_builder *b, struct cc_error *err)
{
    if (!b->frame_rows)
        return 0;
#ifndef _WIN32
    int retained = retain_frame(b, err);
    if (retained < 0)
        return -1;
    if (!retained) {
        b->same_body = false;
        if (flush_pending(b, err))
            return -1;
    }
    if (!retained && compress_frame(b, err))
        return -1;
#else
    if (compress_frame(b, err))
        return -1;
#endif
    b->disk.section[CC_DATA].count++;
    b->frame_rows = 0;
    b->length = 4 * CC_FRAME;
    memset(b->frame, 0, b->length);
    return 0;
}

static int push_row(struct cc_builder *b, const struct cc_entry *e, uint32_t parent,
                    const char *name, bool add_digest, struct cc_error *err)
{
    struct cc_info *m = &b->info;
    uint32_t row = (uint32_t)m->rows;
    size_t len = strlen(name);
    if (cc_cancelled) {
        return cc_fail(err, "Scan cancelled");
    }
    if (!cc_format_name(e->format_hint) || (e->format_hint && (!e->verified || !e->key.size)))
        return cc_fail(err, "Invalid format code at %s", name);
    if (row + 1 >= CC_LIMIT || b->length + CC_ENTRY_SIZE + len + e->metadata_size > CC_FRAME_MAX) {
        return cc_fail(err, "Catalog capacity exceeded at %s", name);
    }
    if (row == b->capacity) {
        b->capacity += CC_SORT_COUNT;
        void *refs = realloc(b->refs, b->capacity * sizeof(*b->refs));
        if (!refs) {
            return cc_fail(err, "Cannot grow row table");
        }
        b->refs = refs;
    }
    if (parent == CC_ROW_NONE) {
        b->disk.root_count++;
    } else {
        if (parent >= row) {
            return cc_fail(err, "Bad parent at %s", name);
        }
        if (!b->refs[parent].count++) {
            b->refs[parent].id = row;
        }
    }
    b->refs[row] = (struct cc_ref){.id = CC_ROW_NONE};
    if (e->kind == CC_DIR) {
        m->dirs++;
        b->refs[row].id = row + 1;
    } else if (e->kind == CC_FILE) {
        if (e->key.size > UINT64_MAX - m->logical_bytes) {
            return cc_fail(err, "File size total overflow");
        }
        m->files++;
        m->logical_bytes += e->key.size;
        if (!e->verified) {
            m->unverified++;
        } else if (!e->key.size) {
            m->empty++;
        } else if (add_digest && cc_sort_push(b, &e->key, row, err)) {
            return -1;
        }
    }
    if (e->meta_flags & CC_META_INCOMPLETE) {
        ++m->metadata_partial;
    }
    if ((e->meta_flags & CC_META_INCOMPLETE) || (e->kind == CC_FILE && !e->verified)) {
        ++m->issues;
    }
    if (!b->frame_rows) {
        cc_prefix(b->first_name, name, len);
    }
    cc_put32(b->frame + 4 * b->frame_rows, b->length);
    uint8_t *p = b->frame + b->length;
    cc_put32(p, parent);
    cc_put32(p + 4, (uint32_t)e->kind | ((uint32_t)e->verified << 8) |
                        ((e->meta_flags & (CC_META_PARTIAL | CC_META_LOCAL_OWNER)) << 9) |
                        ((e->meta_flags & CC_META_EXTENDED) << 21) |
                        ((uint32_t)e->format_hint << 11) | ((uint32_t)e->read_issue << 16) |
                        ((uint32_t)e->attribute_issue << 20));
    cc_put32(p + 8, e->mode);
    cc_put32(p + 12, e->uid);
    cc_put32(p + 16, e->gid);
    cc_put32(p + 20, (uint32_t)e->metadata_size);
    cc_put64(p + 24, e->key.size);
    cc_put64(p + 32, (uint64_t)e->mtime_ns);
    cc_put64(p + 40, (uint64_t)e->atime_ns);
    cc_put64(p + 48, (uint64_t)e->ctime_ns);
    cc_put64(p + 56, (uint64_t)e->btime_ns);
    memcpy(p + CC_ENTRY_SIZE, name, len);
    if (e->metadata_size) {
        memcpy(p + CC_ENTRY_SIZE + len, e->metadata, e->metadata_size);
    }
    b->length += (uint32_t)(CC_ENTRY_SIZE + len + e->metadata_size);
    m->rows++;
    return ++b->frame_rows == CC_FRAME ? flush_frame(b, err) : 0;
}

int cc_builder_push(struct cc_builder *b, const struct cc_entry *e, uint32_t parent,
                    const char *name, struct cc_error *err)
{
    return push_row(b, e, parent, name, true, err);
}

/* Preserve the old row order within every set of identical files. The
 * original digest index then serves as one more sorted input, without a
 * random digest fetch and a new scratch item per retained path. */
int cc_retain_begin(struct cc_builder *b, struct cc_catalog *old, struct cc_error *err)
{
    if (cc_catalog_verify(old, err))
        return -1;
    uint32_t *positions = malloc((old->info.rows + 1) * sizeof(*positions));
    if (!positions)
        return cc_fail(err, "Cannot allocate retained row map");
    memset(positions, 0xff, old->info.rows * sizeof(*positions));
    b->sort.positions = positions;
    b->sort.retained = old;
    return 0;
}

/* Private to the builder. Both directory row IDs and digest ordinals are
 * strictly below CC_LIMIT. Publication always resolves this placeholder. */
#define CC_GROUP_PENDING CC_LIMIT

int cc_retain_row(struct cc_builder *b, const struct cc_entry *e, uint32_t parent,
                  struct cc_error *err)
{
    if (!b->sort.retained || e->row >= b->sort.retained->info.rows)
        return cc_fail(err, "Invalid retained catalog row");
    uint32_t row = (uint32_t)b->info.rows;
    bool indexed = e->kind == CC_FILE && e->verified && e->key.size;
    if (e->row != row && indexed)
        b->same_body = false;
    b->sort.positions[e->row] = row;
    if (push_row(b, e, parent, e->path, false, err))
        return -1;
    if (indexed)
        b->refs[row].id = CC_GROUP_PENDING;
    return 0;
}

int cc_write_section(struct cc_builder *b, FILE *file, unsigned type, struct cc_error *err)
{
    uint64_t count = b->disk.section[type].count;
    unsigned slots = cc_slots(type);
    if (file && (fflush(file) || fseeko(file, 0, SEEK_SET))) {
        return cc_fail(err, "Cannot rewind catalog scratch");
    }
    for (uint64_t row = 0; row < count; row += slots) {
        uint8_t page[CC_PAGE] = {0};
        unsigned n = count - row < slots ? (unsigned)(count - row) : slots;
        if (type == CC_REF) {
            for (unsigned j = 0; j < n; ++j) {
                cc_put32(page + CC_HEADER + j * 8, b->refs[row + j].id);
                cc_put32(page + CC_HEADER + j * 8 + 4, b->refs[row + j].count);
            }
        } else if (fread(page + CC_HEADER, CC_BODY / slots, n, file) != n) {
            return cc_fail(err, "Cannot read catalog scratch");
        }
        if (cc_page_write(b->dest, page, type, row / slots, b->disk.tag, err)) {
            return -1;
        }
    }
    return 0;
}

static const char *field(struct cc_info *m, size_t i)
{
    return i == 0 ? m->root : i == 1 ? m->label : i == 2 ? m->note : m->exclude[i - 3];
}

int cc_catalog_start(struct cc_builder *b, uint8_t *header, struct cc_error *err)
{
    struct cc_info *m = &b->info;
    size_t len = 0;
    if (m->n_exclude > CC_STRING_MAX / 2) {
        return cc_fail(err, "Too many exclusions");
    }
    for (size_t i = 0; i < m->n_exclude + 3; i++) {
        const char *s = field(m, i);
        if (!s || (i >= 3 && !cc_valid_path(s)) || strlen(s) >= CC_STRING_MAX - len) {
            return cc_fail(err, "Invalid exclusion or oversized text in catalog");
        }
        len += strlen(s) + 1;
    }
    char *text = malloc(len);
    if (!text) {
        return cc_fail(err, "Cannot allocate catalog manifest");
    }
    size_t at = 0;
    for (size_t i = 0; i < m->n_exclude + 3; i++) {
        const char *s = field(m, i);
        size_t n = strlen(s) + 1;
        memcpy(text + at, s, n);
        at += n;
    }
    int failed = fwrite(header, 1, CC_PAGE, b->dest) != CC_PAGE ||
                 fwrite(text, 1, len, b->dest) != len || cc_sha256(text, len, header + 288);
    free(text);
    b->disk.strings = len;
    return failed ? cc_fail(err, "Cannot write catalog manifest") : 0;
}

#ifndef _WIN32
/* A repeated full scan still advances the date and token. Preserve the
 * page generation tag only when every row and digest reference is identical.
 * Linux can clone the already verified file before replacing its manifest. */
static int repeat_inventory(struct cc_builder *b, struct cc_catalog *old, struct cc_error *err)
{
    struct stat st;
    uint8_t header[CC_PAGE];
    if (fstat(old->fd, &st) || cc_read_at(old->fd, header, sizeof(header), 0, err) ||
        fflush(b->dest))
        return cc_fail(err, "Cannot read the unchanged inventory");
    bool cloned = false;
#if defined(__linux__) && defined(FICLONE)
    cloned = ioctl(fileno(b->dest), FICLONE, old->fd) == 0;
#endif
    if (!cloned && (fseeko(b->dest, 0, SEEK_SET) ||
                    copy_range(b->dest, old->fd, 0, (uint64_t)st.st_size, err)))
        return cc_fail(err, "Cannot retain the previous inventory");
    memcpy(header + 101, b->info.token, 37);
    cc_put64(header + 208, (uint64_t)b->info.scanned);
    memset(header + CC_WIN_BINDING, 0, CC_WIN_BINDING_BYTES);
    if (cc_cancelled || fseeko(b->dest, 0, SEEK_SET) ||
        cc_page_write(b->dest, header, 0, 0, old->disk.tag, err) ||
        fflush(b->dest) || fsync(fileno(b->dest)))
        return cc_fail(err, "Cannot publish the updated scan date");
    cc_progress("Retained all checked catalog rows and indexes%s\n",
                cloned ? " using a filesystem clone" : "");
    return 0;
}

#endif

static int copy_sections(struct cc_builder *b, struct cc_catalog *old, unsigned first,
                         unsigned last, struct cc_error *err)
{
    for (unsigned t = first; t <= last; ++t) {
        unsigned slots = cc_slots(t);
        uint64_t count = old->disk.section[t].count;
        b->disk.section[t].count = count;
        for (uint64_t row = 0; row < count; row += slots) {
            if (cc_cancelled) {
                return cc_fail(err, "Catalog edit cancelled");
            }
            const uint8_t *p = cc_page_read(old, t, row, err);
            uint8_t page[CC_PAGE];
            if (!p) {
                return -1;
            }
            memcpy(page + CC_HEADER, p, CC_BODY);
            if (t == CC_DATA) {
                for (unsigned j = 0; j < slots && row + j < count; ++j) {
                    uint8_t *d = page + CC_HEADER + j * CC_DESC;
                    uint64_t off = cc_get64(d);
                    if (off < CC_PAGE + old->disk.strings || off >= old->disk.end_frames) {
                        return cc_fail(err, "Invalid source frame offset");
                    }
                    cc_put64(d, off - old->disk.strings + b->disk.strings);
                }
            }
            if (cc_page_write(b->dest, page, t, row / slots, b->disk.tag, err)) {
                return -1;
            }
        }
    }
    return 0;
}

/* Even when directory metadata or empty entries changed, digest pages
 * remain valid if every occurrence retained its old index. The checked
 * catalog is immutable. New directories must keep their own child ranges. */
static int write_indexes(struct cc_builder *b, struct cc_error *err)
{
    struct cc_catalog *old = b->sort.retained;
    struct cc_info *m = &b->info;
    uint64_t indexed = m->files - m->unverified - m->empty;
    if (!old || !indexed || b->sort.total ||
        indexed != old->info.files - old->info.unverified - old->info.empty)
        return cc_sort_build(b, err);
    uint64_t unchanged = 0;
    for (uint32_t i = 0; i < m->rows; ++i) {
        if (cc_cancelled)
            return cc_fail(err, "Catalog build cancelled");
        if (b->refs[i].id != CC_GROUP_PENDING)
            continue;
        if (i >= old->info.rows || b->sort.positions[i] != i)
            return cc_sort_build(b, err);
        ++unchanged;
    }
    if (unchanged != indexed)
        return cc_sort_build(b, err);
    for (uint32_t i = 0; i < m->rows; ++i) {
        if (cc_cancelled)
            return cc_fail(err, "Catalog build cancelled");
        if (b->refs[i].id == CC_GROUP_PENDING && cc_group_ref(old, i, &b->refs[i].id, err))
            return -1;
    }
    if (copy_sections(b, old, CC_DIGEST, CC_POST, err))
        return -1;
    m->groups = old->info.groups;
    m->unique_bytes = old->info.unique_bytes;
    cc_progress("Retained checked digest, fence and posting pages for %llu files\n",
                (unsigned long long)indexed);
    return 0;
}

int cc_catalog_finish(struct cc_builder *b, uint8_t *h, struct cc_catalog *copy, struct cc_error *err)
{
    struct cc_info *m = &b->info;
    if (flush_frame(b, err)) {
        return -1;
    }
    off_t pos = ftello(b->dest);
    size_t pad = (CC_PAGE - (size_t)pos % CC_PAGE) % CC_PAGE;
    uint8_t zeros[CC_PAGE] = {0};
    if (pos < 0 || fwrite(zeros, 1, pad, b->dest) != pad) {
        return cc_fail(err, "Cannot align catalog");
    }
    b->disk.section[CC_REF].count = m->rows;
    if (copy) {
        b->disk.root_count = copy->disk.root_count;
        if (copy_sections(b, copy, CC_DATA, CC_REF, err)) {
            return -1;
        }
    } else if (cc_write_section(b, b->desc, CC_DATA, err) || write_indexes(b, err) ||
               cc_write_section(b, NULL, CC_REF, err)) {
        return -1;
    }
    memcpy(h + 64, m->uuid, 37);
    memcpy(h + 101, m->token, 37);
    cc_put64(h + 144, m->rows);
    cc_put64(h + 152, m->files);
    cc_put64(h + 160, m->dirs);
    cc_put64(h + 168, m->groups);
    cc_put64(h + 176, m->logical_bytes);
    cc_put64(h + 184, m->unique_bytes);
    cc_put64(h + 192, m->unverified);
    cc_put64(h + 200, m->empty);
    cc_put64(h + 320, m->metadata_partial);
    cc_put64(h + 328, m->issues);
    cc_put64(h + 208, (uint64_t)m->scanned);
    cc_put32(h + 216, (uint32_t)m->n_exclude);
    cc_put32(h + 220, b->disk.root_count);
    cc_put64(h + 224, b->disk.strings);
    cc_put64(h + 232, (uint64_t)pos);
    for (unsigned t = CC_DATA; t < CC_SECTIONS; ++t) {
        cc_put64(h + 240 + 8 * t, b->disk.section[t].count);
    }
    if (fseeko(b->dest, 0, SEEK_SET) || cc_page_write(b->dest, h, 0, 0, b->disk.tag, err) ||
        fflush(b->dest) ||
#ifdef _WIN32
        _commit(fileno(b->dest))) {
#else
        fsync(fileno(b->dest))) {
#endif
        return cc_fail(err, "Cannot sync catalog: %s", strerror(errno));
    }
    return 0;
}

#ifndef _WIN32
/* Native Windows publication uses an exclusive handle and a no-replace
 * rename. The manifest, row encoder, merge and verifier are shared. */
static int filter_rows(struct cc_builder *b, struct cc_catalog *old, const char *rel,
                       struct cc_error *err)
{
    struct cc_entry e = {0};
    size_t next = 0;
    int rc = rel ? cc_lookup(old, rel, &e, err) : 1;
    if (rc < 0) {
        return -1;
    }
    uint64_t omit = rc ? UINT64_MAX : e.row;
    cc_entry_clear(&e);
    if (cc_retain_begin(b, old, err))
        return -1;
    uint32_t *map = b->sort.positions;
    for (uint32_t i = 0; i < old->info.rows; ++i) {
        uint32_t parent;
        if (cc_read_entry(old, i, &e, &parent, err)) {
            return -1;
        }
        if (i != omit && (parent == CC_ROW_NONE || map[parent] != CC_ROW_NONE)) {
            uint32_t destination = parent == CC_ROW_NONE ? CC_ROW_NONE : map[parent];
            if (next < b->n_updates && i == b->updates[next].entry.row) {
                rc = cc_builder_push(b, &b->updates[next++].entry, destination, e.path, err);
            } else
                rc = cc_retain_row(b, &e, destination, err);
        } else {
            rc = 0;
        }
        cc_entry_clear(&e);
        if (rc)
            return -1;
    }
    return next == b->n_updates ? 0 : cc_fail(err, "Correction references an unknown row");
}

#if defined(__linux__) && defined(O_TMPFILE)
/* Verify the pinned anonymous file before giving it a name. A killed
 * builder leaves only its resumable journal. Linking never replaces an
 * existing file. Some filesystems allow O_TMPFILE but prohibit linking,
 * so the caller can still fall back to a checked named sibling. */
static int publish_initial(struct cc_builder *b, int dir, const char *base, const char *file,
                           char *tmp, struct cc_error *err)
{
    int fd = fileno(b->dest);
    struct cc_catalog pinned = {.fd = fd, .info = b->info};
    if (cc_catalog_verify(&pinned, err) || cc_check_source(b, err))
        return -1;
    struct stat expected, current;
    if (cc_cancelled || fstat(dir, &expected) || stat(base, &current) ||
        current.st_dev != expected.st_dev || current.st_ino != expected.st_ino)
        return cc_fail(err, "Scan cancelled or catalog directory changed");
    const char *leaf = strrchr(file, '/');
    leaf = leaf ? leaf + 1 : file;
    if (!linkat(fd, "", dir, leaf, AT_EMPTY_PATH))
        return 0;
    if (errno == EEXIST)
        return cc_fail(err, "Catalog replaced during scan. Refusing to publish");
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
    if (!linkat(AT_FDCWD, path, dir, leaf, AT_SYMLINK_FOLLOW))
        return 0;
    if (errno == EEXIST)
        return cc_fail(err, "Catalog replaced during scan. Refusing to publish");
    struct stat st;
    if (fstat(fd, &st) || cc_cancelled)
        return cc_fail(err, "Cannot read the staged catalog");
    sprintf(tmp, "%s.new.XXXXXX", file);
    int named = mkstemp(tmp);
    if (named < 0) {
        *tmp = 0;
        return cc_fail(err, "Cannot reserve a catalog staging file");
    }
    FILE *dest = fdopen(named, "w+b");
    if (!dest) {
        close(named);
        return cc_fail(err, "Cannot open the staged catalog");
    }
    if (copy_range(dest, fd, 0, (uint64_t)st.st_size, err) || fflush(dest) || fsync(named)) {
        fclose(dest);
        return cc_fail(err, "Cannot save the staged catalog");
    }
    fclose(b->dest);
    b->dest = dest;
    return 1;
}
#endif

enum build_mode { build_scan, build_filter, build_description };

static int publish(const char *file, struct cc_builder *b, struct cc_catalog *old,
                   enum build_mode mode, const char *omit, bool force, struct cc_error *err)
{
    int rc = -1, dir = -1;
    uint8_t header[CC_PAGE] = {0};
    char *tmp = malloc(strlen(file) + 20), *parent = strdup(file);
    if (!tmp || !parent) {
        free(tmp);
        free(parent);
        return cc_fail(err, "Cannot allocate catalog path");
    }
    char *slash = strrchr(parent, '/');
    if (slash) {
        slash[slash == parent] = 0;
    }
    char *base = realpath(slash ? parent : ".", NULL);
    free(parent);
    *tmp = 0;
    if (!base) {
        cc_fail(err, "Catalog directory: %s", strerror(errno));
        goto done;
    }
    size_t len = strlen(b->info.root);
    if (mode == build_scan && !strncmp(b->info.root, base, len) &&
        (!base[len] || base[len] == '/' || len == 1)) {
        cc_fail(err, "Place catalog outside scanned source");
        goto done;
    }
    dir = open(base, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    if (dir < 0 || cc_uuid(b->info.token, err)) {
        cc_fail(err, "Cannot prepare catalog directory");
        goto done;
    }
    memcpy(b->disk.tag, b->info.token, 16);
    int fd = -1;
#if defined(__linux__) && defined(O_TMPFILE)
    if (b->initial_file)
        fd = openat(dir, ".", O_RDWR | O_TMPFILE | O_CLOEXEC, 0600);
#endif
    if (fd < 0) {
        sprintf(tmp, "%s.new.XXXXXX", file);
        fd = mkstemp(tmp);
    }
    if (fd < 0) {
        *tmp = 0;
        cc_fail(err, "Cannot create temporary catalog: %s", strerror(errno));
        goto done;
    }
    b->dest = fdopen(fd, "w+b");
    if (!b->dest) {
        close(fd);
        cc_fail(err, "Cannot open temporary catalog");
        goto done;
    }
    /* An offline description or filter may edit a native Windows
     * publication. Preserve its checked root evidence until a live scan. */
    if (mode != build_scan && old &&
        cc_read_at(old->fd, header + CC_WIN_BINDING, CC_WIN_BINDING_BYTES, CC_WIN_BINDING, err)) {
        goto done;
    }
    if (cc_catalog_start(b, header, err)) {
        goto done;
    }
    if (b->initial_file) {
        b->initial_dir = dir;
        b->manifest = header + 288;
    }
    if (mode == build_description) {
        uint64_t start = CC_PAGE + old->disk.strings;
        if (copy_range(b->dest, old->fd, start, old->disk.end_frames - start, err) ||
            cc_catalog_finish(b, header, old, err)) {
            goto done;
        }
    } else {
        b->desc = tmpfile();
        b->frame = calloc(1, CC_FRAME_MAX);
        b->length = 4 * CC_FRAME;
        if (!b->desc || !b->frame) {
            cc_fail(err, "Cannot allocate catalog scratch");
            goto done;
        }
        if (old && mode == build_scan && !force && !b->confirmed) {
            uint8_t text[32];
            b->compare_frames = true;
            b->same_body = old->disk.strings == b->disk.strings &&
                           !cc_sha256(old->strings, old->disk.strings, text) &&
                           !memcmp(text, header + 288, sizeof(text));
        }
        if ((mode == build_filter ? filter_rows(b, old, omit, err)
                                  : cc_enumerate(b, old, force, err)) ||
            flush_frame(b, err))
            goto done;
        if (b->same_body && b->sort.retained && !b->sort.total && b->info.rows == old->info.rows) {
            if (b->folder) {
                struct stat prior, live;
                if (cc_cancelled || fstat(old->fd, &prior) || lstat(file, &live) ||
                    !cc_stat_unchanged(&prior, &live)) {
                    cc_fail(err, "Folder update cancelled or catalog replaced");
                    goto done;
                }
                rc = cc_check_source(b, err);
                if (!rc)
                    cc_progress("Folder unchanged. Retained the checked catalog publication\n");
                goto done;
            }
            if (repeat_inventory(b, old, err))
                goto done;
        } else if (flush_pending(b, err) || cc_catalog_finish(b, header, NULL, err)) {
            goto done;
        }
    }
    free(b->refs);
    b->refs = NULL;
    free(b->sort.positions);
    b->sort.positions = NULL;
    free(b->frame);
    b->frame = NULL;
#if defined(__linux__) && defined(O_TMPFILE)
    if (!*tmp) {
        int initial = publish_initial(b, dir, base, file, tmp, err);
        if (initial < 0)
            goto done;
        if (!initial)
            goto published;
    }
#endif
    int failed = fclose(b->dest);
    b->dest = NULL;
    if (failed || cc_cancelled) {
        cc_fail(err, "Cannot publish catalog: %s", cc_cancelled ? "cancelled" : strerror(errno));
        goto done;
    }
    struct cc_catalog *candidate = NULL;
    if (cc_catalog_open(tmp, &candidate, err) || cc_catalog_verify(candidate, err)) {
        cc_catalog_close(candidate);
        goto done;
    }
    struct stat expected, current;
    bool same = !fstat(candidate->fd, &expected) && !lstat(tmp, &current) &&
                current.st_dev == expected.st_dev && current.st_ino == expected.st_ino &&
                !strcmp(b->info.token, candidate->info.token);
    cc_catalog_close(candidate);
    /* Guard against an external replacement during a long scan, in
     * addition to the process-level writer lock held by the caller. */
    if (old) {
        same = same && !fstat(old->fd, &expected) && !lstat(file, &current) &&
               current.st_dev == expected.st_dev && current.st_ino == expected.st_ino;
    } else {
        same = same && lstat(file, &current) && errno == ENOENT;
    }
    if (!same) {
        cc_fail(err, "Catalog replaced during scan. Refusing to publish");
        goto done;
    }
    if (b->guarded && cc_check_source(b, err)) {
        goto done;
    }
    if (cc_cancelled || rename(tmp, file)) {
        cc_fail(err, "Cannot publish catalog: %s", cc_cancelled ? "cancelled" : strerror(errno));
        goto done;
    }
    *tmp = 0;
#if defined(__linux__) && defined(O_TMPFILE)
published:
#endif
    if (fsync(dir)) {
        cc_fail(err, "Catalog published but directory sync failed: %s", strerror(errno));
        goto done;
    }
    rc = 0;
done:
    cc_checkpoint_close(b->checkpoint, !rc);
    if (b->guarded && mode == build_scan) {
        close(b->source_fd);
    }
    if (b->dest) {
        fclose(b->dest);
    }
    if (b->desc) {
        fclose(b->desc);
    }
    if (b->sort.file) {
        fclose(b->sort.file);
    }
    if (*tmp) {
        unlink(tmp);
    }
    if (dir >= 0) {
        close(dir);
    }
    free(base);
    free(b->sort.items);
    free(b->sort.positions);
    free(b->refs);
    free(b->frame);
    free(tmp);
    return rc;
}

static bool uuid_filename(const char *file, char id[37])
{
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;
    if (strlen(base) != 40 || strcmp(base + 36, ".cci") || base[14] != '4' ||
        !strchr("89ab", base[19])) {
        return false;
    }
    for (unsigned i = 0; i < 36; ++i) {
        bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? base[i] != '-' : !strchr("0123456789abcdef", base[i])) {
            return false;
        }
    }
    memcpy(id, base, 36);
    id[36] = 0;
    return true;
}

int cc_scan_initial(const char *file, const char *root, const char *label, const char *note,
                    const char *const *exclude, size_t n, bool resume,
                    struct cc_root_hint *observed, struct cc_error *err)
{
    struct cc_builder b = {.initial_file = file, .observed_root = observed, .resume = resume};
    struct stat st;
    if (!lstat(file, &st) || errno != ENOENT)
        return cc_fail(err, "Choose an unused catalog location");
    if (!uuid_filename(file, b.info.uuid) && cc_uuid(b.info.uuid, err))
        return -1;
    b.info.root = root;
    b.info.label = label;
    b.info.note = note;
    b.info.exclude = exclude;
    b.info.n_exclude = n;
    b.info.scanned = time(NULL);
    return publish(file, &b, NULL, build_scan, NULL, true, err);
}

int cc_scan_guarded(const char *file, const char *root, const char *label, const char *note,
                    const char *const *exclude, size_t n, bool force, bool confirmed,
                    const struct cc_root_hint *expected, struct cc_root_hint *observed,
                    struct cc_error *err)
{
    struct cc_catalog *old = NULL;
    struct cc_builder b = {
        .confirmed = confirmed, .expected_root = expected, .observed_root = observed};
    struct stat st;
    if (lstat(file, &st) == 0) {
        if (cc_catalog_open(file, &old, err)) {
            return -1;
        }
        memcpy(b.info.uuid, old->info.uuid, 37);
    } else if (errno != ENOENT ||
               (!uuid_filename(file, b.info.uuid) && cc_uuid(b.info.uuid, err))) {
        return cc_fail(err, "Cannot initialize catalog %s", file);
    }
    char *base = realpath(root, NULL);
    if (!base) {
        cc_catalog_close(old);
        return cc_fail(err, "Source %s: %s", root, strerror(errno));
    }
    b.info.root = base;
    b.info.label = label ? label : old ? old->info.label : base;
    b.info.note = note ? note : old ? old->info.note : "";
    b.info.exclude = !exclude && old ? old->info.exclude : exclude;
    b.info.n_exclude = !exclude && old ? old->info.n_exclude : n;
    b.info.scanned = time(NULL);
    int rc = publish(file, &b, old, build_scan, NULL, force, err);
    free(base);
    cc_catalog_close(old);
    return rc;
}

int cc_scan_folder(const char *file, struct cc_catalog *old, const char *root, const char *folder,
                   bool force, const struct cc_root_hint *expected, struct cc_root_hint *observed,
                   struct cc_error *err)
{
    if (!old || !cc_valid_path(folder) || cc_omitted(&old->info, folder))
        return cc_fail(err, "Choose an indexed source-relative folder outside the exclusions");
    if (!expected || !observed || strcmp(old->info.root, root))
        return cc_fail(err, "Refresh the entire source first to confirm the changed binding");
    struct cc_builder b = {.folder = folder, .expected_root = expected, .observed_root = observed};
    memcpy(b.info.uuid, old->info.uuid, 37);
    b.info.root = old->info.root;
    b.info.label = old->info.label;
    b.info.note = old->info.note;
    /* A subtree observation must not advance the full-source scan date. */
    b.info.scanned = old->info.scanned;
    b.info.exclude = old->info.exclude;
    b.info.n_exclude = old->info.n_exclude;
    return publish(file, &b, old, build_scan, NULL, force, err);
}

int cc_exclude(const char *file, const char *rel, struct cc_error *err)
{
    struct cc_catalog *old;
    if (!cc_valid_path(rel)) {
        return cc_fail(err, "Invalid exclusion path");
    }
    if (cc_catalog_open(file, &old, err)) {
        return -1;
    }
    if (cc_omitted(&old->info, rel)) {
        cc_catalog_close(old);
        return 0;
    }
    struct cc_builder b = {0};
    size_t n = old->info.n_exclude;
    const char **rules = malloc((n + 1) * sizeof(*rules));
    if (!rules) {
        cc_catalog_close(old);
        return cc_fail(err, "Cannot allocate exclusions");
    }
    memcpy(rules, old->info.exclude, n * sizeof(*rules));
    rules[n] = rel;
    memcpy(b.info.uuid, old->info.uuid, 37);
    b.info.root = old->info.root;
    b.info.label = old->info.label;
    b.info.note = old->info.note;
    b.info.scanned = old->info.scanned;
    b.info.exclude = rules;
    b.info.n_exclude = n + 1;
    int rc = publish(file, &b, old, build_filter, rel, false, err);
    free(rules);
    cc_catalog_close(old);
    return rc;
}

int cc_include(const char *file, const char *rel, struct cc_error *err)
{
    if (!cc_valid_path(rel)) {
        return cc_fail(err, "Invalid exclusion path");
    }
    struct cc_catalog *old;
    if (cc_catalog_open(file, &old, err)) {
        return -1;
    }
    struct cc_builder b = {.info = old->info};
    size_t n = b.info.n_exclude;
    const char **rules = malloc((n + 1) * sizeof(*rules));
    if (!rules) {
        cc_catalog_close(old);
        return cc_fail(err, "Cannot allocate exclusions");
    }
    b.info.n_exclude = 0;
    for (size_t i = 0; i < n; ++i) {
        if (strcmp(rel, old->info.exclude[i])) {
            rules[b.info.n_exclude++] = old->info.exclude[i];
        }
    }
    b.info.exclude = rules;
    /* The existing frames still describe the previously included scope.
     * Only a successful whole-source scan can certify the expanded scope. */
    b.info.scanned = 0;
    int rc = n == b.info.n_exclude ? cc_fail(err, "Choose an exact saved exclusion")
                                   : publish(file, &b, old, build_description, NULL, false, err);
    free(rules);
    cc_catalog_close(old);
    return rc;
}

int cc_catalog_describe(const char *file, const char *label, const char *note, struct cc_error *err)
{
    struct cc_catalog *old;
    if (cc_catalog_open(file, &old, err)) {
        return -1;
    }
    struct cc_builder b = {.info = old->info};
    b.info.label = label ? label : old->info.label;
    b.info.note = note ? note : old->info.note;
    int rc = 0;
    if (strcmp(b.info.label, old->info.label) || strcmp(b.info.note, old->info.note)) {
        rc = publish(file, &b, old, build_description, NULL, false, err);
    }
    cc_catalog_close(old);
    return rc;
}

int cc_scan(const char *file, const char *root, const char *label, const char *note,
            const char *const *exclude, size_t n, bool force, struct cc_error *err)
{
    return cc_scan_guarded(file, root, label, note, exclude, n, force, false, NULL, NULL, err);
}

int cc_scan_confirmed(const char *file, const char *root, const char *label, const char *note,
                      const char *const *exclude, size_t n, bool force, struct cc_error *err)
{
    return cc_scan_guarded(file, root, label, note, exclude, n, force, true, NULL, NULL, err);
}

int cc_apply_corrections(const char *file, struct cc_catalog *old, struct cc_update *updates,
                         size_t count, int root, const struct stat *original, char published[37],
                         struct cc_error *err)
{
    struct cc_builder b = {.updates = updates,
                           .n_updates = count,
                           .source_fd = root,
                           .guarded = true,
                           .source_snapshot = *original};
    memcpy(b.info.uuid, old->info.uuid, 37);
    b.info.root = old->info.root;
    b.info.label = old->info.label;
    b.info.note = old->info.note;
    b.info.scanned = old->info.scanned;
    b.info.exclude = old->info.exclude;
    b.info.n_exclude = old->info.n_exclude;
    int rc = publish(file, &b, old, build_filter, NULL, false, err);
    if (!rc && published) {
        memcpy(published, b.info.token, 37);
    }
    return rc;
}
#endif
