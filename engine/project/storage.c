#include "approval.h"
#include "decisions.h"
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FIELD (16u * 1024u * 1024u)
static const unsigned char magic[8] = {'C', 'C', 'P', 'R', 'O', 'J', 3, 0};

char *cc_canonical(const char *path)
{
    if (!path || !*path)
        return NULL;
    char *result = realpath(path, NULL);
    if (result || errno != ENOENT)
        return result;
    const char *leaf = strrchr(path, '/');
    char *parent = leaf ? strndup(path, leaf - path + 1) : strdup(".");
    char *dir = parent ? realpath(parent, NULL) : NULL;
    free(parent);
    const char *base = leaf ? leaf + 1 : path;
    if (dir && cc_valid_path(base))
        result = cc_join(dir, base);
    free(dir);
    return result;
}
bool cc_under(const char *root, const char *path)
{
    if (!root || !*root || !path)
        return false;
    size_t n = strlen(root);
    return !strncmp(root, path, n) && (root[n - 1] == '/' || !path[n] || path[n] == '/');
}

/* The lock survives replacement of the actual file. Never unlink a live lock. */
int cc_guard(const char *key, bool exclusive, struct cc_error *err)
{
    char dir[96], name[65];
    uint8_t digest[32];
    struct stat st;
    snprintf(dir, sizeof(dir), "/tmp/ccurate-%lu", (unsigned long)geteuid());
    if (cc_sha256(key, strlen(key), digest) || (mkdir(dir, 0700) && errno != EEXIST))
        return cc_fail(err, "Cannot create lock directory");
    int root = open(dir, O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC);
    if (root < 0 || fstat(root, &st) || st.st_uid != geteuid() || (st.st_mode & 077)) {
        if (root >= 0)
            close(root);
        return cc_fail(err, "Unsafe lock directory");
    }
    cc_hex(digest, sizeof(digest), name);
    int fd = openat(root, name, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    close(root);
    if (fd < 0 || flock(fd, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err, "Resource busy or lock unavailable: %s", key);
    }
    return fd;
}

/* Cache exactly one validated, immutable file image. Concurrent readers retain
 * their own references across replacements. Catalogs and mount evidence are
 * opened anew per request. Never retain descriptors between requests. */
struct cc_project_image {
    atomic_size_t references;
    struct stat identity;
    struct cc_project project;
};

static pthread_mutex_t image_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t image_ready = PTHREAD_COND_INITIALIZER;

static void release_image(struct cc_project_image *image)
{
    if (image && atomic_fetch_sub(&image->references, 1) == 1) {
        cc_project_close(&image->project);
        free(image);
    }
}

void cc_project_cache_clear(struct cc_project_cache *cache)
{
    if (!cache)
        return;
    pthread_mutex_lock(&image_lock);
    struct cc_project_image *old = cache->last;
    cache->last = NULL;
    cache->generation++;
    pthread_mutex_unlock(&image_lock);
    release_image(old);
}

/* A different project can publish new exclusions for a shared source.
 * The view may hide affected approvals but must never edit the retained
 * revision or another reader's facts. Rebase the sorted view as well as
 * the primary rows so both entry points see the same reconciled facts. */
int cc_private_selections(struct cc_project *p, struct cc_error *err)
{
    if (!p->image || !p->n || p->items != p->image->project.items)
        return 0;
    struct cc_selection *private = malloc(p->n * sizeof(*p->items));
    struct cc_selection **order = malloc(p->n * sizeof(*order));
    if (!private || !order) {
        free(private);
        free(order);
        return cc_fail(err, "Cannot reconcile shared approvals");
    }
    memcpy(private, p->items, p->n * sizeof(*p->items));
    for (size_t i = 0; i < p->n; i++)
        order[i] = private + (p->by_destination[i] - p->items);
    p->by_destination = order;
    p->items = private;
    return 0;
}

void cc_project_close(struct cc_project *p)
{
    if (p->image) {
        for (size_t i = 0; i < p->count; i++)
            if (p->sources[i].catalog)
                cc_catalog_close(p->sources[i].catalog);
        free(p->sources);
        if (p->items != p->image->project.items) {
            free(p->items);
            free(p->by_destination);
        }
        release_image(p->image);
        *p = (struct cc_project){0};
        return;
    }
    cc_forget(p);
    for (size_t i = 0; i < p->n_decisions; i++)
        cc_decision_clear(&p->decisions[i]);
    free(p->decisions);
    free(p->name);
    free(p->layout);
    free(p->notes);
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (s->catalog)
            cc_catalog_close(s->catalog);
        free(s->uuid);
        free(s->token);
        free(s->file);
        free(s->binding);
        free(s->label);
    }
    free(p->sources);
    for (size_t i = 0; i < p->n_stamps; i++) {
        free(p->stamps[i].label);
        free(p->stamps[i].root);
        free(p->stamps[i].token);
    }
    free(p->stamps);
    for (size_t i = 0; i < p->n; i++) {
        cc_drop_facts(&p->items[i]);
        free(p->items[i].path);
        free(p->items[i].dest);
    }
    free(p->items);
    free(p->by_destination);
    free(p->index);
    *p = (struct cc_project){0};
}

