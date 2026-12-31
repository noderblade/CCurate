#include "approval.h"
#include "portable.h"
#include "job.h"
#include "ccurate/binding.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int open_sources(struct cc_project *p, bool browse, struct cc_error *err)
{
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        if (access(s->file, F_OK)) {
            p->missing = true;
            continue;
        }
        if (browse ? cc_catalog_browse(s->file, &s->catalog, err)
                   : cc_catalog_open(s->file, &s->catalog, err))
            return -1;
        s->info = cc_catalog_info(s->catalog);
        if (strcmp(s->uuid, s->info->uuid))
            return cc_fail(err, "Unexpected source at %s", s->file);
        if (strcmp(s->token, s->info->token))
            p->stale = true;
        cc_check_binding(s);
        /* Ambiguous saved bindings need a fresh explicit selection. */
        if (s->online)
            for (size_t j = 0; j < i; j++)
                if (!strcmp(p->sources[j].binding, s->binding)) {
                    p->sources[j].online = false;
                    s->online = false;
                }
    }
    if (p->missing)
        p->approved = false;
    if (cc_reconcile_approval(p, err))
        return -1;
    return cc_project_snapshot(p, p->revision, p->count, p->snapshot, err);
}

int cc_open_sources(struct cc_project *p, struct cc_error *err)
{
    return open_sources(p, false, err);
}

int cc_browse_sources(struct cc_project *p, struct cc_error *err)
{
    return open_sources(p, true, err);
}

