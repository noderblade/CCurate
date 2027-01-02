#include "ccurate/project.h"
#include "internal.h"
#include "maintenance_internal.h"
#include "coverage.h"
#include "ccurate/embedded.h"

#ifndef _WIN32
#include "../session/usage_index.h"

/* Count nonempty bytes once per exact key. Names, including empty markers,
 * are source-specific. Live verification never opens a source path. */
struct cursor {
    struct cc_source *source;
    struct cc_group current;
    bool valid;
    /* A local ordinal only indexes the result of a full digest merge in
     * this particular publication. It is never compared across sources. */
    const struct cc_operation **hits;
};

struct alias {
    const struct cc_operation *op;
    const struct cc_origin *origin;
    bool seen;
};

struct comparison {
    struct cc_book book;
    struct cc_archive_total totals[CC_DIFF_CATEGORIES];
    const struct cc_operation **files;
    struct alias *aliases;
    struct cursor *cursors;
    size_t files_count, aliases_count, sources, missing;
    bool incomplete, live, unverified;
    bool *unreadable;
    FILE *page;
    struct cc_usage_index *index;
    uint64_t offset, limit;
};

static void field(FILE *out, const char *text)
{
    while (text && *text) {
        unsigned char c = *text++;
        if (c < 32 || c >= 127 || c == '%')
            fprintf(out, "%%%02X", c);
        else
            fputc(c, out);
    }
}

static int record(struct comparison *c, enum cc_archive_category kind, const char *uuid, const char *path,
                  const char *dest, uint64_t size, struct cc_error *err)
{
    struct cc_archive_total *total = &c->totals[kind];
    if (total->records == UINT64_MAX || size > UINT64_MAX - total->bytes)
        return cc_fail(err, "Archive comparison totals overflow");
    total->records++;
    total->bytes += size;
    if (kind == CC_DIFF_COVERED || kind == CC_DIFF_UNCONFIRMED || kind == CC_DIFF_LIVE_OK)
        return 0;
    if (c->index)
        return cc_usage_index_diff(c->index, kind, uuid, path, dest, size, err);
    if (!c->limit)
        return 0;
    if (c->offset) {
        c->offset--;
        return 0;
    }
    fprintf(c->page, "diff\t%s\t%s\t", cc_archive_category_key(kind), uuid);
    field(c->page, path);
    fputc('\t', c->page);
    field(c->page, dest);
    fprintf(c->page, "\t%" PRIu64 "\n", size);
    c->limit--;
    return ferror(c->page) ? cc_fail(err, "Cannot build archive comparison page") : 0;
}

static int from_archive(struct comparison *c, enum cc_archive_category kind, const struct cc_operation *op,
                        struct cc_error *err)
{
    const struct cc_origin *o = op->item.origins;
    uint64_t size = o->entry.kind == CC_FILE ? o->entry.key.size : 0;
    return record(c, kind, o->uuid, o->entry.path, op->item.dest, size, err);
}

static const struct cc_key *content(const struct cc_operation *op)
{
    return &op->item.origins->entry.key;
}

static int compare_file(const void *x, const void *y)
{
    const struct cc_operation *const *a = x, *const *b = y;
    return cc_key_cmp(content(*a), content(*b));
}

static int compare_alias(const void *x, const void *y)
{
    const struct alias *a = x, *b = y;
    int rc = strcmp(a->origin->uuid, b->origin->uuid);
    return rc ? rc : strcmp(a->origin->entry.path, b->origin->entry.path);
}

/* A failed output remains available for name and metadata comparisons.
 * It cannot establish current coverage or evidence of an archive-only key.
 * A metadata issue after a stable payload read preserves byte coverage. */
static bool unchecked(const struct comparison *c, const struct cc_operation *op)
{
    return c->live && c->unreadable[op - c->book.ops];
}

