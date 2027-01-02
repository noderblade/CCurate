/* Portable CCARCH02 decoding and in-memory replay only. The caller owns
 * the stable input descriptor. No origin, output or staging path is opened. */
#include "ccurate/embedded.h"
#include "../catalog/private.h"
#include "ledger.h"

bool cc_safe_dest(const char *rel)
{
    size_t n = sizeof(CC_CONTROL) - 1;
    return rel && cc_valid_path(rel) &&
           (strncmp(rel, CC_CONTROL, n) != 0 || (rel[n] && rel[n] != '/'));
}

/* The destination supplies normal directory timestamps. A user-created
 * folder has no source dates, ownership or attributes to transplant. */
void cc_new_folder_policy(struct cc_placement *item)
{
    item->count = 0;
    *item->origins = (struct cc_origin){
        .entry = {.kind = CC_DIR,
                  .path = item->dest,
                  .mode = 0040000 | 0700,
                  .meta_flags = CC_META_LOCAL_OWNER | CC_META_NEW_FOLDER}};
}

int cc_transfer_order(const char *a, const char *b)
{
    /* Sort descendants immediately after their parent, even before "foo!". */
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;
    while (*p && *p == *q) {
        p++;
        q++;
    }
    int left = *p == '/' ? 1 : (*p ? *p + 1 : 0);
    int right = *q == '/' ? 1 : (*q ? *q + 1 : 0);
    return left - right;
}

int cc_placement_order(const void *x, const void *y)
{
    const struct cc_placement *const *a = x, *const *b = y;
    return cc_transfer_order((*a)->dest, (*b)->dest);
}

static int by_content(const void *x, const void *y)
{
    const struct cc_placement *const *a = x, *const *b = y;
    return cc_key_cmp(&(*a)->origins->entry.key, &(*b)->origins->entry.key);
}

int cc_check_unique(const struct cc_placement **list, size_t n, struct cc_error *err)
{
    qsort(list, n, sizeof(*list), by_content);
    for (size_t i = 1; i < n; i++) {
        const struct cc_entry *a = &list[i - 1]->origins->entry;
        const struct cc_entry *b = &list[i]->origins->entry;
        if (a->kind == CC_FILE && b->kind == CC_FILE && a->key.size &&
            !cc_key_cmp(&a->key, &b->key)) {
            return cc_fail(err, "Repeated nonempty output: %s and %s", list[i - 1]->dest,
                           list[i]->dest);
        }
    }
    qsort(list, n, sizeof(*list), cc_placement_order);
    for (size_t i = 1; i < n; i++) {
        size_t len = strlen(list[i - 1]->dest);
        if (!strncmp(list[i - 1]->dest, list[i]->dest, len) &&
            (!list[i]->dest[len] ||
             (list[i]->dest[len] == '/' && list[i - 1]->origins->entry.kind != CC_DIR))) {
            return cc_fail(err, "Conflicting output paths: %s and %s", list[i - 1]->dest,
                           list[i]->dest);
        }
    }
    return 0;
}

static int by_origin(const void *x, const void *y)
{
    const struct cc_origin *const *a = x, *const *b = y;
    int cmp = strcmp((*a)->uuid, (*b)->uuid);
    return cmp ? cmp : cc_transfer_order((*a)->entry.path, (*b)->entry.path);
}

/* Original paths must also form a restorable tree per source. Repeated
 * empty files and directories may project the same fact to several names. */
int cc_check_originals(const struct cc_placement **list, size_t n, struct cc_error *err)
{
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        if (list[i]->count > SIZE_MAX - count)
            return cc_fail(err, "Too many original paths");
        count += list[i]->count;
    }
    if (!count) {
        return 0;
    }
    const struct cc_origin **all = calloc(count, sizeof(*all));
    if (!all)
        return cc_fail(err, "Cannot validate original paths");
    size_t pos = 0;
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < list[i]->count; j++)
            all[pos++] = list[i]->origins + j;
    qsort(all, count, sizeof(*all), by_origin);
    int rc = 0;
    for (size_t i = 1; i < count; i++) {
        if (strcmp(all[i - 1]->uuid, all[i]->uuid))
            continue;
        const struct cc_entry *a = &all[i - 1]->entry, *b = &all[i]->entry;
        size_t len = strlen(a->path);
        if (strncmp(a->path, b->path, len))
            continue;
        if ((!b->path[len] && ((a->kind == CC_FILE && a->key.size) || !cc_same_record(a, b))) ||
            (b->path[len] == '/' && a->kind != CC_DIR)) {
            rc = cc_fail(err, "Conflicting original paths on %s: %s", all[i]->uuid, b->path);
            break;
        }
    }
    free(all);
    return rc;
}

static uint64_t get(const uint8_t *p, unsigned n)
{
    uint64_t v = 0;
    while (n) {
        v = (v << 8) | p[--n];
    }
    return v;
}

static int read_block(struct stream *b, bool first)
{
    uint8_t *block = b->book->block;
    uint64_t available = b->book->end - b->offset;
    if (cc_cancelled || available < OVERHEAD ||
        cc_read_at(b->book->db, block, FIXED, b->offset, NULL)) {
        return -1;
    }
    uint64_t remaining = get(block, 8);
    unsigned kind = get(block + 8, 4);
    uint64_t id = get(block + 12, 8);
    if (!cc_ledger_fits(remaining, available) || memcmp(block + 20, b->chain, CHECK) ||
        (!first && (b->remaining != remaining || b->kind != kind || b->id != id))) {
        return -1;
    }
    size_t n = remaining < PAYLOAD ? (size_t)remaining : PAYLOAD;
    if (cc_read_at(b->book->db, block + FIXED, n + CHECK, b->offset + FIXED, NULL) ||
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

struct cc_book_source *cc_ledger_source(struct cc_book *book, const char *id,
                                        char *label, char *root)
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
            if (!cc_ledger_source(book, id, label, root)) {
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

struct cc_operation *cc_ledger_operation(struct cc_book *book)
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

bool cc_ledger_stage(const struct cc_operation *op, uint32_t supplier, const char *stage)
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
        struct cc_operation *op = id == book->count ? cc_ledger_operation(book) : NULL;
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
        if (!cc_ledger_stage(op, op->supplier, stage)) {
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

int cc_read_ledger(struct cc_book *book, uint64_t size, struct cc_error *err)
{
    uint8_t header[HEADER], hash[CHECK], chain[CHECK] = {0};
    uint64_t seq[2], end[2];
    if (!book->block)
        book->block = malloc(OVERHEAD + PAYLOAD);
    if (!book->block || size < HEADER || size > INT64_MAX ||
        cc_read_at(book->db, header, HEADER, 0, err)) {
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
            end[i] > size || (seq[i] && (seq[i] & 1) != i) ||
            (!seq[i] && (end[i] != HEADER || memcmp(chain, slot + 24, CHECK)))) {
            return cc_fail(err, "Damaged archive root slot %u", i);
        }
    }
    unsigned latest = seq[1] > seq[0];
    if ((seq[latest] && seq[latest] - seq[!latest] != 1) || end[latest] != size) {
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
    book->sequence = seq[latest];
    memcpy(book->previous_digest, header + (!latest) * SLOT + 24, CHECK);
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
    return rc;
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

void cc_release_ledger(struct cc_book *book)
{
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