int cc_project_snapshot(const struct cc_project *p, const char revision[37], size_t count,
                        char snapshot[65], struct cc_error *err)
{
    /* Bind review to this revision, publication set and observed mounts.
     * Layout edits alone keep the revision. Hints stay local to this job. */
    const size_t stride = 37 + sizeof(struct cc_root_hint);
    if (count > p->count || count > (SIZE_MAX - 37) / stride)
        return cc_fail(err, "Too many sources");
    size_t length = 37 + count * stride;
    char *tokens = calloc(1, length);
    if (!tokens)
        return cc_fail(err, "Cannot verify project snapshot");
    memcpy(tokens, revision, 37);
    for (size_t i = 0; i < count; i++) {
        const struct cc_source *s = &p->sources[i];
        if (!s->info)
            continue;
        char *slot = tokens + 37 + i * stride;
        memcpy(slot, s->info->token, 37);
        memcpy(slot + 37, &s->observed, sizeof(s->observed));
    }
    uint8_t digest[32];
    int rc = cc_sha256(tokens, length, digest);
    free(tokens);
    if (rc)
        return cc_fail(err, "Cannot verify project snapshot");
    cc_hex(digest, 32, snapshot);
    return 0;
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
    d->saved = calloc(1, sizeof(*d->saved));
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

int cc_plan_replace(struct cc_project *p, const char *dest, const char *target, const char *token,
                    struct cc_replacement *review, struct cc_error *err)
{
    const struct cc_selection *a = cc_destination(p, dest);
    if (p->image || !a || a->kind != CC_FILE || a->source >= p->count || p->missing) {
        return cc_fail(err, "Choose an affected file with all catalogs available");
    }
    if (*p->archive && cc_unrecorded(target, p->archive, dest, err)) {
        return -1;
    }
    struct cc_entry e = {0};
    *review = (struct cc_replacement){0};
    int rc = current_file(p, a, &e, review, token, err);
    cc_entry_clear(&e);
    return rc;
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
    d->saved = calloc(n, sizeof(*d->saved));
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

void cc_drop_placement(struct cc_placement *item)
{
    for (size_t i = 0; i < item->count; i++)
        cc_entry_clear(&item->origins[i].entry);
    free(item->origins);
    *item = (struct cc_placement){0};
}

static int matching_origins(struct cc_project *p, const struct cc_key *key,
                            struct cc_placement *item, uint64_t *paths, uint64_t *sources,
                            struct cc_row_sources *labels, struct cc_error *err)
{
    *paths = *sources = 0;
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        if (!s->catalog)
            continue;
        struct cc_group g = {0};
        int rc = cc_find(s->catalog, key, &g, err);
        if (rc < 0)
            return -1;
        if (rc)
            continue;
        if (labels && labels->count < CC_ROW_SOURCES) {
            labels->index[labels->count++] = (uint32_t)i;
        }
        (*sources)++;
        *paths += g.count;
        if (!item)
            continue;
        if (*paths > SIZE_MAX / sizeof(*item->origins))
            return cc_fail(err, "Too many origins");
        struct cc_origin *list = realloc(item->origins, *paths * sizeof(*list));
        if (!list)
            return cc_fail(err, "Out of memory");
        item->origins = list;
        for (uint64_t nth = 0; nth < g.count; nth++) {
            if (cc_cancelled)
                return cc_fail(err, "Origin lookup cancelled");
            uint64_t row;
            struct cc_origin *o = list + item->count++;
            *o = (struct cc_origin){.root = (char *)s->info->root,
                                    .label = (char *)s->info->label,
                                    .live = s->online ? s->binding : NULL,
                                    .eligible = true};
            memcpy(o->uuid, s->uuid, 37);
            if (cc_occurrence(s->catalog, &g, nth, &row, err) ||
                cc_row(s->catalog, row, &o->entry, err) || !o->entry.verified ||
                cc_key_cmp(&o->entry.key, key))
                return cc_fail(err, "Inconsistent occurrence list");
        }
    }
    return 0;
}

int cc_matches(struct cc_project *p, const struct cc_key *key, struct cc_placement *item,
               uint64_t *paths, uint64_t *sources, struct cc_error *err)
{
    return matching_origins(p, key, item, paths, sources, NULL, err);
}

int cc_matching_sources(struct cc_project *p, const struct cc_key *key, uint64_t *paths,
                        uint64_t *sources, struct cc_row_sources *labels, struct cc_error *err)
{
    if (labels) {
        labels->count = 0;
    }
    return matching_origins(p, key, NULL, paths, sources, labels, err);
}

static int resolve(struct cc_project *p, struct cc_selection *a, struct cc_placement *item,
                   struct cc_error *err)
{
    if (cc_rejected(p, a->source, a->path))
        return cc_fail(err, "Review rejected origin: %s", a->path);
    struct cc_source *s = p->sources + a->source;
    item->dest = a->dest;
    if (a->kind == CC_FILE && a->key.size) {
        uint64_t paths, sources;
        if (cc_matches(p, &a->key, item, &paths, &sources, err))
            return -1;
        for (size_t i = 0; i < item->count; i++) {
            struct cc_origin *o = item->origins + i;
            if (!strcmp(o->uuid, s->uuid) && !strcmp(o->entry.path, a->path)) {
                struct cc_origin first = item->origins[0];
                item->origins[0] = *o;
                *o = first;
                return 0;
            }
        }
    } else {
        item->origins = calloc(1, sizeof(*item->origins));
        if (!item->origins)
            return cc_fail(err, "Out of memory");
        item->count = 1;
        struct cc_origin *o = item->origins;
        memcpy(o->uuid, s->uuid, 37);
        o->label = (char *)s->info->label;
        o->root = (char *)s->info->root;
        o->live = s->online ? s->binding : NULL;
        o->eligible = true;
        if (!cc_lookup(s->catalog, a->path, &o->entry, err) && a->kind == (uint32_t)o->entry.kind &&
            (a->kind == CC_DIR || (o->entry.verified && !cc_key_cmp(&o->entry.key, &a->key))))
            return 0;
    }
    return cc_fail(err, "Review required: chosen origin missing or changed: %s", a->path);
}

struct publication {
    struct cc_project *project;
    const char *file;
    struct cc_local_job local;
};

static void save_checkpoint(const struct cc_checkpoint *counts, void *ctx)
{
    struct publication *pub = ctx;
    cc_save_checkpoint(&pub->local, counts);
}

static int bind_target(const char *uuid, void *context, struct cc_error *err)
{
    struct publication *pub = context;
    struct cc_project *p = pub->project;
    if (*p->archive)
        return strcmp(uuid, p->archive) ? cc_fail(err, "Unexpected archive identity") : 0;
    memcpy(p->archive, uuid, 37);
    if (cc_uuid(p->revision, err))
        return -1;
    return cc_project_store(pub->file, p, false, err);
}

/* Update the binding only for the exact publication produced by this job.
 * Frozen donor facts keep their original tokens and metadata. */
static int corrected_source(struct cc_source *s, const char *published, struct cc_error *err)
{
    struct cc_catalog *catalog;
    if (cc_catalog_open(s->file, &catalog, err)) {
        return -1;
    }
    const struct cc_info *info = cc_catalog_info(catalog);
    if (strcmp(info->uuid, s->uuid) || strcmp(info->token, published)) {
        cc_catalog_close(catalog);
        return cc_fail(err, "Catalog replaced during donor correction. Review the source");
    }
    cc_catalog_close(s->catalog);
    s->catalog = catalog;
    s->info = info;
    memcpy(s->token, published, 37);
    return 0;
}

/* Never reinterpret a missing mount as a complete source inventory. Correct
 * only the specific donor paths for which the reader observed a discrepancy. */
static int correct_donors(struct cc_project *p, const char *file, struct cc_placement *items,
                          struct cc_error *err)
{
    struct observed {
        const char **paths;
        size_t n, cap;
    };
    struct observed *sources = calloc(p->count, sizeof(*sources));
    if (!sources && p->count)
        return cc_fail(err, "Out of memory while reconciling sources");
    int rc = 0;
    for (size_t i = 0; i < p->n; i++) {
        for (size_t j = 0; j < items[i].count; j++) {
            struct cc_origin *o = items[i].origins + j;
            if (!o->observed_change)
                continue;
            int id = cc_source_id(p, o->uuid);
            if (id < 0)
                continue;
            struct observed *list = sources + id;
            if (list->n == list->cap) {
                size_t cap = list->cap ? 2 * list->cap : 8;
                const char **next = realloc(list->paths, cap * sizeof(*next));
                if (!next) {
                    rc = cc_fail(err, "Cannot collect changed source paths");
                    goto done;
                }
                list->cap = cap;
                list->paths = next;
            }
            list->paths[list->n++] = o->entry.path;
        }
    }
    bool changed = false;
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        struct observed *list = sources + i;
        if (!list->n || !s->online)
            continue;
        struct cc_error problem = {0};
        char published[37];
        if (cc_correct_bound(s, list->paths, list->n, published, &problem) ||
            (*published && corrected_source(s, published, &problem))) {
            rc = cc_fail(err, "Review source %s before resuming: %s", s->uuid, problem.message);
        } else if (*published) {
            changed = true;
        }
    }
    if (!rc && changed) {
        /* The approved plan and its revision are unchanged. The new
         * catalog tokens independently invalidate pending review snapshots. */
        struct cc_error problem = {0};
        if (cc_decision_prune(p, &problem) || cc_project_store(file, p, false, &problem)) {
            rc = cc_fail(err, "Review corrected catalogs before resuming. %s", problem.message);
        }
    }
done:
    for (size_t i = 0; i < p->count; i++)
        free(sources[i].paths);
    free(sources);
    return rc;
}