static int verify_output(struct comparison *c, size_t i, struct cc_error *err)
{
    static const enum cc_archive_category outcomes[CC_CHECK_REASONS] = {
        [CC_CHECK_OK] = CC_DIFF_LIVE_OK,
        [CC_CHECK_PENDING] = CC_DIFF_PENDING,
        [CC_CHECK_ACCESS] = CC_DIFF_LIVE_ACCESS,
        [CC_CHECK_BYTES] = CC_DIFF_LIVE_BYTES,
        [CC_CHECK_METADATA] = CC_DIFF_LIVE_METADATA,
        [CC_CHECK_UNSTABLE] = CC_DIFF_LIVE_UNSTABLE};
    const struct cc_operation *op = c->book.ops + i;
    const struct cc_entry *entry = &op->item.origins->entry;
    struct cc_error issue = {0};
    enum cc_check_reason reason;
    if (!(i % 100) || entry->key.size >= (1u << 25)) {
        if (cc_snapshot_check(&c->book, err))
            return -1;
        cc_progress("Verifying archive output %zu of %zu.\n", i + 1, c->book.count);
    }
    cc_verify_observation(c->book.root, op->item.dest, entry, true, &reason, &issue);
    if (cc_cancelled)
        return cc_fail(err, "Archive comparison cancelled");
    c->unreadable[i] = reason != CC_CHECK_OK && reason != CC_CHECK_METADATA;
    return from_archive(c, outcomes[reason], op, err);
}

static int index_ledger(struct comparison *c, struct cc_error *err)
{
    size_t count = 0;
    for (size_t i = 0; i < c->book.count; i++) {
        const struct cc_operation *op = c->book.ops + i;
        if (op->item.count > SIZE_MAX - count)
            return cc_fail(err, "Too many archive aliases");
        count += op->item.count;
    }
    c->files = calloc(c->book.count ? c->book.count : 1, sizeof(*c->files));
    c->aliases = calloc(count ? count : 1, sizeof(*c->aliases));
    if (c->live)
        c->unreadable = calloc(c->book.count ? c->book.count : 1, sizeof(*c->unreadable));
    if (!c->files || !c->aliases || (c->live && !c->unreadable))
        return cc_fail(err, "Cannot allocate archive indexes");
    for (size_t i = 0; i < c->book.count; i++) {
        const struct cc_operation *op = c->book.ops + i;
        if (cc_cancelled)
            return cc_fail(err, "Archive comparison cancelled");
        if (op->state != CC_COMPLETE) {
            if (from_archive(c, CC_DIFF_PENDING, op, err))
                return -1;
            continue;
        }
        if (c->live && verify_output(c, i, err))
            return -1;
        const struct cc_entry *first = &op->item.origins->entry;
        if (first->kind == CC_FILE && first->key.size)
            c->files[c->files_count++] = op;
        for (size_t j = 0; j < op->item.count; j++)
            c->aliases[c->aliases_count++] = (struct alias){op, op->item.origins + j, false};
    }
    qsort(c->files, c->files_count, sizeof(*c->files), compare_file);
    qsort(c->aliases, c->aliases_count, sizeof(*c->aliases), compare_alias);
    for (size_t i = 1; i < c->aliases_count; i++) {
        const struct alias *a = c->aliases + i;
        if (!compare_alias(a - 1, a) && !cc_same_record(&a[-1].origin->entry, &a->origin->entry))
            return cc_fail(err, "Contradictory archive facts for %s", a->origin->entry.path);
    }
    return 0;
}

static int advance(struct cursor *s, uint64_t index, struct cc_error *err)
{
    s->valid = index < s->source->info->groups;
    return s->valid ? cc_group(s->source->catalog, index, &s->current, err) : 0;
}

