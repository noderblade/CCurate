#include "checkpoint.h"
#include "private.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>

/* The private journal is a prefix of verified file reads in traversal order.
 * During resume a single forward cursor merges it with live names. The
 * cursor can append once it has consumed the prefix. A changed file in
 * that prefix is re-read on every attempt, never taken from stale facts. */
enum { header_size = 176, prefix_size = 101, check_size = 32, max_path = 1024 * 1024 };
struct cc_checkpoint {
    int dir;
    FILE *stream;
    char name[96];
    bool writing, loaded;
    uint8_t previous[check_size], *record;
    size_t capacity;
    uint64_t count, bytes;
};

static bool same_file(struct cc_checkpoint *c, bool require_private)
{
    struct stat pinned, named;
    return !fstat(fileno(c->stream), &pinned) && S_ISREG(pinned.st_mode) &&
           pinned.st_nlink == 1 &&
           (!require_private || (pinned.st_uid == geteuid() && !(pinned.st_mode & 077))) &&
           !fstatat(c->dir, c->name, &named, AT_SYMLINK_NOFOLLOW) &&
           named.st_dev == pinned.st_dev && named.st_ino == pinned.st_ino;
}

static int sync_records(struct cc_checkpoint *c)
{
    c->bytes = 0;
    return fflush(c->stream) || fsync(fileno(c->stream));
}

void cc_checkpoint_close(struct cc_checkpoint *c, bool published)
{
    if (!c)
        return;
    if (c->stream) {
        if (published) {
            if (!same_file(c, true) || unlinkat(c->dir, c->name, 0) || fsync(c->dir))
                cc_progress("Catalog published. Checkpoint cleanup needs review at %s\n", c->name);
        } else if (c->writing && sync_records(c))
            cc_progress("Cannot sync the last scan checkpoint. Earlier reads may still resume.\n");
        fclose(c->stream);
    }
    free(c->record);
    free(c);
}

static bool valid_header(const uint8_t *saved, const uint8_t *expected)
{
    uint8_t digest[32];
    return !memcmp(saved, expected, 40) &&
           !cc_sha256(saved, header_size - check_size, digest) &&
           !memcmp(digest, saved + header_size - check_size, check_size);
}

int cc_checkpoint_open(struct cc_checkpoint **out, int dir, const char *catalog,
                       const uint8_t manifest[32], const struct cc_root_hint *root, bool resume,
                       struct cc_error *err)
{
    if (cc_root_compare(root, root) != CC_ROOT_MATCH) {
        if (resume)
            return cc_fail(err, "Cannot confirm this root for resume. Check it and start a fresh scan");
        cc_progress("Checkpoint reuse unavailable. This source lacks stable root evidence.\n");
        return 0;
    }
    struct cc_checkpoint *c = calloc(1, sizeof(*c));
    if (!c)
        return cc_fail(err, "Cannot allocate scan checkpoint");
    c->dir = dir;
    uint8_t header[header_size] = "CCSCAN1";
    if (cc_sha256(catalog, strlen(catalog), header + 8))
        goto fail;
    memcpy(header + 40, manifest, 32);
    memcpy(header + 72, root->volume, 64);
    cc_put64(header + 136, (uint64_t)root->birth_ns);
    if (cc_sha256(header, header_size - check_size, header + header_size - check_size))
        goto fail;
    char key[65];
    cc_hex(header + 8, 32, key);
    snprintf(c->name, sizeof(c->name), ".ccurate-scan-%s", key);
    int flags = O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
    int fd = -1;
    if (!resume)
        fd = openat(dir, c->name, flags | O_CREAT | O_EXCL, 0600);
    bool created = fd >= 0;
    if (!created && (resume || errno == EEXIST)) {
        struct stat st;
        if (!fstatat(dir, c->name, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode))
            fd = openat(dir, c->name, flags);
    }
    if (fd < 0 || !(c->stream = fdopen(fd, "r+b"))) {
        if (fd >= 0)
            close(fd);
        goto fail;
    }
    if (!same_file(c, true) || flock(fd, LOCK_EX | LOCK_NB)) {
        if (created && same_file(c, false))
            unlinkat(dir, c->name, 0);
        goto fail;
    }
    memcpy(c->previous, header + header_size - check_size, check_size);
    if (!created) {
        uint8_t saved[header_size];
        if (fread(saved, 1, sizeof(saved), c->stream) != sizeof(saved) ||
            !valid_header(saved, header))
            goto fail;
        if (resume && memcmp(saved, header, sizeof(saved))) {
            cc_checkpoint_close(c, false);
            return cc_fail(err, "Checkpoint differs. Review the original source, name, comment "
                                "and exclusions before resuming");
        }
    }
    if (!resume) {
        if (fseeko(c->stream, 0, SEEK_SET) || ftruncate(fd, 0) ||
            fwrite(header, 1, sizeof(header), c->stream) != sizeof(header) || sync_records(c) ||
            fsync(dir)) {
            cc_checkpoint_close(c, created);
            return cc_fail(err, "Cannot initialize scan checkpoint beside the catalog");
        }
        c->writing = true;
    } else {
        cc_progress("Resuming scan. Rechecking source paths and previously completed reads.\n");
    }
    *out = c;
    return 0;
fail:
    cc_checkpoint_close(c, false);
    if (resume)
        return cc_fail(err, "No usable scan checkpoint here. Check the catalog location or start fresh");
    /* Some catalog volumes do not implement private file modes or locking.
     * Leave unrelated files untouched. A fresh scan still works there. */
    cc_progress("Cannot keep a private checkpoint here. Scanning without resume support.\n");
    return 0;
}