struct stream {
    FILE *f;
    EVP_MD_CTX *ctx;
    uint64_t left;
    bool writing;
    size_t pos, end;
    unsigned char buffer[32768];
};

/* Hash each block once. Feeding OpenSSL and stdio separately for every
 * scalar in every placement used to dominate opening an approved plan. */
static int flush_block(struct stream *s)
{
    if (fwrite(s->buffer, 1, s->pos, s->f) != s->pos ||
        EVP_DigestUpdate(s->ctx, s->buffer, s->pos) != 1)
        return -1;
    s->pos = 0;
    return 0;
}

static int block(struct stream *s, void *data, size_t n)
{
    if (n > s->left)
        return -1;
    unsigned char *ptr = data;
    while (n) {
        if (s->pos == s->end) {
            if (cc_cancelled)
                return -1;
            if (s->writing) {
                if (flush_block(s))
                    return -1;
            } else {
                s->end = s->left > sizeof(s->buffer) ? sizeof(s->buffer) : (size_t)s->left;
                if (fread(s->buffer, 1, s->end, s->f) != s->end ||
                    EVP_DigestUpdate(s->ctx, s->buffer, s->end) != 1)
                    return -1;
                s->pos = 0;
            }
        }
        size_t len = n < s->end - s->pos ? n : s->end - s->pos;
        if (s->writing)
            memcpy(s->buffer + s->pos, ptr, len);
        else
            memcpy(ptr, s->buffer + s->pos, len);
        ptr += len;
        s->pos += len;
        s->left -= len;
        n -= len;
    }
    return 0;
}

static int number(struct stream *s, uint64_t *v, unsigned n)
{
    uint8_t bytes[8];
    if (s->writing)
        for (unsigned i = 0; i < n; ++i)
            bytes[i] = (uint8_t)(*v >> (8 * i));
    if (block(s, bytes, n))
        return -1;
    if (!s->writing) {
        *v = 0;
        for (unsigned i = 0; i < n; ++i)
            *v |= (uint64_t)bytes[i] << (8 * i);
    }
    return 0;
}

static int field(struct stream *s, char **v)
{
    uint64_t n = s->writing ? strlen(*v) : 0;
    if (n > MAX_FIELD || number(s, &n, 4) || n > MAX_FIELD || n > s->left)
        return -1;
    if (!s->writing) {
        *v = malloc(n + 1);
        if (!*v)
            return -1;
        (*v)[n] = 0;
    }
    return block(s, *v, n) || memchr(*v, 0, n) ? -1 : 0;
}

static int scalar(struct stream *s, uint32_t *value)
{
    uint64_t v = *value;
    if (number(s, &v, 4))
        return -1;
    *value = v;
    return 0;
}

static int timestamp(struct stream *s, int64_t *value)
{
    uint64_t v = (uint64_t)*value;
    if (number(s, &v, 8))
        return -1;
    *value = (int64_t)v;
    return 0;
}

static int hints(struct stream *s, struct cc_source *a)
{
    uint64_t n = s->writing ? strnlen(a->volume, sizeof(a->volume)) : 0;
    if (number(s, &n, 1) || n >= sizeof(a->volume) || block(s, a->volume, n) ||
        memchr(a->volume, 0, n) || timestamp(s, &a->root_birth_ns))
        return -1;
    a->volume[n] = 0;
    return 0;
}