static int prepare(struct comparison *c, struct cc_project *p, struct cc_error *err)
{
    c->cursors = calloc(p->count ? p->count : 1, sizeof(*c->cursors));
    if (!c->cursors)
        return cc_fail(err, "Cannot allocate catalog cursors");
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        if (!s->catalog || !s->info) {
            c->missing++;
            c->incomplete = true;
            if (record(c, CC_DIFF_UNKNOWN, s->uuid, NULL, NULL, 0, err))
                return -1;
            continue;
        }
        if (s->info->unverified)
            c->incomplete = c->unverified = true;
        struct cursor *cursor = c->cursors + c->sources++;
        cursor->source = s;
        if (advance(cursor, 0, err))
            return -1;
    }
    return 0;
}

/* Stream each digest table in order. Resolve a representative occurrence
 * for each indexed difference or for the requested CLI page. */
static int compare_groups(struct comparison *c, struct cc_error *err)
{
    size_t position = 0;
    for (;;) {
        if (cc_cancelled)
            return cc_fail(err, "Archive comparison cancelled");
        struct cursor *first = NULL;
        for (size_t i = 0; i < c->sources; i++) {
            struct cursor *s = c->cursors + i;
            if (s->valid && (!first || cc_key_cmp(&s->current.key, &first->current.key) < 0))
                first = s;
        }
        const struct cc_operation *op = position < c->files_count ? c->files[position] : NULL;
        if (!first && !op)
            return 0;
        int cmp = !first ? 1 : !op ? -1 : cc_key_cmp(&first->current.key, content(op));
        if (cmp > 0) {
            if (!unchecked(c, op) &&
                from_archive(c, c->incomplete ? CC_DIFF_UNKNOWN : CC_DIFF_ARCHIVE_ONLY, op, err))
                return -1;
            position++;
            continue;
        }
        struct cc_key key = first->current.key;
        struct cc_entry e = {0};
        struct cc_source *src = first->source;
        if (cmp < 0 && (c->index || (!c->offset && c->limit))) {
            uint64_t row;
            if (cc_occurrence(src->catalog, &first->current, 0, &row, err) ||
                cc_row_meta(src->catalog, row, &e, err))
                return -1;
        }
        enum cc_archive_category status = cmp ? CC_DIFF_NEW_CONTENT :
                                          unchecked(c, op) ? CC_DIFF_UNCONFIRMED : CC_DIFF_COVERED;
        int rc = record(c, status, src->uuid, e.path, NULL, key.size, err);
        cc_entry_clear(&e);
        if (rc)
            return -1;
        for (size_t i = 0; i < c->sources; i++) {
            struct cursor *s = c->cursors + i;
            if (!s->valid || cc_key_cmp(&s->current.key, &key))
                continue;
            if (!cmp) {
                if (!s->hits) {
                    s->hits = calloc(s->source->info->groups, sizeof(*s->hits));
                    if (!s->hits)
                        return cc_fail(err, "Cannot index catalog coverage");
                }
                s->hits[s->current.index] = op;
            }
            if (advance(s, s->current.index + 1, err))
                return -1;
        }
        if (!cmp)
            position++;
    }
}

static bool metadata_equal(const struct cc_entry *a, const struct cc_entry *b)
{
    /* A read may touch atime, which alone is not a curation difference. */
    return a->mode == b->mode && a->uid == b->uid && a->gid == b->gid &&
           a->mtime_ns == b->mtime_ns && a->ctime_ns == b->ctime_ns && a->btime_ns == b->btime_ns &&
           a->metadata_size == b->metadata_size &&
           (!a->metadata_size || !memcmp(a->metadata, b->metadata, a->metadata_size));
}

/* Coverage reuses the archive comparison indexes but verifies only the
 * outputs that could satisfy this scope. Remember one result per output,
 * even when a thousand original names share its bytes. */
struct cc_coverage_proof {
    struct comparison index;
    struct cc_coverage_page *page;
    size_t reads;
};

