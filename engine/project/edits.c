#include "approval.h"
#include "portable.h"
#include <stdlib.h>
#include <string.h>

/* Keep changed paths as ranges of plan positions. A million-file batch
 * appended in one action needs one range. A move stores two prefixes even
 * when the moved folder has many descendants. */
static int rename_rows(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    size_t prefix = strlen(d->from);
    for (size_t j = 0; j < d->n_spans; j++) {
        struct cc_span span = d->spans[j];
        for (size_t i = 0; i < span.length; i++) {
            struct cc_selection *a = &p->items[span.first + i];
            if (cc_cancelled || !cc_under(d->from, a->dest))
                return cc_fail(err, "Interrupted or inconsistent plan rename");
            char *next = NULL;
            if (asprintf(&next, "%s%s", d->to, a->dest + prefix) < 0)
                return cc_fail(err, "Out of memory");
            free(a->dest);
            a->dest = next;
        }
    }
    char *temp = d->from;
    d->from = d->to;
    d->to = temp;
    return 0;
}

static int drop_rows(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    /* The whole-plan inverse can take the array itself. Keep exactly
     * one owner for every path, fact and scratch mapping. */
    if (d->n == p->n) {
        d->saved_rows = p->placements;
        d->saved = p->items;
        p->items = NULL;
        p->placements = (struct cc_scratch){0};
        p->capacity = p->n = 0;
    } else {
        d->saved = cc_scratch_table(&d->saved_rows, d->n, sizeof(*d->saved));
        if (!d->saved)
            return cc_fail(err, "Cannot retain removed placements");
        size_t first = 0, saved = 0;
        for (size_t j = 0; j < d->n_spans; j++) {
            struct cc_span span = d->spans[j];
            if (saved && first < span.first)
                memmove(p->items + first - saved, p->items + first,
                        (span.first - first) * sizeof(*p->items));
            memcpy(d->saved + saved, p->items + span.first, span.length * sizeof(*p->items));
            saved += span.length;
            first = span.first + span.length;
        }
        if (first < p->n)
            memmove(p->items + first - saved, p->items + first, (p->n - first) * sizeof(*p->items));
        p->n -= saved;
    }
    d->op = CC_EDIT_RESTORE;
    /* A current draft can still flag a lost reference after exclusion.
     * Removing that reference is final. No undo may bring it back. */
    for (size_t i = 0; i < d->n; i++) {
        struct cc_selection *a = d->saved + i;
        if (a->source == CC_NO_SOURCE) {
            continue;
        }
        const struct cc_info *info = p->sources[a->source].info;
        if (!info)
            continue;
        for (size_t j = 0; j < info->n_exclude; j++) {
            if (cc_under(info->exclude[j], a->path)) {
                cc_forget(p);
                return 0;
            }
        }
    }
    return 0;
}

static int restore_rows(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    size_t n = p->n + d->n;
    if (!p->n) {
        cc_scratch_clear(&p->placements);
        p->placements = d->saved_rows;
        p->items = d->saved;
        p->capacity = p->placements.bytes / sizeof(*p->items);
        p->n = n;
        d->saved_rows = (struct cc_scratch){0};
        d->saved = NULL;
        d->op = CC_EDIT_DROP;
        return 0;
    }
    if (n > p->capacity) {
        struct cc_selection *items = cc_scratch_grow(&p->placements, n, sizeof(*items));
        if (!items)
            return cc_fail(err, "Cannot restore removed placements");
        p->items = items;
        p->capacity = n;
    }
    /* Walk from the end so increasing the array never overwrites a row
     * that still needs to move. The codec bounds every range in advance. */
    size_t last = n, saved = d->n;
    for (size_t j = d->n_spans; j; j--) {
        struct cc_span span = d->spans[j - 1];
        size_t end = span.first + span.length;
        if (last > end)
            memmove(p->items + end, p->items + end - saved, (last - end) * sizeof(*p->items));
        saved -= span.length;
        memcpy(p->items + span.first, d->saved + saved, span.length * sizeof(*p->items));
        last = span.first;
    }
    cc_scratch_clear(&d->saved_rows);
    d->saved = NULL;
    d->op = CC_EDIT_DROP;
    p->n = n;
    return 0;
}

