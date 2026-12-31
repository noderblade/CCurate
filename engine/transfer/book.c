#include "internal.h"

#ifndef _WIN32
#include <sys/file.h>
#include <time.h>

/* Two 128-byte root slots. Each frame has LE32 size, LE32 kind, LE64
 * operation number, previous SHA-256, payload and a trailing SHA-256.
 * The root commits both the chain head and the exact durable byte count. */
#define SLOT 128
#define HEADER (2 * SLOT)
#define MAX_FRAME (256u << 20)
#define FIXED 48
#define CHECK 32

struct buffer {
    uint8_t *bytes;
    size_t pos, cap;
    bool bad;
};

static void put(uint8_t *p, uint64_t value, unsigned n)
{
    while (n--) {
        *p++ = value & 255;
        value >>= 8;
    }
}

static uint64_t get(const uint8_t *p, unsigned n)
{
    uint64_t v = 0;
    while (n) {
        v = (v << 8) | p[--n];
    }
    return v;
}

static void append(struct buffer *b, const void *p, size_t n)
{
    if (b->bad || n > MAX_FRAME - b->pos || (!p && n)) {
        b->bad = true;
        return;
    }
    if (!n) {
        return;
    }
    if (b->pos + n > b->cap) {
        size_t cap = b->pos + n;
        cap = cap < MAX_FRAME / 2 ? cap * 2 : MAX_FRAME;
        void *tmp = realloc(b->bytes, cap);
        if (!tmp) {
            b->bad = true;
            return;
        }
        b->bytes = tmp;
        b->cap = cap;
    }
    memcpy(b->bytes + b->pos, p, n);
    b->pos += n;
}

static void number(struct buffer *b, uint64_t v, unsigned n)
{
    uint8_t bytes[8];
    put(bytes, v, n);
    append(b, bytes, n);
}

static void string(struct buffer *b, const char *s)
{
    size_t n = strlen(s);
    number(b, n, 4);
    append(b, s, n);
}

static const uint8_t *take(struct buffer *b, size_t n)
{
    if (b->bad || n > b->cap - b->pos) {
        b->bad = true;
        return NULL;
    }
    b->pos += n;
    return b->bytes + b->pos - n;
}

static uint64_t value(struct buffer *b, unsigned n)
{
    const uint8_t *p = take(b, n);
    return p ? get(p, n) : 0;
}

static char *text(struct buffer *b)
{
    size_t n = value(b, 4);
    const uint8_t *p = take(b, n);
    if (!p || memchr(p, 0, n)) {
        b->bad = true;
        return NULL;
    }
    char *s = strndup((const char *)p, n);
    if (!s) {
        b->bad = true;
    }
    return s;
}

static bool uuid_ok(const char *id)
{
    for (unsigned i = 0; i < 36; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != '-') {
                return false;
            }
        } else if (!id[i] || !strchr("0123456789abcdefABCDEF", id[i])) {
            return false;
        }
    }
    return !id[36];
}

bool cc_valid_placement(const struct cc_placement *p)
{
    if (!p || !p->origins || !p->count || p->count > UINT32_MAX || !cc_safe_dest(p->dest)) {
        return false;
    }
    const struct cc_entry *first = &p->origins->entry;
    if (first->kind != CC_FILE && first->kind != CC_DIR) {
        return false;
    }
    for (size_t i = 0; i < p->count; i++) {
        const struct cc_origin *o = &p->origins[i];
        const struct cc_entry *e = &o->entry;
        if (!uuid_ok(o->uuid) || !o->root || !*o->root || !o->label || !e->path ||
            !cc_valid_path(e->path) || !cc_metadata_valid(e) || e->kind != first->kind ||
            (e->kind == CC_FILE && (!e->verified || cc_key_cmp(&first->key, &e->key)))) {
            return false;
        }
    }
    return true;
}

bool cc_same_approval(const struct cc_placement *a, const struct cc_placement *b)
{
    if (strcmp(a->dest, b->dest) || a->count != b->count) {
        return false;
    }
    for (size_t i = 0; i < a->count; i++) {
        const struct cc_origin *x = a->origins + i, *y = b->origins + i;
        const struct cc_entry *u = &x->entry, *v = &y->entry;
        if (strcmp(x->uuid, y->uuid) || x->eligible != y->eligible || strcmp(u->path, v->path) ||
            u->kind != v->kind || cc_key_cmp(&u->key, &v->key) || u->mode != v->mode ||
            u->mtime_ns != v->mtime_ns || u->uid != v->uid || u->gid != v->gid ||
            u->metadata_size != v->metadata_size ||
            (u->metadata_size && memcmp(u->metadata, v->metadata, u->metadata_size))) {
            return false;
        }
    }
    return true;
}

