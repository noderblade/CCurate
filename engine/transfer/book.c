#include "ccurate/embedded.h"
#include "ledger.h"

#include <time.h>
#ifdef _WIN32
#include <io.h>
#include "../windows/execution.h"
#else
#include <sys/file.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif
#endif

static void put(uint8_t *p, uint64_t value, unsigned n)
{
    while (n--) {
        *p++ = value & 255;
        value >>= 8;
    }
}

static int io_at(int fd, uint8_t *p, size_t len, uint64_t off, bool writing)
{
    if (off > INT64_MAX || len > INT64_MAX - off) {
        return -1;
    }
    while (len) {
#ifdef _WIN32
        if (!writing || _lseeki64(fd, (int64_t)off, SEEK_SET) < 0 || len > INT_MAX)
            return -1;
        int n = _write(fd, p, (unsigned)len);
#else
        ssize_t n = writing ? pwrite(fd, p, len, (off_t)off) : pread(fd, p, len, (off_t)off);
#endif
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return -1;
        }
        len -= (size_t)n;
        p += n;
        off += (uint64_t)n;
    }
    return 0;
}

static int write_block(struct stream *b)
{
    uint8_t *block = b->book->block;
    size_t n = b->pos;
    put(block, b->remaining, 8);
    put(block + 8, b->kind, 4);
    put(block + 12, b->id, 8);
    memcpy(block + 20, b->chain, CHECK);
    if (cc_sha256(block, FIXED + n, b->chain)) {
        return -1;
    }
    memcpy(block + FIXED + n, b->chain, CHECK);
    if (io_at(b->book->db, block, OVERHEAD + n, b->offset, true)) {
        return -1;
    }
    b->offset += OVERHEAD + n;
    b->remaining -= n;
    b->pos = 0;
    return 0;
}

/* The measuring pass has no book attached. Resolve all new source references
 * and allocation failures before starting to append to the actual ledger. */
static void append(struct stream *b, const void *data, size_t n)
{
    const uint8_t *p = data;
    if (b->bad || (!p && n)) {
        b->bad = true;
        return;
    }
    if (!b->book) {
        if (n > UINT64_MAX - b->remaining) {
            b->bad = true;
        } else {
            b->remaining += n;
        }
        return;
    }
    if (n > b->remaining - b->pos) {
        b->bad = true;
        return;
    }
    while (n) {
        size_t part = n < PAYLOAD - b->pos ? n : PAYLOAD - b->pos;
        memcpy(b->book->block + FIXED + b->pos, p, part);
        b->pos += part;
        p += part;
        n -= part;
        if (b->pos == PAYLOAD && write_block(b)) {
            b->bad = true;
            return;
        }
    }
}

static void number(struct stream *b, uint64_t v, unsigned n)
{
    uint8_t bytes[8];
    if (n < 8 && v >> (8 * n)) {
        b->bad = true;
        return;
    }
    put(bytes, v, n);
    append(b, bytes, n);
}

static void string(struct stream *b, const char *s)
{
    size_t n = strlen(s);
    number(b, n, 4);
    append(b, s, n);
}

/* Source identity and its display strings are interned once. All subsequent
 * occurrences use a checked, short, one-based local reference. */
static void encode(struct cc_book *book, struct stream *b, const struct cc_placement *p,
                   size_t seen)
{
    string(b, p->dest);
    number(b, p->count, 4);
    const struct cc_entry *first = &p->origins->entry;
    number(b, first->kind, 1);
    number(b, first->key.size, 8);
    append(b, first->key.sha512, 64);
    for (size_t i = 0; i < p->count && !b->bad; i++) {
        const struct cc_origin *o = &p->origins[i];
        const struct cc_entry *e = &o->entry;
        size_t k;
        for (k = 0; k < book->nsources; k++) {
            struct cc_book_source *s = book->sources + k;
            if (!strcmp(o->uuid, s->uuid) && !strcmp(o->label, s->label) &&
                !strcmp(o->root, s->root)) {
                break;
            }
        }
        number(b, k + 1, 4);
        if (k == book->nsources) {
            struct cc_book_source *s = b->book ? NULL : cc_ledger_source(book, o->uuid, o->label, o->root);
            if (!s) {
                b->bad = true;
                break;
            }
            s->borrowed = true;
        }
        if (k == seen) {
            seen++;
            append(b, o->uuid, 36);
            string(b, o->label);
            string(b, o->root);
        }
        string(b, e->path);
        number(b, o->eligible | (e->verified << 1) | (e->meta_flags << 2), 1);
        number(b, e->mode, 4);
        number(b, e->uid, 4);
        number(b, e->gid, 4);
        number(b, e->mtime_ns, 8);
        number(b, e->atime_ns, 8);
        number(b, e->ctime_ns, 8);
        number(b, e->btime_ns, 8);
        number(b, e->metadata_size, 4);
        append(b, e->metadata, e->metadata_size);
    }
    if (seen != book->nsources) {
        b->bad = true;
    }
}