static int mark_stamps(struct cc_project *p, const struct cc_selection *a)
{
    for (uint32_t j = 0; j < a->n_facts; j++) {
        if (!a->facts || a->facts[j].stamp >= p->n_stamps)
            return -1;
        p->stamps[a->facts[j].stamp].stored = 1;
    }
    return 0;
}

/* Compact the approval registry on each rewrite. A deleted decision must
 * leave no unreachable source descriptions in the portable file. */
static int registry(struct stream *s, struct cc_project *p)
{
    uint64_t count = 0;
    if (s->writing) {
        for (size_t i = 0; i < p->n_stamps; i++)
            p->stamps[i].stored = 0;
        for (size_t i = 0; i < p->n; i++)
            if (mark_stamps(p, p->items + i))
                return -1;
        for (size_t j = 0; j < p->history.count; j++) {
            struct cc_delta *d = &p->history.edits[j];
            if (d->op != CC_EDIT_RESTORE && d->op != CC_EDIT_REPLACE)
                continue;
            for (size_t i = 0; i < d->n; i++)
                if (mark_stamps(p, d->saved + i))
                    return -1;
        }
        for (size_t i = 0; i < p->n_stamps; i++)
            if (p->stamps[i].stored)
                p->stamps[i].stored = ++count;
    }
    if (number(s, &count, 4) || count > s->left / 51 || count > SIZE_MAX / sizeof(*p->stamps))
        return -1;
    if (!s->writing && count) {
        p->stamps = calloc(count, sizeof(*p->stamps));
        if (!p->stamps)
            return -1;
        p->n_stamps = count;
    }
    for (size_t i = 0; i < p->n_stamps; i++) {
        struct cc_stamp *stamp = p->stamps + i;
        if (s->writing && !stamp->stored)
            continue;
        uint64_t id = stamp->source;
        if (number(s, &id, 2) || id >= p->count || field(s, &stamp->token) ||
            strlen(stamp->token) != 36 || field(s, &stamp->label) || field(s, &stamp->root) ||
            !*stamp->root)
            return -1;
        stamp->source = id;
    }
    return 0;
}

/* Each approval reuses the planned key, kind and first path. Every
 * additional occurrence stores one small reference and its own alias. */
static int approval(struct stream *s, struct cc_project *p, struct cc_selection *a, bool required)
{
    uint32_t count = a->n_facts;
    if (a->source == CC_NO_SOURCE) {
        return scalar(s, &count) || count ? -1 : 0;
    }
    if (scalar(s, &count) || (!count && required) || count > s->left / 53 ||
        (count > 1 && (a->kind != CC_FILE || !a->key.size)))
        return -1;
    if (!s->writing && count) {
        a->facts = calloc(count, sizeof(*a->facts));
        if (!a->facts)
            return -1;
        a->n_facts = count;
    }
    for (uint32_t i = 0; i < count; i++) {
        struct cc_fact *f = &a->facts[i];
        uint32_t id = s->writing ? p->stamps[f->stamp].stored : 0;
        if (scalar(s, &id) || !id || id > p->n_stamps)
            return -1;
        if (!s->writing)
            f->stamp = id - 1;
        const struct cc_stamp *stamp = &p->stamps[f->stamp];
        uint64_t flags = f->meta_flags;
        if ((!i && stamp->source != a->source) ||
            (i && (field(s, &f->alias) || !cc_valid_path(f->alias) ||
                   (stamp->source == a->source && !strcmp(a->path, f->alias)))) ||
            number(s, &flags, 1) || flags > (CC_META_PARTIAL | CC_META_LOCAL_OWNER) ||
            (!i && (flags & CC_META_PARTIAL)) || scalar(s, &f->mode) ||
            (a->kind == CC_FILE ? !S_ISREG(f->mode) : !S_ISDIR(f->mode)) || scalar(s, &f->uid) ||
            scalar(s, &f->gid) || timestamp(s, &f->mtime_ns) || timestamp(s, &f->atime_ns) ||
            timestamp(s, &f->ctime_ns) || timestamp(s, &f->btime_ns) ||
            scalar(s, &f->metadata_size) || f->metadata_size > MAX_FIELD ||
            f->metadata_size > s->left)
            return -1;
        f->meta_flags = flags;
        if (f->metadata_size) {
            if (!s->writing)
                f->metadata = malloc(f->metadata_size);
            struct cc_entry entry = {.metadata = f->metadata, .metadata_size = f->metadata_size};
            if (!f->metadata || block(s, f->metadata, f->metadata_size) ||
                !cc_metadata_valid(&entry))
                return -1;
        }
    }
    return 0;
}