const struct cc_selection *cc_destination(const struct cc_project *p, const char *dest)
{
    size_t lo = 0, hi = p->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const struct cc_selection *a = p->by_destination[mid];
        int cmp = cc_path_order(dest, a->dest);
        if (!cmp)
            return a;
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

/* A saved preference is only an address. Recheck it even for undo and
 * redo, as another project may have published a new catalog meanwhile. */
static int switch_origin(struct cc_project *p, struct cc_selection *a, struct cc_selection *other,
                         bool *forget, struct cc_error *err)
{
    if (p->missing || a->kind != CC_FILE || !a->key.size)
        return cc_fail(err, "Choose a nonempty planned file with all catalogs available");
    if (p->archive[0] && a->n_facts)
        return cc_fail(err, "Cannot replace frozen metadata after binding the archive");
    if (a->source == other->source && !strcmp(a->path, other->path))
        return cc_fail(err, "This origin is already selected");
    if (cc_rejected(p, other->source, other->path))
        return cc_fail(err, "Restore the rejected origin before selecting it");
    struct cc_entry e = {0};
    int rc = cc_lookup(p->sources[other->source].catalog, other->path, &e, err);
    bool match = !rc && e.kind == CC_FILE && e.verified && !cc_key_cmp(&a->key, &e.key) &&
                 !(e.meta_flags & CC_META_PARTIAL);
    cc_entry_clear(&e);
    if (!match)
        return rc < 0 ? -1 : cc_fail(err, "Choose a verified match with complete metadata");
    cc_drop_facts(a);
    struct cc_selection previous = {.source = a->source, .path = a->path};
    a->source = other->source;
    a->path = other->path;
    *other = previous;
    const struct cc_info *info = p->sources[previous.source].info;
    for (size_t i = 0; i < info->n_exclude; i++)
        if (cc_under(info->exclude[i], previous.path)) {
            *forget = true;
            break;
        }
    return 0;
}

static int switch_origins(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    size_t index = 0;
    bool forget = false;
    for (size_t i = 0; i < d->n_spans; ++i) {
        struct cc_span span = d->spans[i];
        for (size_t j = 0; j < span.length; ++j) {
            if (cc_cancelled) {
                return cc_fail(err, "Original selection cancelled");
            }
            if (switch_origin(p, p->items + span.first + j, d->saved + index++, &forget, err)) {
                return -1;
            }
        }
    }
    if (forget) {
        cc_forget(p);
    }
    return 0;
}

int cc_apply_delta(struct cc_project *p, struct cc_delta *d, struct cc_error *err)
{
    int rc;
    enum cc_edit op = d->op;
    switch (op) {
    case CC_EDIT_RENAME:
        rc = rename_rows(p, d, err);
        break;
    case CC_EDIT_DROP:
        rc = drop_rows(p, d, err);
        break;
    case CC_EDIT_RESTORE:
        rc = restore_rows(p, d, err);
        break;
    case CC_EDIT_ORIGIN:
        rc = switch_origins(p, d, err);
        break;
    case CC_EDIT_REPLACE: {
        struct cc_selection *a = p->items + d->spans[0].first;
        struct cc_selection *b = d->saved;
        if (d->n != 1 || a->source != b->source || a->kind != CC_FILE || b->kind != CC_FILE ||
            strcmp(a->dest, b->dest) || strcmp(a->path, b->path)) {
            return cc_fail(err, "Inconsistent source replacement");
        }
        struct cc_selection previous = *a;
        *a = *b;
        *b = previous;
        rc = 0;
        break;
    }
    default:
        return cc_fail(err, "Unknown plan edit");
    }
    p->approved = false;
    /* A preferred original is always a nonempty file with an equal
     * content key. Neither the order nor coverage changes. */
    if (rc || op == CC_EDIT_ORIGIN)
        return rc;
    return op == CC_EDIT_RENAME ? cc_check_destinations(p, NULL, err) : cc_plan_check(p, err);
}

int cc_plan_edit(struct cc_project *p, const char *old, const char *new_name, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot edit a shared query view");
    if (!cc_valid_path(old) || (new_name && !cc_valid_path(new_name)))
        return cc_fail(err, "Invalid path");
    if (new_name && cc_under(old, new_name)) {
        return cc_fail(err, "Choose a different destination outside the selected path");
    }
    size_t spans = 0, changed = 0;
    bool previous = false;
    for (size_t i = 0; i < p->n; i++) {
        bool match = cc_under(old, p->items[i].dest);
        spans += match && !previous;
        changed += match;
        previous = match;
    }
    if (!changed)
        return cc_fail(err, "No planned destination matches");
    struct cc_delta *d = cc_remember_edit(p, new_name ? CC_EDIT_RENAME : CC_EDIT_DROP, changed, spans, err);
    if (!d)
        return -1;
    if (new_name) {
        d->from = strdup(old);
        d->to = strdup(new_name);
        if (!d->from || !d->to)
            return cc_fail(err, "Out of memory");
    }
    size_t next = 0;
    for (size_t i = 0; i < p->n; i++) {
        if (!cc_under(old, p->items[i].dest))
            continue;
        if (!next || d->spans[next - 1].first + d->spans[next - 1].length != i)
            d->spans[next++].first = i;
        d->spans[next - 1].length++;
    }
    return cc_apply_delta(p, d, err);
}

int cc_plan_swap(struct cc_project *p, bool redo, struct cc_error *err)
{
    struct cc_history *history = &p->history;
    if (redo ? history->cursor == history->count : !history->cursor)
        return cc_fail(err, "No such reversible edit");
    size_t i = redo ? history->cursor++ : --history->cursor;
    return cc_apply_delta(p, &history->edits[i], err);
}

struct preference {
    size_t index;
    uint32_t source;
    const char *path;
};

static int preference_order(const void *x, const void *y)
{
    const struct preference *a = x, *b = y;
    return a->index < b->index ? -1 : a->index > b->index;
}

static int prefer(struct cc_project *p, size_t n, struct preference *rows, struct cc_error *err)
{
    qsort(rows, n, sizeof(*rows), preference_order);
    struct cc_delta *d = cc_remember_edit(p, CC_EDIT_ORIGIN, n, n, err);
    if (!d) {
        return -1;
    }
    d->saved = cc_scratch_table(&d->saved_rows, n, sizeof(*d->saved));
    if (!d->saved) {
        return cc_fail(err, "Cannot allocate preferred originals");
    }
    d->n_spans = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i && rows[i - 1].index == rows[i].index) {
            return cc_fail(err, "Choose one original per destination");
        }
        if (!i || rows[i - 1].index + 1 != rows[i].index) {
            d->spans[d->n_spans++].first = rows[i].index;
        }
        d->spans[d->n_spans - 1].length++;
        d->saved[i].source = rows[i].source;
        d->saved[i].path = strdup(rows[i].path);
        if (!d->saved[i].path) {
            return cc_fail(err, "Cannot allocate preferred original");
        }
    }
    return cc_apply_delta(p, d, err);
}