/* Use the writer's measuring pass against a private registry. The exact
 * placement that first interns a source can change with donor availability,
 * so the resulting block framing remains an estimate until publication. */
int cc_ledger_growth(const struct cc_book *book, const struct cc_placement *items, size_t n,
                     const size_t *ids, size_t reuse, uint64_t *growth, struct cc_error *err)
{
    struct cc_book scratch = {.nsources = book->nsources};
    if (scratch.nsources) {
        size_t bytes = scratch.nsources * sizeof(*scratch.sources);
        scratch.sources = malloc(bytes);
        if (!scratch.sources) {
            return cc_fail(err, "Cannot estimate archive source records");
        }
        memcpy(scratch.sources, book->sources, bytes);
    }
    uint64_t bytes = book->db < 0 ? HEADER : 0;
    for (size_t i = 0; i < n; i++) {
        const struct cc_operation *op = ids[i] == SIZE_MAX ? NULL : &book->ops[ids[i]];
        if (op && op->state == CC_COMPLETE) {
            continue;
        }
        if (!op) {
            struct stream b = {0};
            encode(&scratch, &b, items + i, scratch.nsources);
            if (b.bad || !cc_ledger_fits(b.remaining, UINT64_MAX - bytes)) {
                free(scratch.sources);
                return cc_fail(err, "Cannot measure new archive records");
            }
            bytes += b.remaining + OVERHEAD * (1 + (b.remaining - 1) / PAYLOAD);
        }
        /* READY stores supplier plus length-prefixed stage UUID. A matching
         * existing file has no stage. COMPLETE stores the completion time. */
        uint64_t tail = OVERHEAD + 8;
        if (!op || op->state == CC_INTENT) {
            tail += OVERHEAD + 8 + 36;
        }
        if (cc_cancelled || bytes > UINT64_MAX - tail) {
            free(scratch.sources);
            return cc_fail(err, "Archive estimate interrupted or too large");
        }
        bytes += tail;
    }
    free(scratch.sources);
    if (reuse > bytes / 36) {
        return cc_fail(err, "Inconsistent archive reuse count");
    }
    *growth = bytes - reuse * 36;
    return 0;
}

static int save_root(struct cc_book *book, unsigned slot)
{
    uint8_t data[SLOT] = {0};
    memcpy(data, "CCARCH02", 8);
    put(data + 8, book->sequence, 8);
    put(data + 16, book->end, 8);
    memcpy(data + 24, book->digest, CHECK);
    memcpy(data + 56, book->uuid, 36);
    if (cc_sha256(data, SLOT - CHECK, data + SLOT - CHECK)) {
        return -1;
    }
    return io_at(book->db, data, SLOT, slot * SLOT, true);
}

#ifdef _WIN32
static int cc_sync(int fd)
{
    return _commit(fd);
}

int cc_windows_initialize(struct cc_book *book, struct cc_error *err)
{
    book->end = HEADER;
    book->block = malloc(OVERHEAD + PAYLOAD);
    if (!book->block || save_root(book, 0) || save_root(book, 1) || cc_sync(book->db))
        return cc_fail(err, "Cannot synchronize the new Windows archive");
    return 0;
}
#else
static int load(struct cc_book *book, struct cc_error *err)
{
    struct stat s, after;
    if (fstat(book->db, &s) || !S_ISREG(s.st_mode) || s.st_nlink != 1 || s.st_size < 0)
        return cc_fail(err, "Unreadable archive database header");
    book->publication = s;
    int rc = cc_read_ledger(book, (uint64_t)s.st_size, err);
    if (!rc && (fstat(book->db, &after) || !cc_unchanged(&s, &after)))
        return cc_fail(err, "Archive changed during validation");
    return rc;
}