static int selection(struct stream *s, struct cc_selection *a, struct cc_project *p, bool required)
{
    uint64_t id = a->source, k = a->kind;
    if (number(s, &id, 4) || (id != CC_NO_SOURCE && id >= p->count) ||
        number(s, &k, 1) || (k != CC_FILE && k != CC_DIR) || field(s, &a->path) ||
        field(s, &a->dest) || !cc_valid_path(a->dest) || number(s, &a->key.size, 8) ||
        block(s, a->key.sha512, 64)) {
        return -1;
    }
    if (id == CC_NO_SOURCE) {
        const struct cc_key empty = {0};
        if (k != CC_DIR || *a->path || cc_key_cmp(&a->key, &empty)) {
            return -1;
        }
    } else if (!cc_valid_path(a->path)) {
        return -1;
    }
    a->source = id;
    a->kind = k;
    return approval(s, p, a, required);
}

/* Encode each stack from its next action outwards. This allows complete
 * ordinal validation using only a running row count. The check is valid
 * even when a later undo addresses rows absent from today's plan. */
static int edit(struct stream *s, struct cc_project *p, struct cc_delta *d, uint64_t *rows)
{
    uint64_t op = d->op, n = d->n, spans = d->n_spans;
    if (number(s, &op, 1) || op < CC_EDIT_DROP || op > CC_EDIT_REPLACE ||
        number(s, &n, 8) || !n || number(s, &spans, 8) || !spans || spans > n ||
        spans > s->left / 16 || spans > SIZE_MAX / sizeof(*d->spans))
        return -1;
    if (op == CC_EDIT_REPLACE && n != 1) {
        return -1;
    }
    if (op == CC_EDIT_RESTORE) {
        if (n > SIZE_MAX / sizeof(*p->items) - *rows || n > s->left / 88)
            return -1;
        *rows += n;
    } else if (n > *rows)
        return -1;
    if (!s->writing) {
        d->op = op;
        d->n = n;
        d->n_spans = spans;
        d->spans = calloc(spans, sizeof(*d->spans));
        if (!d->spans)
            return -1;
    }
    uint64_t end = 0, remaining = n;
    for (size_t i = 0; i < spans; i++) {
        struct cc_span *r = d->spans + i;
        uint64_t first = r->first, len = r->length;
        if (number(s, &first, 8) || number(s, &len, 8) || !len || len > remaining ||
            (i && first <= end) || first >= *rows || len > *rows - first)
            return -1;
        r->first = first;
        r->length = len;
        end = first + len;
        remaining -= len;
    }
    if (remaining)
        return -1;
    if (op == CC_EDIT_DROP)
        *rows -= n;
    else if (op == CC_EDIT_RENAME) {
        if (field(s, &d->from) || !cc_valid_path(d->from) || field(s, &d->to) ||
            !cc_valid_path(d->to))
            return -1;
    } else if (op == CC_EDIT_ORIGIN) {
        if (n > s->left / 7 || n > SIZE_MAX / sizeof(*d->saved)) {
            return -1;
        }
        if (!s->writing) {
            d->saved = calloc(n, sizeof(*d->saved));
        }
        if (!d->saved) {
            return -1;
        }
        for (size_t i = 0; i < n; i++) {
            struct cc_selection *a = d->saved + i;
            uint64_t id = a->source;
            if (number(s, &id, 2) || id >= p->count || field(s, &a->path) ||
                !cc_valid_path(a->path)) {
                return -1;
            }
            a->source = id;
        }
    } else {
        if (!s->writing) {
            d->saved = calloc(n, sizeof(*d->saved));
            if (!d->saved)
                return -1;
        }
        for (size_t i = 0; i < n; i++)
            if (selection(s, d->saved + i, p, false))
                return -1;
    }
    return 0;
}