static struct cc_book_source *source(struct cc_book *book, const char *id, char *label, char *root)
{
    if (book->nsources >= UINT32_MAX || !uuid_ok(id) || !label || !root || !*root) {
        return NULL;
    }
    struct cc_book_source *s = realloc(book->sources, sizeof(*s) * (book->nsources + 1));
    if (!s) {
        return NULL;
    }
    book->sources = s;
    s += book->nsources++;
    memcpy(s->uuid, id, 37);
    s->label = label;
    s->root = root;
    return s;
}

/* Source identity and its display strings are interned once. All subsequent
 * occurrences use a checked, short, one-based local reference. */
static void encode(struct cc_book *book, struct buffer *b, const struct cc_placement *p)
{
    string(b, p->dest);
    number(b, p->count, 4);
    const struct cc_entry *first = &p->origins->entry;
    number(b, first->kind, 1);
    number(b, first->key.size, 8);
    append(b, first->key.sha512, 64);
    size_t old = book->nsources;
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
            if (!source(book, o->uuid, o->label, o->root)) {
                b->bad = true;
                break;
            }
            append(b, o->uuid, 36);
            string(b, o->label);
            string(b, o->root);
        }
        string(b, e->path);
        number(b, o->eligible | (e->verified << 1), 1);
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
    /* New entries borrowed the input strings only during encoding. */
    book->nsources = old;
}

static int decode(struct cc_book *book, struct buffer *b, struct cc_placement *p)
{
    p->dest = text(b);
    size_t count = value(b, 4);
    enum cc_kind kind = value(b, 1);
    struct cc_key key = {0};
    key.size = value(b, 8);
    const uint8_t *digest = take(b, 64);
    if (!digest || !count || count > (b->cap - b->pos) / 57) {
        return -1;
    }
    memcpy(key.sha512, digest, 64);
    p->origins = calloc(count, sizeof(*p->origins));
    if (!p->origins) {
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        struct cc_origin *o = &p->origins[p->count++];
        struct cc_entry *e = &o->entry;
        size_t k = value(b, 4);
        if (!k || k > book->nsources + 1) {
            return -1;
        }
        if (k > book->nsources) {
            char id[37] = {0};
            const uint8_t *raw = take(b, 36);
            if (!raw) {
                return -1;
            }
            memcpy(id, raw, 36);
            char *label = text(b);
            char *root = text(b);
            if (!source(book, id, label, root)) {
                free(label);
                free(root);
                return -1;
            }
        }
        struct cc_book_source *s = &book->sources[k - 1];
        memcpy(o->uuid, s->uuid, 37);
        o->label = s->label;
        o->root = s->root;
        e->path = text(b);
        unsigned flags = value(b, 1);
        if (flags > 3) {
            return -1;
        }
        o->eligible = flags & 1;
        e->verified = flags & 2;
        e->kind = kind;
        e->key = key;
        e->mode = value(b, 4);
        e->uid = value(b, 4);
        e->gid = value(b, 4);
        e->mtime_ns = (int64_t)value(b, 8);
        e->atime_ns = (int64_t)value(b, 8);
        e->ctime_ns = (int64_t)value(b, 8);
        e->btime_ns = (int64_t)value(b, 8);
        size_t n = value(b, 4);
        const uint8_t *data = take(b, n);
        if (!data) {
            return -1;
        }
        if (n) {
            e->metadata = malloc(n);
            if (!e->metadata) {
                return -1;
            }
            e->metadata_size = n;
            memcpy(e->metadata, data, n);
        }
    }
    return cc_valid_placement(p) ? 0 : -1;
}