int cc_book_check(const struct cc_book *book, struct cc_error *err)
{
    if (!cc_bound(book->root, book->path)) {
        return cc_fail(err, "Destination changed or disconnected");
    }
    int dir = openat(book->root, CC_CONTROL, CC_DIR_FLAGS);
    if (book->control < 0 && dir < 0 && errno == ENOENT) {
        return 0;
    }
    int fd = dir < 0 ? -1 : openat(dir, CC_LEDGER, CC_READ_FLAGS);
    struct stat s;
    bool valid = fd >= 0 && cc_same_object(book->control, dir) && cc_same_object(book->db, fd) &&
                 !fstat(fd, &s) && s.st_nlink == 1 && (uint64_t)s.st_size == book->end &&
                 cc_unchanged(&book->publication, &s);
    if (dir >= 0) {
        close(dir);
    }
    if (fd >= 0) {
        close(fd);
    }
    return valid ? 0 : cc_fail(err, "Archive replaced, changed or disconnected");
}

/* Identical ledger bytes and an archive UUID travel with a copied archive.
 * A pending confirmation is local to this mounted root and this publication.
 * Only the opaque review token leaves the process. */
int cc_book_review(const struct cc_book *book, uint8_t digest[32], struct cc_error *err)
{
    struct stat root, control;
    if (cc_book_check(book, err) || fstat(book->root, &root) || fstat(book->control, &control))
        return cc_fail(err, "Cannot identify the mounted archive");
    const struct stat *db = &book->publication;
#ifdef __APPLE__
    struct timespec changed = db->st_ctimespec;
#else
    struct timespec changed = db->st_ctim;
#endif
    uint64_t ids[] = {root.st_dev, root.st_ino, control.st_dev, control.st_ino,
                      db->st_dev, db->st_ino, changed.tv_sec, changed.tv_nsec};
    uint8_t parts[2][32];
    memcpy(parts[0], book->digest, 32);
    if (cc_sha256(ids, sizeof(ids), parts[1]) || cc_sha256(parts, sizeof(parts), digest))
        return cc_fail(err, "Cannot bind the review to this archive");
    return 0;
}