static int history(struct stream *s, struct cc_project *p)
{
    struct cc_history *h = &p->history;
    uint64_t edits = h->count, cursor = h->cursor;
    if (number(s, &edits, 1) || edits > CC_MAX_EDITS || number(s, &cursor, 1) || cursor > edits)
        return -1;
    h->count = edits;
    h->cursor = cursor;
    uint64_t rows = p->n;
    for (size_t i = cursor; i; i--)
        if (edit(s, p, h->edits + i - 1, &rows))
            return -1;
    rows = p->n;
    for (size_t i = cursor; i < edits; i++)
        if (edit(s, p, h->edits + i, &rows))
            return -1;
    return 0;
}

static int decisions(struct stream *s, struct cc_project *p)
{
    uint64_t goal = p->goal, n = p->n_decisions;
    if (number(s, &goal, 1) || goal > CC_GOAL_DECIDE || number(s, &n, 8) ||
        n > SIZE_MAX / sizeof(*p->decisions) || n > s->left / 8)
        return -1;
    if (!s->writing) {
        p->goal = goal;
        p->decisions = n ? calloc(n, sizeof(*p->decisions)) : NULL;
        if (n && !p->decisions)
            return -1;
        p->n_decisions = n;
    }
    for (size_t i = 0; i < n; i++) {
        struct cc_decision *d = &p->decisions[i];
        uint64_t kind = d->kind, source = d->key ? UINT16_MAX : d->source;
        if (number(s, &kind, 1) || kind > CC_COLLECTION || number(s, &source, 2))
            return -1;
        d->kind = kind;
        if (source == UINT16_MAX) {
            if (kind < CC_TAG)
                return -1;
            if (!s->writing)
                d->key = calloc(1, sizeof(*d->key));
            if (!d->key || number(s, &d->key->size, 8) || !d->key->size ||
                block(s, d->key->sha512, 64))
                return -1;
        } else {
            if (source >= p->count || field(s, &d->path) || !cc_valid_path(d->path))
                return -1;
            d->source = source;
        }
        if (kind >= CC_TAG && (field(s, &d->name) || !*d->name))
            return -1;
        if (i && cc_decision_order(d - 1, d) >= 0)
            return -1;
        if (i && d->kind == CC_REJECTED && d[-1].kind == CC_REJECTED &&
            d[-1].source == d->source && cc_under(d[-1].path, d->path))
            return -1;
    }
    return 0;
}

static int payload(struct stream *s, struct cc_project *p)
{
    uint64_t count = p->count, n = p->n, approved = p->approved;
    unsigned char head[8];
    memcpy(head, magic, 8);
    if (block(s, head, 8) || memcmp(head, magic, 8) || field(s, &p->name) || !*p->name ||
        field(s, &p->layout) || field(s, &p->notes) || block(s, p->archive, 37) || p->archive[36] ||
        block(s, p->revision, 37) || p->revision[36] || !p->revision[0] ||
        number(s, &approved, 1) || approved > 1 || number(s, &count, 4) || count > 65535 ||
        number(s, &n, 8) || n > SIZE_MAX / sizeof(*p->items) || n > s->left / 88 ||
        count > s->left / 92 || (approved && !n))
        return -1;
    if (!s->writing) {
        p->sources = calloc(count, sizeof(*p->sources));
        p->items = calloc(n, sizeof(*p->items));
        if ((count && !p->sources) || (n && !p->items))
            return -1;
        p->n = p->capacity = n;
        p->count = count;
        p->approved = approved;
    }
    for (size_t i = 0; i < count; i++) {
        struct cc_source *a = &p->sources[i];
        if (field(s, &a->uuid) || field(s, &a->token) || field(s, &a->file) ||
            field(s, &a->binding) || field(s, &a->label) || hints(s, a) || strlen(a->uuid) != 36 ||
            strlen(a->token) != 36 || *a->file != '/' || (*a->binding && *a->binding != '/'))
            return -1;
        for (size_t j = 0; j < i; ++j)
            if (!strcmp(a->uuid, p->sources[j].uuid))
                return -1;
    }
    if (decisions(s, p) || registry(s, p))
        return -1;
    for (size_t i = 0; i < n; i++)
        if (selection(s, p->items + i, p, approved))
            return -1;
    return history(s, p);
}