static int reserve(struct cc_checkpoint *c, size_t length, struct cc_error *err)
{
    size_t total = check_size + prefix_size + length + check_size;
    if (total > c->capacity) {
        uint8_t *p = realloc(c->record, total);
        if (!p)
            return cc_fail(err, "Cannot allocate scan checkpoint row");
        c->record = p;
        c->capacity = total;
    }
    return 0;
}

/* A torn final record carries no evidence. Retain all complete reads before
 * it. A full record with a failed checksum must never be treated as EOF. */
static int advance(struct cc_checkpoint *c, struct cc_error *err)
{
    uint8_t len[4], digest[check_size];
    off_t start = ftello(c->stream);
    if (start < 0)
        return cc_fail(err, "Cannot locate scan checkpoint row");
    if (fread(len, 1, sizeof(len), c->stream) == sizeof(len)) {
        uint32_t n = cc_get32(len);
        if (!n || n > max_path)
            return cc_fail(err, "Invalid scan checkpoint length. Start a fresh scan");
        if (reserve(c, n, err))
            return -1;
        uint8_t *p = c->record + check_size;
        memcpy(p, len, sizeof(len));
        size_t rest = prefix_size + n + check_size - sizeof(len);
        if (fread(p + sizeof(len), 1, rest, c->stream) == rest) {
            memcpy(c->record, c->previous, check_size);
            if (cc_sha256(c->record, check_size + prefix_size + n, digest) ||
                memcmp(digest, p + prefix_size + n, sizeof(digest)) ||
                memchr(p + prefix_size, 0, n) || !cc_format_name(p[100]))
                return cc_fail(err, "Damaged scan checkpoint. Start a fresh scan");
            memcpy(c->previous, digest, check_size);
            p[prefix_size + n] = 0;
            c->loaded = true;
            return 0;
        }
    }
    if (ferror(c->stream) || !feof(c->stream) || fseeko(c->stream, start, SEEK_SET) ||
        ftruncate(fileno(c->stream), start))
        return cc_fail(err, "Cannot read the scan checkpoint");
    c->writing = true;
    return 0;
}

/* Breadth first, then unsigned basename order at every level. A slash
 * terminates a component and sorts before every legal name byte. */
static int path_order(const unsigned char *a, const unsigned char *b)
{
    int depth = 0;
    for (const unsigned char *p = a; *p; ++p)
        depth += *p == '/';
    for (const unsigned char *p = b; *p; ++p)
        depth -= *p == '/';
    if (depth)
        return depth;
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == '/' ? -1 : *b == '/' ? 1 : (int)*a - *b;
}

int cc_checkpoint_match(struct cc_checkpoint *c, const struct cc_entry *current,
                        struct cc_entry *prior, struct cc_error *err)
{
    while (c && !c->writing) {
        if (cc_cancelled)
            return cc_fail(err, "Scan cancelled while resuming");
        if (!c->loaded && advance(c, err))
            return -1;
        if (c->writing)
            break;
        const uint8_t *p = c->record + check_size;
        int order = path_order(p + prefix_size, (const unsigned char *)current->path);
        if (order > 0)
            break;
        c->loaded = false;
        if (order < 0)
            continue;
        if (cc_get64(p + 68) != current->key.size ||
            cc_get64(p + 76) != (uint64_t)current->mtime_ns ||
            cc_get64(p + 84) != (uint64_t)current->ctime_ns ||
            cc_get64(p + 92) != (uint64_t)current->btime_ns)
            break;
        prior->key.size = current->key.size;
        memcpy(prior->key.sha512, p + 4, 64);
        prior->format_hint = p[100];
        return 1;
    }
    return 0;
}

int cc_checkpoint_save(struct cc_checkpoint *c, const struct cc_entry *e, struct cc_error *err)
{
    if (!c || !c->writing || !e->verified || !e->key.size)
        return 0;
    size_t n = strlen(e->path);
    if (n > max_path)
        return 0;
    if (reserve(c, n, err))
        return -1;
    uint8_t *p = c->record + check_size;
    cc_put32(p, (uint32_t)n);
    memcpy(p + 4, e->key.sha512, 64);
    cc_put64(p + 68, e->key.size);
    cc_put64(p + 76, (uint64_t)e->mtime_ns);
    cc_put64(p + 84, (uint64_t)e->ctime_ns);
    cc_put64(p + 92, (uint64_t)e->btime_ns);
    p[100] = e->format_hint;
    memcpy(p + prefix_size, e->path, n);
    size_t size = prefix_size + n + check_size;
    c->bytes += e->key.size;
    memcpy(c->record, c->previous, check_size);
    if (cc_sha256(c->record, size, p + size - check_size) ||
        fwrite(p, 1, size, c->stream) != size ||
        ((c->count++ % 4096 == 0 || c->bytes >= 64 * 1024 * 1024) && sync_records(c)))
        return cc_fail(err, "Cannot save scan checkpoint. Check available catalog space");
    memcpy(c->previous, p + size - check_size, check_size);
    return 0;
}
