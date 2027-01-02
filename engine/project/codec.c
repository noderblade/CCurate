#include "portable.h"
#include "approval.h"
#include "decisions.h"
#include "ccurate/embedded.h"
#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_FIELD (16u * 1024u * 1024u)
static const unsigned char magic[8] = {'C', 'C', 'P', 'R', 'O', 'J', 3, 0};

struct stream {
    FILE *f;
    EVP_MD_CTX *ctx;
    uint64_t left;
    bool writing, view;
    size_t pos, end;
    unsigned char buffer[32768];
};

/* Hash each block once. Feeding OpenSSL and stdio separately for every
 * scalar in every placement used to dominate opening an approved plan. */
static int flush_block(struct stream *s)
{
    if ((s->f && fwrite(s->buffer, 1, s->pos, s->f) != s->pos) ||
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
static int approval(struct stream *s, struct cc_project *p, struct cc_selection *a, bool required,
                    struct cc_scratch *transient)
{
    uint32_t count = a->n_facts;
    if (a->source == CC_NO_SOURCE) {
        return scalar(s, &count) || count ? -1 : 0;
    }
    if (scalar(s, &count) || (!count && required) || count > s->left / 53 ||
        (count > 1 && (a->kind != CC_FILE || !a->key.size)))
        return -1;
    if (!s->writing && count) {
        a->facts = transient ? cc_scratch_table(transient, count, sizeof(*a->facts))
                             : cc_fact_rows(p, count);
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
            number(s, &flags, 1) || (flags & ~CC_META_SAVED) ||
            (!i && (flags & CC_META_PARTIAL)) || scalar(s, &f->mode) ||
            (a->kind == CC_FILE ? !S_ISREG(f->mode) : !S_ISDIR(f->mode)) || scalar(s, &f->uid) ||
            scalar(s, &f->gid) || timestamp(s, &f->mtime_ns) || timestamp(s, &f->atime_ns) ||
            timestamp(s, &f->ctime_ns) || timestamp(s, &f->btime_ns) ||
            scalar(s, &f->metadata_size) || f->metadata_size > MAX_FIELD ||
            f->metadata_size > s->left)
            return -1;
        f->meta_flags = flags;
        if (((flags & CC_META_EMBEDDED) && !f->metadata_size) ||
            ((flags & (CC_META_EMBEDDED | CC_META_HEADER_PARTIAL)) && a->kind != CC_FILE))
            return -1;
        if (f->metadata_size) {
            if (!s->writing)
                f->metadata = malloc(f->metadata_size);
            struct cc_entry entry = {.metadata = f->metadata, .metadata_size = f->metadata_size,
                                     .kind = a->kind, .meta_flags = f->meta_flags};
            if (!f->metadata || block(s, f->metadata, f->metadata_size) ||
                !cc_metadata_valid(&entry))
                return -1;
        }
    }
    return 0;
}

static int selection(struct stream *s, struct cc_selection *a, struct cc_project *p, bool required,
                     struct cc_scratch *transient)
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
    return approval(s, p, a, required, transient);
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
    if (!s->writing && !s->view) {
        d->op = op;
        d->n = n;
        d->n_spans = spans;
        d->spans = cc_scratch_table(&d->ranges, spans, sizeof(*d->spans));
        if (!d->spans)
            return -1;
    }
    uint64_t end = 0, remaining = n;
    for (size_t i = 0; i < spans; i++) {
        struct cc_span temp = {0};
        struct cc_span *r = s->view ? &temp : d->spans + i;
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
    } else {
        bool origin = op == CC_EDIT_ORIGIN;
        if (origin && (n > s->left / 7 || n > SIZE_MAX / sizeof(*d->saved)))
            return -1;
        if (!s->writing && !s->view)
            d->saved = cc_scratch_table(&d->saved_rows, n, sizeof(*d->saved));
        if (!s->view && !d->saved)
            return -1;
        /* Query images never apply an inverse. Decode and validate the
         * same fields as a writer, keeping only one removed row alive. */
        for (size_t i = 0; i < n; i++) {
            struct cc_selection temp = {0};
            struct cc_scratch transient = {0};
            struct cc_selection *a = s->view ? &temp : d->saved + i;
            int rc;
            if (origin) {
                uint64_t id = a->source;
                rc = number(s, &id, 2) || id >= p->count || field(s, &a->path) ||
                     !cc_valid_path(a->path);
                a->source = id;
            } else {
                rc = selection(s, a, p, false, s->view ? &transient : NULL);
            }
            if (s->view) {
                cc_drop_facts(&temp);
                cc_scratch_clear(&transient);
                free(temp.path);
                free(temp.dest);
            }
            if (rc)
                return -1;
        }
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
        p->decisions = n ? cc_scratch_table(&p->decision_rows, n, sizeof(*p->decisions)) : NULL;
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
        p->items = cc_scratch_table(&p->placements, n, sizeof(*p->items));
        if ((count && !p->sources) || (n && !p->items))
            return -1;
        p->n = p->capacity = n;
        p->count = count;
        p->approved = approved;
    }
    for (size_t i = 0; i < count; i++) {
        struct cc_source *a = &p->sources[i];
        if (field(s, &a->uuid) || field(s, &a->token) || field(s, &a->file) ||
            field(s, a->saved_binding ? &a->saved_binding : &a->binding) ||
            field(s, &a->label) || hints(s, a) || strlen(a->uuid) != 36 ||
            strlen(a->token) != 36 || *a->file != '/' || (*a->binding && *a->binding != '/'))
            return -1;
        for (size_t j = 0; j < i; ++j)
            if (!strcmp(a->uuid, p->sources[j].uuid))
                return -1;
    }
    if (decisions(s, p) || registry(s, p))
        return -1;
    for (size_t i = 0; i < n; i++)
        if (selection(s, p->items + i, p, approved, NULL))
            return -1;
    return history(s, p);
}