int cc_proof_open(struct cc_coverage_proof **out, const char *target,
                  struct cc_coverage_page *page, struct cc_error *err)
{
    struct cc_coverage_proof *proof = calloc(1, sizeof(*proof));
    if (!proof)
        return cc_fail(err, "Cannot allocate archive coverage");
    *out = proof;
    proof->page = page;
    struct cc_book *book = &proof->index.book;
    if (cc_book_snapshot(book, target, err))
        return -1;
    if (book->root < 0)
        return cc_fail(err, "Select a live archive root to verify coverage");
    if (index_ledger(&proof->index, err))
        return -1;
    memcpy(page->archive_id, book->uuid, sizeof(page->archive_id));
    page->archive = true;
    const struct cc_coverage_evidence *prior = page->prior;
    if (prior) {
        if (prior->count != book->count || strcmp(prior->uuid, book->uuid) ||
            memcmp(prior->digest, book->digest, sizeof(book->digest)))
            return cc_fail(err, "Archive changed. Calculate coverage again");
        return 0;
    }
    if (book->count > SIZE_MAX - sizeof(*page->observed) ||
        !(page->observed = calloc(1, sizeof(*page->observed) + book->count)))
        return cc_fail(err, "Cannot allocate coverage observations");
    page->observed->count = book->count;
    memcpy(page->observed->uuid, book->uuid, sizeof(book->uuid));
    memcpy(page->observed->digest, book->digest, sizeof(book->digest));
    return 0;
}

static int observe(struct cc_coverage_proof *proof, const struct cc_operation *op,
                   enum cc_check_reason *result, struct cc_error *err)
{
    struct cc_book *book = &proof->index.book;
    size_t id = op - book->ops;
    struct cc_coverage_page *page = proof->page;
    uint8_t saved = page->prior ? page->prior->outcomes[id] : page->observed->outcomes[id];
    if (saved) {
        *result = saved - 1;
        return 0;
    }
    if (page->prior)
        return cc_fail(err, "Archive coverage scope changed. Calculate again");
    if (!(proof->reads++ % 100) || op->item.origins->entry.key.size >= (1u << 25)) {
        if (cc_snapshot_check(book, err))
            return -1;
        cc_progress("Verifying archive coverage    /    %zu outputs checked", proof->reads - 1);
    }
    struct cc_error ignored = {0};
    cc_verify_observation(book->root, op->item.dest, &op->item.origins->entry, true, result,
                          &ignored);
    if (cc_cancelled)
        return cc_fail(err, "Archive coverage cancelled");
    page->observed->outcomes[id] = *result + 1;
    return 0;
}

