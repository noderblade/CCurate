#include "ccurate/embedded.h"
#include "internal.h"

#ifndef _WIN32
#include <sys/file.h>
#include <time.h>

/* CCARCH02. One root revision per logical operation, including when its
 * payload spans blocks. Each block contains LE64 remaining payload (including
 * this block), LE32 kind, LE64 operation number, previous SHA-256, up to 64 KiB
 * of payload and a trailing SHA-256. Only the final block can be short. */
#define SLOT 128
#define HEADER (2 * SLOT)
#define PAYLOAD (64u << 10)
#define FIXED 52
#define CHECK 32
#define OVERHEAD (FIXED + CHECK)

struct stream {
    struct cc_book *book;
    /* Remaining counts unconsumed bytes on read, unflushed bytes on write. */
    uint64_t offset, remaining, id;
    unsigned kind;
    uint8_t chain[CHECK];
    size_t pos, size;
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

/* Bound the entire chain before allocating from any recorded length.
 * Express ceil(n / PAYLOAD) without overflowing either sum or product. */
static bool fits(uint64_t n, uint64_t available)
{
    return n && n <= available && (n - 1) / PAYLOAD < (available - n) / OVERHEAD;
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

static int read_block(struct stream *b, bool first)
{
    uint8_t *block = b->book->block;
    uint64_t available = b->book->end - b->offset;
    if (cc_cancelled || available < OVERHEAD ||
        io_at(b->book->db, block, FIXED, b->offset, false)) {
        return -1;
    }
    uint64_t remaining = get(block, 8);
    unsigned kind = get(block + 8, 4);
    uint64_t id = get(block + 12, 8);
    if (!fits(remaining, available) || memcmp(block + 20, b->chain, CHECK) ||
        (!first && (b->remaining != remaining || b->kind != kind || b->id != id))) {
        return -1;
    }
    size_t n = remaining < PAYLOAD ? (size_t)remaining : PAYLOAD;
    if (io_at(b->book->db, block + FIXED, n + CHECK, b->offset + FIXED, false) ||
        cc_sha256(block, FIXED + n, b->chain) || memcmp(b->chain, block + FIXED + n, CHECK)) {
        return -1;
    }
    b->id = id;
    b->kind = kind;
    b->remaining = remaining;
    b->offset += OVERHEAD + n;
    b->size = n;
    b->pos = 0;
    return 0;
}

static bool take(struct stream *b, void *data, size_t n)
{
    uint8_t *p = data;
    if (b->bad || n > b->remaining) {
        b->bad = true;
        return false;
    }
    while (n) {
        if (b->pos == b->size && read_block(b, false)) {
            b->bad = true;
            return false;
        }
        size_t part = n < b->size - b->pos ? n : b->size - b->pos;
        memcpy(p, b->book->block + FIXED + b->pos, part);
        b->pos += part;
        b->remaining -= part;
        p += part;
        n -= part;
    }
    return true;
}

static uint64_t value(struct stream *b, unsigned n)
{
    uint8_t bytes[8];
    return take(b, bytes, n) ? get(bytes, n) : 0;
}

static char *text(struct stream *b)
{
    size_t n = value(b, 4);
    if (b->bad || n == SIZE_MAX || n > b->remaining) {
        b->bad = true;
        return NULL;
    }
    char *s = malloc(n + 1);
    if (!s || !take(b, s, n) || memchr(s, 0, n)) {
        free(s);
        b->bad = true;
        return NULL;
    }
    s[n] = 0;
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
    if (!p || !p->origins || p->count > UINT32_MAX || !cc_safe_dest(p->dest)) {
        return false;
    }
    const struct cc_entry *first = &p->origins->entry;
    if (!p->count) {
        struct cc_origin policy;
        struct cc_placement expected = {.dest = p->dest, .origins = &policy};
        cc_new_folder_policy(&expected);
        return first->path && !p->origins->eligible && cc_same_record(first, &policy.entry);
    }
    if (first->kind != CC_FILE && first->kind != CC_DIR) {
        return false;
    }
    for (size_t i = 0; i < p->count; i++) {
        const struct cc_origin *o = &p->origins[i];
        const struct cc_entry *e = &o->entry;
        if (!uuid_ok(o->uuid) || !o->root || !*o->root || !o->label || !e->path ||
            !cc_valid_path(e->path) || e->metadata_size > UINT32_MAX || !cc_metadata_valid(e) ||
            (e->meta_flags & ~CC_META_SAVED) || e->kind != first->kind ||
            (e->kind == CC_FILE && (!e->verified || cc_key_cmp(&first->key, &e->key)))) {
            return false;
        }
    }
    return true;
}

bool cc_same_record(const struct cc_entry *a, const struct cc_entry *b)
{
    return !strcmp(a->path, b->path) && a->kind == b->kind && a->verified == b->verified &&
           !cc_key_cmp(&a->key, &b->key) && a->mode == b->mode && a->uid == b->uid &&
           a->gid == b->gid && a->mtime_ns == b->mtime_ns && a->atime_ns == b->atime_ns &&
           a->ctime_ns == b->ctime_ns && a->btime_ns == b->btime_ns &&
           a->meta_flags == b->meta_flags && a->metadata_size == b->metadata_size &&
           (!a->metadata_size || !memcmp(a->metadata, b->metadata, a->metadata_size));
}

bool cc_same_approval(const struct cc_placement *a, const struct cc_placement *b)
{
    if (strcmp(a->dest, b->dest) || a->count != b->count) {
        return false;
    }
    for (size_t i = 0; i < a->count; i++) {
        const struct cc_origin *x = a->origins + i, *y = b->origins + i;
        if (strcmp(x->uuid, y->uuid) || x->eligible != y->eligible || strcmp(x->root, y->root) ||
            strcmp(x->label, y->label) || !cc_same_record(&x->entry, &y->entry)) {
            return false;
        }
    }
    return true;
}

static struct cc_book_source *source(struct cc_book *book, const char *id, char *label, char *root)
{
    if (book->nsources >= UINT32_MAX || book->nsources >= SIZE_MAX / sizeof(*book->sources) ||
        !uuid_ok(id) || !label || !root || !*root) {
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
    s->borrowed = false;
    return s;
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
            struct cc_book_source *s = b->book ? NULL : source(book, o->uuid, o->label, o->root);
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
            if (b.bad || !fits(b.remaining, UINT64_MAX - bytes)) {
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

static int decode(struct cc_book *book, struct stream *b, struct cc_placement *p)
{
    p->dest = text(b);
    size_t count = value(b, 4);
    enum cc_kind kind = value(b, 1);
    struct cc_key key = {0};
    key.size = value(b, 8);
    if (!take(b, key.sha512, 64) || count > b->remaining / 57) {
        return -1;
    }
    if (!count) {
        const struct cc_key empty = {0};
        if (!p->dest || kind != CC_DIR || cc_key_cmp(&key, &empty) ||
            !(p->origins = calloc(1, sizeof(*p->origins)))) {
            return -1;
        }
        cc_new_folder_policy(p);
        return cc_valid_placement(p) ? 0 : -1;
    }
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
            if (!take(b, id, 36)) {
                return -1;
            }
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
        if ((flags >> 2) & ~CC_META_SAVED) {
            return -1;
        }
        o->eligible = flags & 1;
        e->verified = flags & 2;
        e->meta_flags = flags >> 2;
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
        if (b->bad || n > b->remaining) {
            return -1;
        }
        if (n) {
            e->metadata = malloc(n);
            if (!e->metadata || !take(b, e->metadata, n)) {
                return -1;
            }
            e->metadata_size = n;
        }
    }
    return cc_valid_placement(p) ? 0 : -1;
}

static struct cc_operation *new_operation(struct cc_book *book)
{
    if (book->count == book->cap) {
        size_t cap = book->cap ? 2 * book->cap : 16;
        if (cap <= book->cap || cap > SIZE_MAX / sizeof(*book->ops)) {
            return NULL;
        }
        void *tmp = realloc(book->ops, cap * sizeof(*book->ops));
        if (!tmp) {
            return NULL;
        }
        book->ops = tmp;
        book->cap = cap;
    }
    struct cc_operation *op = book->ops + book->count++;
    memset(op, 0, sizeof(*op));
    op->serial = book->next_serial++;
    return op;
}

static bool valid_stage(const struct cc_operation *op, uint32_t supplier, const char *stage)
{
    /* A pending directory carries a private ownership token rather than
     * a staging filename. An empty token permits reuse of a matching entry. */
    if (op->item.origins->entry.kind == CC_DIR)
        return !supplier && stage && (!*stage || (strlen(stage) == 36 && uuid_ok(stage)));
    return stage &&
           (!*stage ? !supplier
                    : (strlen(stage) == 36 && uuid_ok(stage) && supplier &&
                       supplier <= op->item.count && op->item.origins[supplier - 1].eligible &&
                       op->item.origins->entry.kind == CC_FILE));
}

static bool beneath(const char *parent, const char *path)
{
    size_t n = strlen(parent);
    return !strncmp(parent, path, n) && (path[n] == '/' || !path[n]);
}

/* A mapping event changes the current destination only. Transfer facts and
 * the first executed path remain immutable, including after a later recopy.
 * Stream indices refer to the active array at that point in the history. */
int cc_map_event(struct cc_book *book, const char *from, const char *to, uint64_t when,
                 struct cc_error *err)
{
    if (!from || !to || !cc_safe_dest(from) || !when || when > INT64_MAX ||
        (*to && (!cc_safe_dest(to) || beneath(from, to) || beneath(to, from)))) {
        return cc_fail(err, "Invalid archive mapping");
    }
    struct cc_event *event = calloc(1, sizeof(*event));
    if (!event) {
        return cc_fail(err, "Cannot allocate archive history");
    }
    if (book->last_event) {
        book->last_event->next = event;
    } else {
        book->events = event;
    }
    book->last_event = event;
    event->when = when;
    event->from = strdup(from);
    event->to = strdup(to);
    if (!event->from || !event->to) {
        return cc_fail(err, "Cannot retain archive history");
    }
    size_t matches = 0, length = strlen(from);
    for (size_t i = 0; i < book->count; ++i) {
        struct cc_operation *op = book->ops + i;
        char *old = op->item.dest;
        if (!beneath(from, old)) {
            continue;
        }
        if (op->state != CC_COMPLETE) {
            return cc_fail(err, "Cannot edit a pending transfer");
        }
        ++matches;
        if (!*to) {
            if (strcmp(from, old) || op->item.origins->entry.kind != CC_FILE) {
                return cc_fail(err, "Select a single recorded file");
            }
            event->retired = *op;
            --book->count;
            memmove(op, op + 1, (book->count - i) * sizeof(*op));
            break;
        }
        char *name = cc_join(to, old + length + (old[length] == '/'));
        if (!name || !cc_safe_dest(name)) {
            free(name);
            return cc_fail(err, "Cannot map archive destination");
        }
        if (!op->executed) {
            op->executed = old;
        } else {
            free(old);
        }
        op->item.dest = name;
        if (!op->item.count) {
            op->item.origins->entry.path = name;
        }
    }
    if (!matches) {
        return cc_fail(err, "No completed archive entries at this path");
    }
    return 0;
}

static int replay(struct cc_book *book, struct stream *b)
{
    uint64_t id = b->id;
    unsigned kind = b->kind;
    if (kind == CC_MAPPING) {
        uint64_t when = value(b, 8);
        char *from = text(b);
        char *to = text(b);
        int rc = id || b->bad || b->remaining || cc_map_event(book, from, to, when, NULL);
        if (!rc) {
            book->last_event->end = b->offset;
        }
        free(from);
        free(to);
        return rc ? -1 : 0;
    }
    if (kind == CC_INTENT) {
        struct cc_operation *op = id == book->count ? new_operation(book) : NULL;
        if (!op) {
            return -1;
        }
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
        if (!valid_stage(op, op->supplier, stage)) {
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
    return (b->bad || b->remaining) ? -1 : 0;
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
        if (memcmp(slot, "CCARCH02", 8) || cc_sha256(slot, SLOT - CHECK, hash) ||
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
    book->end = end[latest];
    struct stream b = {.book = book, .offset = HEADER};
    for (uint64_t i = 1; i <= seq[latest]; i++) {
        uint64_t pos = b.offset;
        if (read_block(&b, true) || replay(book, &b)) {
            return cc_fail(err, "Invalid or interrupted archive operation at byte %" PRIu64, pos);
        }
        if (i == seq[i & 1] &&
            (b.offset != end[i & 1] || memcmp(b.chain, header + (i & 1) * SLOT + 24, CHECK))) {
            return cc_fail(err, "Invalid archive revision %" PRIu64, i);
        }
    }
    book->publication = s;
    book->sequence = seq[latest];
    memcpy(book->digest, b.chain, CHECK);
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

static void release_operation(struct cc_operation *op)
{
    if (op->borrowed) {
        return;
    }
    for (size_t i = 0; i < op->item.count; ++i) {
        cc_entry_clear(&op->item.origins[i].entry);
    }
    free(op->item.origins);
    free(op->item.dest);
    free(op->executed);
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
        release_operation(&book->ops[i]);
    }
    while (book->events) {
        struct cc_event *event = book->events;
        book->events = event->next;
        release_operation(&event->retired);
        free(event->from);
        free(event->to);
        free(event);
    }
    for (size_t i = 0; i < book->nsources; i++) {
        if (book->sources[i].borrowed) {
            continue;
        }
        free(book->sources[i].label);
        free(book->sources[i].root);
    }
    free(book->block);
    free(book->sources);
    free(book->ops);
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
    if (out.bad || !fits(out.remaining, INT64_MAX - book->end)) {
        return cc_fail(err, "Archive mapping is too large");
    }
    struct cc_book stage = *book;
    stage.db = openat(book->control, name, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (stage.db < 0) {
        return cc_fail(err, "Cannot stage an updated ledger");
    }
    int rc = -1;
    for (uint64_t pos = 0; pos < book->end;) {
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

static void encode_operation(struct cc_book *book, struct stream *b, size_t seen)
{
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
    if (b.bad || !fits(b.remaining, INT64_MAX - book->end)) {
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
    memcpy(book->digest, b.chain, CHECK);
    if (save_root(book, book->sequence & 1) || cc_sync(book->db) ||
        fstat(book->db, &book->publication)) {
        return cc_fail(err, "Archive commit uncertain. Reopen and verify before resuming");
    }
    book->ops[id].state = kind;
    return 0;
}

int cc_intent(struct cc_book *book, const struct cc_placement *p, size_t *id, struct cc_error *err)
{
    *id = book->count;
    struct cc_operation *op = cc_valid_placement(p) ? new_operation(book) : NULL;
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
        !valid_stage(&book->ops[id], donor, stage)) {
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
#endif