static int replay(struct cc_book *book, struct buffer *b, unsigned kind, uint64_t id)
{
    if (kind == CC_INTENT) {
        if (id != book->count) {
            return -1;
        }
        if (book->count == book->cap) {
            size_t cap = book->cap ? 2 * book->cap : 16;
            if (cap <= book->cap || cap > SIZE_MAX / sizeof(*book->ops)) {
                return -1;
            }
            void *tmp = realloc(book->ops, cap * sizeof(*book->ops));
            if (!tmp) {
                return -1;
            }
            book->ops = tmp;
            book->cap = cap;
        }
        struct cc_operation *op = book->ops + book->count++;
        memset(op, 0, sizeof(*op));
        if (decode(book, b, &op->item)) {
            return -1;
        }
    } else if (id >= book->count) {
        return -1;
    }
    struct cc_operation *op = &book->ops[id];
    if (kind == CC_READY && op->state == CC_INTENT) {
        op->supplier = value(b, 4);
        char *stage = text(b);
        bool valid = stage && (!*stage ? !op->supplier
                                       : (strlen(stage) == 36 && uuid_ok(stage) && op->supplier &&
                                          op->supplier <= op->item.count &&
                                          op->item.origins[op->supplier - 1].eligible &&
                                          op->item.origins->entry.kind == CC_FILE));
        if (!valid) {
            free(stage);
            return -1;
        }
        strcpy(op->stage, stage);
        free(stage);
    } else if (kind == CC_COMPLETE && op->state == CC_READY) {
        op->completed = value(b, 8);
        if (!op->completed || op->completed > INT64_MAX) {
            return -1;
        }
    } else if (kind != CC_INTENT) {
        return -1;
    }
    op->state = kind;
    return (b->bad || b->pos != b->cap) ? -1 : 0;
}