int cc_proof_content(struct cc_coverage_proof *proof, const struct cc_key *key, bool *verified,
                     struct cc_error *err)
{
    const struct comparison *c = &proof->index;
    size_t lo = 0, hi = c->files_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (cc_key_cmp(content(c->files[mid]), key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    *verified = false;
    for (; lo < c->files_count && !cc_key_cmp(content(c->files[lo]), key); ++lo) {
        enum cc_check_reason result;
        if (observe(proof, c->files[lo], &result, err))
            return -1;
        if (result == CC_CHECK_OK || result == CC_CHECK_METADATA) {
            *verified = true;
            break;
        }
    }
    return 0;
}

int cc_proof_origin(struct cc_coverage_proof *proof, const char *uuid, const struct cc_entry *row,
                    bool *name, bool *complete, struct cc_error *err)
{
    const struct comparison *c = &proof->index;
    struct cc_origin original = {.entry.path = row->path};
    memcpy(original.uuid, uuid, sizeof(original.uuid));
    struct alias key = {.origin = &original};
    const struct alias *a = bsearch(&key, c->aliases, c->aliases_count, sizeof(*a), compare_alias);
    *name = false;
    *complete = false;
    if (!a)
        return 0;
    while (a > c->aliases && !compare_alias(a - 1, &key))
        --a;
    for (; a < c->aliases + c->aliases_count && !compare_alias(a, &key); ++a) {
        const struct cc_entry *prior = &a->origin->entry;
        if (prior->kind != row->kind || (row->kind == CC_FILE && cc_key_cmp(&prior->key, &row->key)))
            continue;
        enum cc_check_reason result;
        if (observe(proof, a->op, &result, err))
            return -1;
        if (result != CC_CHECK_OK && result != CC_CHECK_METADATA)
            continue;
        *name = true;
        if (result == CC_CHECK_OK && !(prior->meta_flags & CC_META_INCOMPLETE) &&
            metadata_equal(row, prior)) {
            *complete = true;
            break;
        }
    }
    return 0;
}

int cc_proof_close(struct cc_coverage_proof *proof, struct cc_error *err)
{
    if (!proof)
        return 0;
    struct comparison *c = &proof->index;
    int rc = err ? cc_snapshot_check(&c->book, err) : 0;
    free(c->aliases);
    free(c->files);
    cc_book_close(&c->book);
    free(proof);
    return rc;
}

static int compare_row(struct comparison *c, struct cursor *s, uint64_t row,
                       const struct cc_entry *e, struct cc_error *err)
{
    const char *uuid = s->source->uuid;
    uint64_t size = e->kind == CC_FILE ? e->key.size : 0;
    if ((e->kind == CC_FILE && !e->verified) || (e->kind != CC_FILE && e->kind != CC_DIR))
        return record(c, CC_DIFF_UNKNOWN, uuid, e->path, NULL, size, err);
    const struct cc_operation *match = NULL;
    if (size) {
        uint32_t group;
        if (cc_group_ref(s->source->catalog, row, &group, err))
            return -1;
        if (!s->hits || !(match = s->hits[group]))
            return 0;
        if (content(match)->size != size)
            return cc_fail(err, "Catalog group length differs for %s", e->path);
    }
    struct cc_origin original = {.entry.path = e->path};
    memcpy(original.uuid, uuid, sizeof(original.uuid));
    struct alias key = {.origin = &original};
    struct alias *a = bsearch(&key, c->aliases, c->aliases_count, sizeof(*a), compare_alias);
    if (!a || (match && a->op != match) || a->origin->entry.kind != e->kind ||
        (!size && a->origin->entry.key.size)) {
        return record(c, size ? CC_DIFF_NEW_NAME : CC_DIFF_NEW_MARKER, uuid, e->path,
                      match ? match->item.dest : NULL, size, err);
    }
    a->seen = true;
    const struct cc_entry *prior = &a->origin->entry;
    if ((prior->meta_flags | e->meta_flags) & CC_META_PARTIAL)
        return record(c, CC_DIFF_UNKNOWN, uuid, e->path, a->op->item.dest, size, err);
    if (!metadata_equal(e, prior))
        return record(c, CC_DIFF_METADATA, uuid, e->path, a->op->item.dest, size, err);
    return 0;
}

static int compare_names(struct comparison *c, struct cc_error *err)
{
    for (size_t i = 0; i < c->sources; i++) {
        struct cursor *s = c->cursors + i;
        for (uint64_t row = 0; row < s->source->info->rows; row++) {
            if (cc_cancelled)
                return cc_fail(err, "Archive comparison cancelled");
            if (!(row % 100000))
                cc_progress("Comparing source %zu of %zu, row %" PRIu64 " of %" PRIu64 ".\n", i + 1,
                            c->sources, row, s->source->info->rows);
            struct cc_entry e;
            if (cc_row_meta(s->source->catalog, row, &e, err))
                return -1;
            int rc = compare_row(c, s, row, &e, err);
            cc_entry_clear(&e);
            if (rc)
                return -1;
        }
        free(s->hits);
        s->hits = NULL;
    }
    for (size_t i = 0; i < c->aliases_count;) {
        const struct alias *a = c->aliases + i++;
        const struct cc_entry *e = &a->origin->entry;
        if (e->kind == CC_FILE && e->key.size)
            continue;
        bool seen = a->seen;
        const struct cc_operation *marker = unchecked(c, a->op) ? NULL : a->op;
        while (i < c->aliases_count && !compare_alias(a, c->aliases + i)) {
            seen |= c->aliases[i].seen;
            if (!marker && !unchecked(c, c->aliases[i].op))
                marker = c->aliases[i].op;
            i++;
        }
        if (marker && !seen &&
            record(c, c->incomplete ? CC_DIFF_UNKNOWN : CC_DIFF_ARCHIVE_MARKER,
                   a->origin->uuid, e->path, marker->item.dest, 0, err))
            return -1;
    }
    return 0;
}

int cc_compare_archive(struct cc_project *p, const char *target, uint64_t offset, uint64_t limit,
                       bool live, FILE *out, struct cc_error *err)
{
    if (!p || !out || !p->count)
        return cc_fail(err, "Choose a project with source catalogs");
    char *page = NULL;
    size_t bytes = 0;
    struct comparison c = {.offset = offset, .limit = limit, .live = live};
    int rc = cc_book_snapshot(&c.book, target, err);
    if (!rc && live && c.book.root < 0)
        rc = cc_fail(err, "Choose an active archive root for live comparison");
    struct cc_maintenance_reply *reply = cc_maintenance();
    if (!rc && cc_active_job && (cc_active_job->index_usage || reply)) {
        c.index = cc_usage_index_new(err);
        if (!c.index)
            rc = -1;
    } else if (!rc && !(c.page = open_memstream(&page, &bytes)))
        rc = cc_fail(err, "Cannot create archive comparison page");
    if (!rc && (index_ledger(&c, err) || prepare(&c, p, err) || compare_groups(&c, err) ||
                compare_names(&c, err) || cc_snapshot_check(&c.book, err)))
        rc = -1;
    if (c.page && fclose(c.page))
        rc = cc_fail(err, "Cannot finish archive comparison page");
    if (!rc && cc_cancelled)
        rc = cc_fail(err, "Archive comparison cancelled");
    if (!rc && reply) {
        reply->target = strdup(target);
        if (!reply->target)
            rc = cc_fail(err, "Cannot retain archive comparison target");
        reply->kind = CC_MAINT_COMPARE;
        memcpy(reply->uuid, c.book.uuid, sizeof(reply->uuid));
        memcpy(reply->digest, c.book.digest, sizeof(reply->digest));
        memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
        reply->comparison.live = live;
        reply->comparison.missing = c.missing;
        reply->comparison.unverified = c.unverified;
        reply->comparison.differences = cc_usage_index_count(c.index);
        memcpy(reply->comparison.totals, c.totals, sizeof(c.totals));
    } else if (!rc) {
        fprintf(out, "archive\t%s\t%s\t%zu\n", c.book.uuid, live ? "live" : "ledger-only",
                c.missing);
        for (size_t i = 0; i < (live ? CC_DIFF_CATEGORIES : CC_DIFF_UNCONFIRMED); i++)
            fprintf(out, "%s\t%" PRIu64 "\t%" PRIu64 "\n", cc_archive_category_key(i),
                    c.totals[i].records, c.totals[i].bytes);
        if ((bytes && fwrite(page, 1, bytes, out) != bytes) || fflush(out) || ferror(out))
            rc = cc_fail(err, "Cannot write archive comparison");
    }
    if (!rc && c.index)
        cc_active_job->usage_index = c.index;
    else if (c.index)
        cc_usage_index_free(c.index);
    free(page);
    for (size_t i = 0; i < c.sources; i++)
        free(c.cursors[i].hits);
    free(c.cursors);
    free(c.aliases);
    free(c.files);
    free(c.unreadable);
    cc_book_close(&c.book);
    return rc;
}
#else
int cc_compare_archive(struct cc_project *p, const char *target, uint64_t offset, uint64_t limit,
                       bool live, FILE *out, struct cc_error *err)
{
    (void)p;
    (void)target;
    (void)live;
    (void)offset;
    (void)limit;
    (void)out;
    return cc_fail(err, "Windows archive comparison unavailable");
}
#endif