int cc_book_open(struct cc_book *book, const char *target, bool exclusive, struct cc_error *err)
{
    *book = (struct cc_book){.path = target, .root = -1, .control = -1, .db = -1};
    if (!target || (book->root = open(target, CC_DIR_FLAGS)) < 0 ||
        flock(book->root, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
        return cc_fail(err, "Destination is busy, inaccessible or not a directory");
    }
    book->block = malloc(OVERHEAD + PAYLOAD);
    if (!book->block) {
        return cc_fail(err, "Insufficient memory for archive buffer");
    }
    book->control = openat(book->root, CC_CONTROL, CC_DIR_FLAGS);
    if (book->control < 0 && errno == ENOENT) {
        return 0;
    }
    int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | (exclusive ? O_RDWR : O_RDONLY);
    if (book->control < 0 || (book->db = openat(book->control, CC_LEDGER, flags)) < 0) {
        return cc_fail(err, "Unknown or inaccessible destination control directory");
    }
    return load(book, err);
}

/* A detached copy is admissible only as ledger evidence. Do not set root or
 * control descriptors, so it cannot become a publication or audit target. */
int cc_book_snapshot(struct cc_book *book, const char *target, struct cc_error *err)
{
    struct stat s;
    *book = (struct cc_book){.path = target, .root = -1, .control = -1, .db = -1};
    if (!target || lstat(target, &s))
        return cc_fail(err, "Cannot locate archive root or detached ledger");
    if (S_ISDIR(s.st_mode)) {
        if (cc_book_open(book, target, false, err))
            return -1;
        return book->db < 0 ? cc_fail(err, "No archive in this directory") : 0;
    }
    if (!S_ISREG(s.st_mode) || (book->db = open(target, CC_READ_FLAGS)) < 0 ||
        flock(book->db, LOCK_SH | LOCK_NB))
        return cc_fail(err, "Detached archive ledger is busy or inaccessible");
    book->block = malloc(OVERHEAD + PAYLOAD);
    if (!book->block)
        return cc_fail(err, "Insufficient memory for archive buffer");
    if (load(book, err))
        return -1;
    return cc_snapshot_check(book, err);
}

int cc_snapshot_check(const struct cc_book *book, struct cc_error *err)
{
    if (book->root >= 0)
        return cc_book_check(book, err);
    struct stat s;
    if (lstat(book->path, &s) || !S_ISREG(s.st_mode) || !cc_unchanged(&s, &book->publication))
        return cc_fail(err, "Detached ledger replaced or changed during comparison");
    return 0;
}

int cc_book_create(struct cc_book *book, struct cc_error *err)
{
    if (cc_book_check(book, err)) {
        return -1;
    }
    if (book->db >= 0) {
        return 0;
    }
    if (cc_uuid(book->uuid, err)) {
        return -1;
    }
    book->end = HEADER;
    int flags = O_CLOEXEC | O_NOFOLLOW | O_RDWR | O_EXCL | O_CREAT;
    if (mkdirat(book->root, CC_CONTROL, 0700) ||
        (book->control = openat(book->root, CC_CONTROL, CC_DIR_FLAGS)) < 0 ||
        (book->db = openat(book->control, CC_LEDGER, flags, 0600)) < 0 || save_root(book, 0) ||
        save_root(book, 1) || cc_sync(book->db) || cc_sync(book->control) || cc_sync(book->root) ||
        fstat(book->db, &book->publication)) {
        return cc_fail(err, "Cannot create and synchronize the destination archive");
    }
    return cc_book_check(book, err);
}

void cc_book_close(struct cc_book *book)
{
    if (book->root >= 0) {
        close(book->root);
    }
    if (book->control >= 0) {
        close(book->control);
    }
    if (book->db >= 0) {
        close(book->db);
    }
    cc_release_ledger(book);
}

static void encode_event(struct stream *b, const struct cc_event *event)
{
    number(b, event->when, 8);
    string(b, event->from);
    string(b, event->to);
}

/* Publish maintenance on an independent synchronized ledger image. An
 * interrupted copy must leave the previous committed file readable. */
int cc_publish_event(struct cc_book *book, struct cc_error *err)
{
    struct cc_event *event = book->last_event;
    char name[37];
    if (!event || event->end || cc_uuid(name, err) || cc_book_check(book, err)) {
        return cc_fail(err, "Archive changed before publication");
    }
    struct stream out = {.offset = book->end, .kind = CC_MAPPING};
    encode_event(&out, event);
    if (out.bad || !cc_ledger_fits(out.remaining, INT64_MAX - book->end)) {
        return cc_fail(err, "Archive mapping is too large");
    }
    struct cc_book stage = *book;
    stage.db = openat(book->control, name, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (stage.db < 0) {
        return cc_fail(err, "Cannot stage an updated ledger");
    }
    int rc = -1;
    uint64_t copied = 0;
#if defined(__linux__) && defined(FICLONE)
    /* The original publication stays immutable until the final rename.
     * Sharing its extents makes a single mapping change proportional to
     * the new record on filesystems supporting copy-on-write. */
    if (!ioctl(stage.db, FICLONE, book->db))
        copied = book->end;
#endif
    for (uint64_t pos = copied; pos < book->end;) {
        size_t n = book->end - pos > PAYLOAD ? PAYLOAD : (size_t)(book->end - pos);
        if (cc_cancelled || io_at(book->db, book->block, n, pos, false) ||
            io_at(stage.db, book->block, n, pos, true)) {
            goto done;
        }
        pos += n;
    }
    out.book = &stage;
    memcpy(out.chain, book->digest, CHECK);
    encode_event(&out, event);
    if (out.bad || out.pos != out.remaining || (out.pos && write_block(&out))) {
        goto done;
    }
    stage.end = out.offset;
    ++stage.sequence;
    memcpy(stage.previous_digest, book->digest, CHECK);
    memcpy(stage.digest, out.chain, CHECK);
    if (save_root(&stage, stage.sequence & 1) || cc_sync(stage.db) || cc_cancelled ||
        cc_book_check(book, err)) {
        goto done;
    }
    int pinned = openat(book->control, name, CC_READ_FLAGS);
    bool same = pinned >= 0 && cc_same_object(pinned, stage.db);
    if (pinned >= 0) {
        close(pinned);
    }
    if (!same || renameat(book->control, name, book->control, CC_LEDGER)) {
        goto done;
    }
    *name = 0;
    if (!cc_sync(book->control) && !fstat(stage.db, &stage.publication) &&
        !cc_book_check(&stage, err)) {
        event->end = stage.end;
        close(book->db);
        *book = stage;
        stage.db = -1;
        rc = 0;
    }
done:
    if (*name) {
        unlinkat(book->control, name, 0);
    }
    if (stage.db >= 0) {
        close(stage.db);
    }
    return rc ? cc_fail(err, "Archive update incomplete. Reopen and inspect the archive") : 0;
}

#endif

static void encode_operation(struct cc_book *book, struct stream *b, size_t seen)
{
    if (b->kind == CC_MAPPING) {
        const struct cc_event *event = book->last_event;
        number(b, event->when, 8);
        string(b, event->from);
        string(b, event->to);
        return;
    }
    const struct cc_operation *op = book->ops + b->id;
    if (b->kind == CC_INTENT) {
        encode(book, b, &op->item, seen);
    } else if (b->kind == CC_READY) {
        number(b, op->supplier, 4);
        string(b, op->stage);
    } else {
        number(b, op->completed, 8);
    }
}

static int commit(struct cc_book *book, unsigned kind, size_t id, struct cc_error *err)
{
    struct stream b = {.offset = book->end, .kind = kind, .id = id};
    size_t seen = book->nsources;
    encode_operation(book, &b, seen);
    if (b.bad || !cc_ledger_fits(b.remaining, INT64_MAX - book->end)) {
        return cc_fail(err, "Invalid archive fields or insufficient resources");
    }
    if (cc_book_check(book, err)) {
        return -1;
    }
    /* Once writing starts, finish this operation even on cancellation. Never
     * publish an intermediate block as a complete ledger revision. */
    b.book = book;
    memcpy(b.chain, book->digest, CHECK);
    encode_operation(book, &b, seen);
    if (b.bad || b.pos != b.remaining || (b.pos && write_block(&b)) || cc_sync(book->db)) {
        return cc_fail(err, "Archive operation not synchronized. Review required");
    }
    book->sequence++;
    book->end = b.offset;
    memcpy(book->previous_digest, book->digest, CHECK);
    memcpy(book->digest, b.chain, CHECK);
    bool failed = save_root(book, book->sequence & 1) || cc_sync(book->db);
#ifndef _WIN32
    failed = failed || fstat(book->db, &book->publication);
#endif
    if (failed) {
        return cc_fail(err, "Archive commit uncertain. Reopen and verify before resuming");
    }
    if (kind == CC_MAPPING)
        book->last_event->end = book->end;
    else
        book->ops[id].state = kind;
    return 0;
}

#ifdef _WIN32
int cc_windows_mapping(struct cc_book *book, struct cc_error *err)
{
    if (!book->last_event || book->last_event->end)
        return cc_fail(err, "No pending path correction");
    return commit(book, CC_MAPPING, 0, err);
}
#endif

int cc_intent(struct cc_book *book, const struct cc_placement *p, size_t *id, struct cc_error *err)
{
    *id = book->count;
    struct cc_operation *op = cc_valid_placement(p) ? cc_ledger_operation(book) : NULL;
    if (!op) {
        return cc_fail(err, "Invalid placement or insufficient memory");
    }
    /* The plan stays alive until the writer closes. Do not duplicate its
     * potentially millions of aliases in the same process. */
    op->item = *p;
    op->borrowed = true;
    return commit(book, CC_INTENT, *id, err);
}

int cc_ready(struct cc_book *book, size_t id, uint32_t donor, const char *stage,
             struct cc_error *err)
{
    if (id >= book->count || book->ops[id].state != CC_INTENT ||
        !cc_ledger_stage(&book->ops[id], donor, stage)) {
        return cc_fail(err, "Invalid archive donor or operation state");
    }
    book->ops[id].supplier = donor;
    strcpy(book->ops[id].stage, stage);
    return commit(book, CC_READY, id, err);
}

int cc_complete(struct cc_book *book, size_t id, struct cc_error *err)
{
    uint64_t now = (uint64_t)time(NULL);
    if (id >= book->count || book->ops[id].state != CC_READY || !now || now > INT64_MAX) {
        return cc_fail(err, "Invalid archive completion or operation state");
    }
    book->ops[id].completed = now;
    return commit(book, CC_COMPLETE, id, err);
}