static int codec(FILE *file, bool write_mode, uint64_t length, struct cc_project *p,
                 uint8_t digest[32])
{
    unsigned char checksum[32], expected[32];
    unsigned int n = 0;
    struct stream s = {.f = file, .ctx = EVP_MD_CTX_new(), .left = length, .writing = write_mode};
    if (write_mode)
        s.end = sizeof(s.buffer);
    int rc = -1;
    if (s.ctx && EVP_DigestInit_ex(s.ctx, EVP_sha256(), NULL) == 1 && !payload(&s, p) &&
        (!write_mode || !flush_block(&s)) && EVP_DigestFinal_ex(s.ctx, checksum, &n) == 1 &&
        n == 32) {
        if (write_mode)
            rc = fwrite(checksum, 1, n, file) == n ? 0 : -1;
        else if (!s.left && fread(expected, 1, n, file) == n && !memcmp(expected, checksum, n) &&
                 fgetc(file) == EOF && !ferror(file))
            rc = 0;
    }
    if (!rc)
        memcpy(digest, checksum, 32);
    EVP_MD_CTX_free(s.ctx);
    return rc;
}

static int decode_project(int fd, const struct stat *st, struct cc_project *p, struct cc_error *err)
{
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        close(fd);
        return cc_fail(err, "Cannot read project");
    }
    int bad = codec(f, false, st->st_size - 32, p, p->prior);
    fclose(f);
    if (cc_cancelled)
        return cc_fail(err, "Project read cancelled");
    if (bad)
        return cc_fail(err, "Invalid project structure or checksum");
    return cc_plan_check(p, err);
}

static int open_project(const char *file, struct stat *st, struct cc_error *err)
{
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0 || fstat(fd, st) || !S_ISREG(st->st_mode) || st->st_size < 32) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err, "Cannot open project: %s", file);
    }
    return fd;
}

int cc_project_read(const char *file, struct cc_project *p, struct cc_error *err)
{
    struct stat st;
    int fd = open_project(file, &st, err);
    return fd < 0 ? -1 : decode_project(fd, &st, p, err);
}

/* File identity is transient evidence against in-place edits or a path
 * swap. The checksum identifies the exact, previously decoded payload,
 * including layout-only edits that intentionally preserve the revision. */
static bool same_image(const struct cc_project_image *image, const struct stat *st,
                       const uint8_t digest[32])
{
    const struct stat *old = &image->identity;
    return old->st_dev == st->st_dev && old->st_ino == st->st_ino &&
           old->st_size == st->st_size && old->st_mtime == st->st_mtime &&
           old->st_ctime == st->st_ctime &&
#ifdef __APPLE__
           old->st_mtimespec.tv_nsec == st->st_mtimespec.tv_nsec &&
           old->st_ctimespec.tv_nsec == st->st_ctimespec.tv_nsec &&
#else
           old->st_mtim.tv_nsec == st->st_mtim.tv_nsec &&
           old->st_ctim.tv_nsec == st->st_ctim.tv_nsec &&
#endif
           !memcmp(digest, image->project.prior, 32);
}

static int borrow_image(struct cc_project_image *image, struct cc_project *p, struct cc_error *err)
{
    struct cc_project *frozen = &image->project;
    struct cc_source *sources = NULL;
    if (frozen->count) {
        sources = malloc(frozen->count * sizeof(*sources));
        if (!sources) {
            release_image(image);
            return cc_fail(err, "Cannot allocate source handles");
        }
        memcpy(sources, frozen->sources, frozen->count * sizeof(*sources));
    }
    *p = *frozen;
    p->sources = sources;
    p->image = image;
    p->history = (struct cc_history){0};
    return 0;
}