static int codec(FILE *file, bool write_mode, bool view, uint64_t length, struct cc_project *p,
                 uint8_t digest[32])
{
    unsigned char checksum[32], expected[32];
    unsigned int n = 0;
    struct stream s = {.f = file, .ctx = EVP_MD_CTX_new(), .left = length,
                       .writing = write_mode, .view = view};
    if (write_mode)
        s.end = sizeof(s.buffer);
    int rc = -1;
    if (s.ctx && EVP_DigestInit_ex(s.ctx, EVP_sha256(), NULL) == 1 && !payload(&s, p) &&
        (!write_mode || !flush_block(&s)) && EVP_DigestFinal_ex(s.ctx, checksum, &n) == 1 &&
        n == 32) {
        if (write_mode)
            rc = !file || fwrite(checksum, 1, n, file) == n ? 0 : -1;
        else if (!s.left && fread(expected, 1, n, file) == n && !memcmp(expected, checksum, n) &&
                 fgetc(file) == EOF && !ferror(file))
            rc = 0;
    }
    if (!rc)
        memcpy(digest, checksum, 32);
    EVP_MD_CTX_free(s.ctx);
    return rc;
}

static int decode(FILE *file, uint64_t length, struct cc_project *p, bool view, struct cc_error *err)
{
    if (length < 32 || codec(file, false, view, length - 32, p, p->prior)) {
        return cc_fail(err, cc_cancelled ? "Project read cancelled"
                                         : "Invalid project structure or checksum");
    }
    if (cc_cancelled) {
        return cc_fail(err, "Project read cancelled");
    }
    if (view)
        cc_forget(p);
    return cc_plan_check(p, err);
}

int cc_project_decode(FILE *file, uint64_t length, struct cc_project *p, struct cc_error *err)
{
    return decode(file, length, p, false, err);
}

int cc_project_decode_view(FILE *file, uint64_t length, struct cc_project *p, struct cc_error *err)
{
    return decode(file, length, p, true, err);
}

int cc_project_encode(FILE *file, struct cc_project *p, uint8_t digest[32])
{
    return codec(file, true, false, UINT64_MAX, p, digest);
}

/* A dry run over the exact wire image. Do not write a project into a
 * temporary directory or publish anything while the user is reviewing. */
int cc_project_digest(struct cc_project *p, uint8_t digest[32])
{
    return codec(NULL, true, false, UINT64_MAX, p, digest);
}