/* One origin span for the complete batch. A plan with millions of placements
 * should not need millions of individual allocations just to stage inputs. */
static struct cc_placement *placements(struct cc_project *p, bool live, struct cc_error *err)
{
    size_t count = 0;
    for (size_t i = 0; i < p->n; i++) {
        size_t slots = p->items[i].source == CC_NO_SOURCE ? 1 : p->items[i].n_facts;
        if (!slots || slots > SIZE_MAX - count) {
            cc_fail(err, "Invalid approved origin count");
            return NULL;
        }
        count += slots;
    }
    struct cc_placement *items = calloc(p->n, sizeof(*items));
    struct cc_origin *origins = calloc(count, sizeof(*origins));
    if (!items || !origins) {
        free(items);
        free(origins);
        cc_fail(err, "Cannot allocate approved placements");
        return NULL;
    }
    size_t first = 0;
    for (size_t i = 0; i < p->n; i++) {
        items[i].origins = origins + first;
        if (cc_materialize(p, &p->items[i], items + i, live, err)) {
            free(origins);
            free(items);
            return NULL;
        }
        first += items[i].count ? items[i].count : 1;
    }
    return items;
}

int cc_plan_status(struct cc_project *p, const char *target, int fd, uint64_t offset,
                   uint64_t limit, struct cc_error *err)
{
    if (!p->n || !p->approved || !*p->archive)
        return cc_fail(err, "Select a bound archive and a saved, approved plan");
    struct cc_placement *items = placements(p, false, err);
    if (!items)
        return -1;
    int rc = cc_migration_status(target, items, p->n, p->archive, fd, offset, limit,
                                 cc_output(), err);
    free(items[0].origins);
    free(items);
    return rc;
}