int cc_project_view(const char *file, struct cc_project *p, struct cc_error *err)
{
    struct cc_project_cache *cache = cc_active_job ? cc_active_job->project_cache : NULL;
    if (!cache)
        return cc_project_read(file, p, err);
    /* Only the first reader decodes a cold project. Never hold the cache
     * mutex during a full decode, a query, or cleanup of a large image. */
    struct stat st;
    int fd;
    for (;;) {
        fd = open_project(file, &st, err);
        if (fd < 0)
            return -1;
        uint8_t digest[32];
        if (cc_cancelled || pread(fd, digest, 32, st.st_size - 32) != 32) {
            close(fd);
            return cc_fail(err, "Project read interrupted");
        }
        pthread_mutex_lock(&image_lock);
        struct cc_project_image *hit = cache->last;
        if (hit && same_image(hit, &st, digest)) {
            cache->hits++;
            atomic_fetch_add(&hit->references, 1);
            pthread_mutex_unlock(&image_lock);
            close(fd);
            return borrow_image(hit, p, err);
        }
        if (!cache->loading)
            break;
        close(fd);
        pthread_cond_wait(&image_ready, &image_lock);
        pthread_mutex_unlock(&image_lock);
    }
    cache->loading = true;
    uint64_t generation = cache->generation;
    struct cc_project_image *old = cache->last;
    cache->last = NULL;
    pthread_mutex_unlock(&image_lock);
    release_image(old);

    struct cc_project_image *image = calloc(1, sizeof(*image));
    int rc;
    if (!image) {
        close(fd);
        rc = cc_fail(err, "Cannot allocate project image");
    } else {
        atomic_init(&image->references, 1);
        image->identity = st;
        rc = decode_project(fd, &st, &image->project, err);
        /* Readers never apply edits. Keep the current plan in memory
         * without holding removed placements on behalf of the history. */
        if (!rc)
            cc_forget(&image->project);
    }
    pthread_mutex_lock(&image_lock);
    if (!rc && generation == cache->generation) {
        atomic_fetch_add(&image->references, 1);
        cache->last = image;
        cache->loads++;
    }
    cache->loading = false;
    pthread_cond_broadcast(&image_ready);
    pthread_mutex_unlock(&image_lock);
    if (rc) {
        release_image(image);
        return rc;
    }
    return borrow_image(image, p, err);
}

/* A cooperating writer holds the path lock. Also reject an unexpected
 * replacement by a second, non-cooperating process during a long scan. */
static bool original_file(const char *file, const uint8_t prior[32])
{
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat st;
    uint8_t digest[32];
    bool same = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= 32 &&
                pread(fd, digest, 32, st.st_size - 32) == 32 && !memcmp(digest, prior, 32);
    close(fd);
    return same;
}

int cc_project_store(const char *file, struct cc_project *p, bool create, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot write a shared query view");
    char *tmp = NULL, *dir = strdup(file);
    if (!dir || !strrchr(dir, '/') || asprintf(&tmp, "%s.new.XXXXXX", file) < 0) {
        free(dir);
        return cc_fail(err, "Invalid project location");
    }
    strrchr(dir, '/')[1] = 0;
    int parent = open(dir, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    free(dir);
    int fd = parent < 0 ? -1 : mkstemp(tmp);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
    int rc = -1;
    if (f) {
        uint8_t digest[32];
        int bad = codec(f, true, UINT64_MAX, p, digest) || fflush(f) || fsync(fd) || cc_cancelled;
        if (fclose(f))
            bad = 1;
        if (!bad && !create && !original_file(file, p->prior)) {
            cc_fail(err, "Project replaced during operation. Reopen to review changes");
            bad = 1;
        }
        if (!bad && (create ? link(tmp, file) : rename(tmp, file)) == 0) {
            if (create)
                unlink(tmp);
            rc = fsync(parent) ? cc_fail(err, "Project published but durability uncertain") : 0;
            /* A first copy may persist its archive binding and then the
             * source publication observed during that same execution. */
            if (!rc && !create)
                memcpy(p->prior, digest, 32);
        }
    } else if (fd >= 0)
        close(fd);
    if (rc && !err->message[0])
        cc_fail(err, "Project write failed: %s", strerror(errno));
    if (fd >= 0)
        unlink(tmp);
    if (parent >= 0)
        close(parent);
    free(tmp);
    return rc;
}