int cc_prefer_many(struct cc_project *p, size_t n, char **args, struct cc_error *err)
{
    if (p->image || !n || n > p->n || n > SIZE_MAX / 3) {
        return cc_fail(err, "Choose a planned file and a valid origin");
    }
    struct preference *rows = calloc(n, sizeof(*rows));
    if (!rows) {
        return cc_fail(err, "Cannot allocate origin choices");
    }
    for (size_t i = 0; i < n; ++i) {
        const struct cc_selection *a = cc_destination(p, args[3 * i]);
        int source = cc_source_id(p, args[3 * i + 1]);
        const char *path = args[3 * i + 2];
        if (!a || source < 0 || !cc_valid_path(path)) {
            free(rows);
            return cc_fail(err, "Choose a planned file and a valid origin");
        }
        rows[i] = (struct preference){a - p->items, source, path};
    }
    int rc = prefer(p, n, rows, err);
    free(rows);
    return rc;
}

int cc_prefer(struct cc_project *p, const char *dest, const char *uuid, const char *path,
              struct cc_error *err)
{
    char *args[] = {(char *)dest, (char *)uuid, (char *)path};
    return cc_prefer_many(p, 1, args, err);
}

/* A catalog correction never substitutes the new key for an approval.
 * The proposal is bound to this destination and catalog snapshot. */