static int io_at(int fd, uint8_t *p, size_t len, uint64_t off, bool writing)
{
    if (off > INT64_MAX || len > INT64_MAX - off) {
        return -1;
    }
    while (len) {
        ssize_t n = writing ? pwrite(fd, p, len, (off_t)off) : pread(fd, p, len, (off_t)off);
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

static int save_root(struct cc_book *book, unsigned slot)
{
    uint8_t data[SLOT] = {0};
    memcpy(data, "CCARCH01", 8);
    put(data + 8, book->sequence, 8);
    put(data + 16, book->end, 8);
    memcpy(data + 24, book->digest, CHECK);
    memcpy(data + 56, book->uuid, 36);
    if (cc_sha256(data, SLOT - CHECK, data + SLOT - CHECK)) {
        return -1;
    }
    return io_at(book->db, data, SLOT, slot * SLOT, true);
}

static int load(struct cc_book *book, struct cc_error *err)
{
    uint8_t header[HEADER], hash[CHECK], chain[CHECK] = {0};
    uint64_t seq[2], end[2];
    struct stat s;
    if (fstat(book->db, &s) || !S_ISREG(s.st_mode) || s.st_nlink != 1 ||
        io_at(book->db, header, HEADER, 0, false)) {
        return cc_fail(err, "Unreadable archive database header");
    }
    memcpy(book->uuid, header + 56, 36);
    if (!uuid_ok(book->uuid) || memcmp(book->uuid, header + SLOT + 56, 36)) {
        return cc_fail(err, "Invalid archive identity");
    }
    for (unsigned i = 0; i < 2; i++) {
        uint8_t *slot = header + i * SLOT;
        seq[i] = get(slot + 8, 8);
        end[i] = get(slot + 16, 8);
        if (memcmp(slot, "CCARCH01", 8) || cc_sha256(slot, SLOT - CHECK, hash) ||
            memcmp(hash, slot + SLOT - CHECK, CHECK) || end[i] < HEADER ||
            end[i] > (uint64_t)s.st_size || (seq[i] && (seq[i] & 1) != i) ||
            (!seq[i] && (end[i] != HEADER || memcmp(chain, slot + 24, CHECK)))) {
            return cc_fail(err, "Damaged archive root slot %u", i);
        }
    }
    unsigned latest = seq[1] > seq[0];
    if ((seq[latest] && seq[latest] - seq[!latest] != 1) || end[latest] != (uint64_t)s.st_size) {
        return cc_fail(err, "Inconsistent archive length or interrupted commit. Review required");
    }
    uint64_t pos = HEADER;
    for (uint64_t i = 1; i <= seq[latest]; i++) {
        uint8_t frame[FIXED];
        if (cc_cancelled || io_at(book->db, frame, FIXED, pos, false)) {
            return cc_fail(err, "Archive read interrupted at byte %" PRIu64, pos);
        }
        size_t len = get(frame, 4);
        unsigned kind = get(frame + 4, 4);
        uint64_t id = get(frame + 8, 8);
        if (len < FIXED + CHECK || len > MAX_FRAME || len > end[latest] - pos ||
            memcmp(chain, frame + 16, CHECK)) {
            return cc_fail(err, "Invalid archive frame at byte %" PRIu64, pos);
        }
        struct buffer b = {.pos = FIXED, .cap = len - CHECK, .bytes = malloc(len)};
        if (!b.bytes || io_at(book->db, b.bytes, len, pos, false) ||
            memcmp(frame, b.bytes, FIXED) || cc_sha256(b.bytes, b.cap, chain) ||
            memcmp(chain, b.bytes + b.cap, CHECK) || replay(book, &b, kind, id)) {
            free(b.bytes);
            return cc_fail(err, "Invalid archive operation at byte %" PRIu64, pos);
        }
        free(b.bytes);
        pos += len;
        if (i == seq[i & 1] &&
            (pos != end[i & 1] || memcmp(chain, header + (i & 1) * SLOT + 24, CHECK))) {
            return cc_fail(err, "Invalid archive revision %" PRIu64, i);
        }
    }
    book->publication = s;
    book->sequence = seq[latest];
    book->end = pos;
    memcpy(book->digest, chain, CHECK);
    const struct cc_placement **list = calloc(book->count + 1, sizeof(*list));
    if (!list) {
        return cc_fail(err, "Insufficient memory for archive validation");
    }
    for (size_t i = 0; i < book->count; i++) {
        list[i] = &book->ops[i].item;
    }
    int rc = cc_check_unique(list, book->count, err);
    free(list);
    struct stat after;
    if (!rc && (fstat(book->db, &after) || !cc_unchanged(&s, &after))) {
        return cc_fail(err, "Archive changed during validation");
    }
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

int cc_book_open(struct cc_book *book, const char *target, bool exclusive, struct cc_error *err)
{
    *book = (struct cc_book){.path = target, .root = -1, .control = -1, .db = -1};
    if (!target || (book->root = open(target, CC_DIR_FLAGS)) < 0 ||
        flock(book->root, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
        return cc_fail(err, "Destination is busy, inaccessible or not a directory");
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
    for (size_t i = 0; i < book->count; i++) {
        struct cc_placement *p = &book->ops[i].item;
        for (size_t j = 0; j < p->count; j++) {
            cc_entry_clear(&p->origins[j].entry);
        }
        free(p->origins);
        free(p->dest);
    }
    for (size_t i = 0; i < book->nsources; i++) {
        free(book->sources[i].label);
        free(book->sources[i].root);
    }
    free(book->sources);
    free(book->ops);
}

static int commit(struct cc_book *book, unsigned kind, size_t id, struct buffer *b,
                  struct cc_error *err)
{
    int rc = -1;
    uint8_t hash[CHECK];
    if (b->bad || b->pos > MAX_FRAME - CHECK) {
        cc_fail(err, "Archive operation exceeds available resources");
        goto done;
    }
    put(b->bytes, b->pos + CHECK, 4);
    put(b->bytes + 4, kind, 4);
    put(b->bytes + 8, id, 8);
    memcpy(b->bytes + 16, book->digest, CHECK);
    if (cc_sha256(b->bytes, b->pos, hash)) {
        cc_fail(err, "Archive checksum unavailable");
        goto done;
    }
    b->cap = b->pos;
    b->pos = FIXED;
    if (replay(book, b, kind, id)) {
        cc_fail(err, "Invalid operation or insufficient memory");
        goto done;
    }
    if (cc_book_check(book, err)) {
        goto done;
    }
    if (io_at(book->db, b->bytes, b->pos, book->end, true) ||
        io_at(book->db, hash, CHECK, book->end + b->pos, true) || cc_sync(book->db)) {
        cc_fail(err, "Archive frame not synchronized. Review required");
        goto done;
    }
    book->sequence++;
    book->end += b->pos + CHECK;
    memcpy(book->digest, hash, CHECK);
    if (save_root(book, book->sequence & 1) || cc_sync(book->db) ||
        fstat(book->db, &book->publication)) {
        cc_fail(err, "Archive commit uncertain. Reopen and verify before resuming");
        goto done;
    }
    rc = 0;
done:
    free(b->bytes);
    return rc;
}

int cc_intent(struct cc_book *book, const struct cc_placement *p, size_t *id, struct cc_error *err)
{
    struct buffer b = {.pos = FIXED};
    *id = book->count;
    encode(book, &b, p);
    return commit(book, CC_INTENT, *id, &b, err);
}

int cc_ready(struct cc_book *book, size_t id, uint32_t donor, const char *stage,
             struct cc_error *err)
{
    struct buffer b = {.pos = FIXED};
    number(&b, donor, 4);
    string(&b, stage);
    return commit(book, CC_READY, id, &b, err);
}

int cc_complete(struct cc_book *book, size_t id, struct cc_error *err)
{
    struct buffer b = {.pos = FIXED};
    number(&b, (uint64_t)time(NULL), 8);
    return commit(book, CC_COMPLETE, id, &b, err);
}
#endif