int cc_plan_verify(struct cc_project *p, const char *target, int fd, struct cc_migration *report,
                   struct cc_error *err)
{
    if (!p->n || !p->approved || !*p->archive)
        return cc_fail(err, "Select a bound archive and a saved, approved plan");
    /* Compare the exact frozen decision. Source catalogs and donor mounts
     * may have moved or changed since the copy. Neither is required here. */
    struct cc_placement *items = placements(p, false, err);
    if (!items)
        return -1;
    int rc = cc_verify_migration(target, items, p->n, p->archive, fd, report, err);
    free(items[0].origins);
    free(items);
    return rc;
}

/* Both offline review and approval capture facts on a private project.
 * Review discards its image and can therefore list several failing rows. */
int cc_prepare_selection(struct cc_project *p, struct cc_selection *a, struct cc_error *err)
{
    if (cc_cancelled || p->image || p->missing) {
        return cc_fail(err, "Approval cancelled or a catalog is unavailable");
    }
    if (a->source == CC_NO_SOURCE) {
        return 0;
    }
    if (a->n_facts) {
        int available = cc_any_donor(p, a, NULL, err);
        if (available < 0) {
            return -1;
        }
        return available ? 0 : cc_fail(err, "Review changed input for %s", a->dest);
    }
    struct cc_placement item = {0};
    int bad = resolve(p, a, &item, err) || cc_capture(p, a, &item, err);
    cc_drop_placement(&item);
    return bad ? -1 : 0;
}

int cc_plan_run(struct cc_project *p, const struct cc_target *target, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot execute a shared query view");
    if (!p->n || p->missing)
        return cc_fail(err, "No placements or a linked catalog is missing");
    if (target && !p->approved)
        return cc_fail(err, "Review and approve the current plan first");
    if (!target) {
        /* Recapture only decisions that the user changed. In particular,
         * a second approval must not rewrite already executed provenance. */
        for (size_t i = 0; i < p->n; i++) {
            if (cc_prepare_selection(p, p->items + i, err)) {
                return -1;
            }
        }
        /* Approving frozen placements does not verify a newer shared
         * catalog against this project's saved mount observations. */
        p->approved = true;
        return 0;
    }
    struct cc_placement *items = placements(p, true, err);
    if (!items)
        return -1;
    int rc = 0;
    if (target->execute) {
        struct publication pub = {.project = p, .file = target->file,
                                  .local = {.project = p, .target = target, .directory = -1}};
        rc = cc_execute_tracked(target->root, items, p->n, target->expected, target->fd, bind_target,
                                save_checkpoint, &pub, err);
        if (pub.local.directory >= 0) {
            close(pub.local.directory);
        }
        if (correct_donors(p, target->file, items, err)) {
            /* The new archive binding may already have published a revision.
             * Reuse its checksum when revoking approval after a failed correction. */
            struct cc_project stale = {0};
            struct cc_error problem = {0};
            rc = -1;
            int bad = cc_project_read(target->file, &stale, &problem);
            if (!bad && strcmp(stale.revision, p->revision))
                bad = cc_fail(&problem, "Project changed");
            stale.approved = false;
            if (bad || cc_uuid(stale.revision, &problem) ||
                cc_project_store(target->file, &stale, false, &problem))
                cc_fail(
                    err,
                    "Review sources and the project before retrying. Failed to revoke approval: %s",
                    *problem.message ? problem.message : "Project changed");
            cc_project_close(&stale);
        } else if (rc == 2) {
            for (size_t i = 0; i < p->n; i++) {
                if (!items[i].origins->waiting)
                    continue;
                int available = cc_any_donor(p, p->items + i, items + i, err);
                if (available < 0) {
                    rc = -1;
                    break;
                }
                if (!available) {
                    cc_fail(err, "Review changed input for %s. No approved donor remains",
                            items[i].dest);
                    break;
                }
            }
        }
    } else
        rc = cc_preflight_bound(target->root, items, p->n, target->expected, target->fd, err);
    free(items[0].origins);
    free(items);
    return rc;
}