static int current_file(struct cc_project *p, const struct cc_selection *a, struct cc_entry *e,
                        struct cc_replacement *review, const char *token, struct cc_error *err)
{
    if (cc_lookup(p->sources[a->source].catalog, a->path, e, err) ||
        e->kind != CC_FILE || !e->verified || e->meta_flags & CC_META_PARTIAL ||
        cc_rejected(p, a->source, a->path)) {
        return cc_fail(err, "The current file is unavailable, excluded or missing required facts");
    }
    if (!cc_key_cmp(&a->key, &e->key)) {
        return cc_fail(err, "The selected file still has the planned content");
    }
    if (a->n_facts) {
        int available = cc_any_donor(p, a, NULL, err);
        if (available < 0) {
            return -1;
        }
        if (available) {
            return cc_fail(err, "An approved equivalent can still supply the original bytes");
        }
    }
    cc_hex(e->key.sha512, sizeof(e->key.sha512), review->hash);
    char *text = NULL;
    int length = asprintf(&text, "replacement1\n%s\n%s\n%s", p->snapshot, review->hash, a->dest);
    uint8_t digest[32];
    if (length < 0) {
        return cc_fail(err, "Cannot allocate a replacement review");
    }
    int rc = cc_sha256(text, (size_t)length, digest);
    free(text);
    if (rc) {
        return cc_fail(err, "Cannot bind the replacement review");
    }
    cc_hex(digest, 32, review->token);
    if (token && strcmp(review->token, token)) {
        return cc_fail(err, "The file or project changed. Review the current file again");
    }
    review->old_size = a->key.size;
    review->new_size = e->key.size;
    review->before = p->planned_bytes;
    review->mode = e->mode;
    review->mtime = e->mtime_ns;
    review->attrs = e->metadata_size;
    if (e->key.size && cc_covered(p, e, a->source)) {
        review->duplicate = p->items[p->index[cc_slot_for(p, &e->key)] - 1].dest;
    }
    uint64_t base = p->planned_bytes - a->key.size;
    if (UINT64_MAX - base < (review->duplicate ? 0 : e->key.size)) {
        return cc_fail(err, "New plan size overflows");
    }
    review->after = base + (review->duplicate ? 0 : e->key.size);
    if (!token) {
        return 0;
    }
    if (review->duplicate) {
        return cc_fail(err, "Already represented in the plan. Review removal of the outdated path");
    }
    struct cc_delta *d = cc_remember_edit(p, CC_EDIT_REPLACE, 1, 1, err);
    if (!d) {
        return -1;
    }
    d->spans[0] = (struct cc_span){a - p->items, 1};
    d->saved = cc_scratch_table(&d->saved_rows, 1, sizeof(*d->saved));
    if (!d->saved) {
        return cc_fail(err, "Cannot allocate a replacement");
    }
    *d->saved = (struct cc_selection){.source = a->source, .path = strdup(a->path),
                                     .dest = strdup(a->dest), .kind = CC_FILE, .key = e->key};
    if (!d->saved->dest || !d->saved->path) {
        return cc_fail(err, "Cannot retain replacement paths");
    }
    return cc_apply_delta(p, d, err);
}

int cc_checked_replacement(struct cc_project *p, const char *dest, const char *target,
                           const char *token, struct cc_replacement *review,
                           int (*unrecorded)(const char *, const char *, const char *, struct cc_error *),
                           struct cc_error *err)
{
    const struct cc_selection *a = cc_destination(p, dest);
    if (p->image || !a || a->kind != CC_FILE || a->source >= p->count || p->missing) {
        return cc_fail(err, "Choose an affected file with all catalogs available");
    }
    if (*p->archive) {
        if (!unrecorded)
            return cc_fail(err, "The bound archive must be checked before replacing a placement");
        if (unrecorded(target, p->archive, dest, err))
            return -1;
    }
    struct cc_entry e = {0};
    *review = (struct cc_replacement){0};
    int rc = current_file(p, a, &e, review, token, err);
    cc_entry_clear(&e);
    return rc;
}
