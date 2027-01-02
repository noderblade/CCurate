#include "approval.h"
#include "portable.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* The project registry owns the UUID. These display values are the ones
 * seen at approval, even after a later catalog relocation or rename. */
static int intern(struct cc_project *p, const struct cc_origin *o, uint32_t *id,
                  struct cc_error *err)
{
    int source = cc_source_id(p, o->uuid);
    if (source < 0 || !p->sources[source].info)
        return cc_fail(err, "Unknown source in approval");
    const char *token = p->sources[source].info->token;
    for (size_t i = p->n_stamps; i; i--) {
        struct cc_stamp *stamp = p->stamps + i - 1;
        if (stamp->source == (uint32_t)source && !strcmp(stamp->token, token)) {
            *id = i - 1;
            return 0;
        }
    }
    if (p->n_stamps >= UINT32_MAX || p->n_stamps >= SIZE_MAX / sizeof(*p->stamps))
        return cc_fail(err, "Too many approval references");
    struct cc_stamp *list = realloc(p->stamps, (p->n_stamps + 1) * sizeof(*list));
    if (!list)
        return cc_fail(err, "Cannot allocate approval references");
    p->stamps = list;
    *id = p->n_stamps;
    struct cc_stamp *stamp = list + *id;
    *stamp = (struct cc_stamp){.source = source,
                               .token = strdup(token),
                               .label = strdup(o->label),
                               .root = strdup(o->root)};
    if (!stamp->token || !stamp->label || !stamp->root) {
        free(stamp->token);
        free(stamp->label);
        free(stamp->root);
        return cc_fail(err, "Cannot retain approved source information");
    }
    p->n_stamps++;
    return 0;
}

int cc_capture(struct cc_project *p, struct cc_selection *a, struct cc_placement *item,
               struct cc_error *err)
{
    if (!item->count || item->count > UINT32_MAX)
        return cc_fail(err, "Invalid number of approved origins");
    if (item->origins[0].entry.meta_flags & CC_META_PARTIAL)
        return cc_fail(err, "Missing extended metadata for the chosen origin: %s", a->path);
    a->facts = cc_fact_rows(p, (uint32_t)item->count);
    if (!a->facts)
        return cc_fail(err, "Cannot retain approved origins. Check memory and temporary space");
    a->n_facts = item->count;
    for (size_t i = 0; i < item->count; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Approval cancelled");
        struct cc_origin *o = item->origins + i;
        struct cc_entry *e = &o->entry;
        struct cc_fact *f = &a->facts[i];
        if (e->metadata_size > UINT32_MAX)
            return cc_fail(err, "Oversized metadata in approval");
        if (intern(p, o, &f->stamp, err))
            return -1;
        if (i) {
            f->alias = e->path;
            e->path = NULL;
        }
        f->mode = e->mode;
        f->uid = e->uid;
        f->gid = e->gid;
        f->mtime_ns = e->mtime_ns;
        f->atime_ns = e->atime_ns;
        f->ctime_ns = e->ctime_ns;
        f->btime_ns = e->btime_ns;
        f->meta_flags = e->meta_flags;
        /* Freeze the output policy only when capturing a new decision.
         * Numeric IDs and every alternate donor remain in the record. */
        if (!i && cc_active_job && cc_active_job->local_owner)
            f->meta_flags |= CC_META_LOCAL_OWNER;
        f->metadata_size = e->metadata_size;
        f->metadata = e->metadata;
        e->metadata = NULL;
    }
    return 0;
}

/* Approval is immutable. A newer catalog can remove a path from the live
 * read set, but cannot add a donor, rewrite metadata or change the output.
 * The transfer still verifies every byte against the full approved key. */
int cc_approved_donor(const struct cc_project *p, const struct cc_selection *a, uint32_t index,
                      struct cc_error *err)
{
    if (cc_cancelled)
        return cc_fail(err, "Supplier check cancelled");
    if (index >= a->n_facts)
        return cc_fail(err, "Invalid approved origin");
    const struct cc_fact *f = &a->facts[index];
    const struct cc_stamp *stamp = &p->stamps[f->stamp];
    const struct cc_source *s = &p->sources[stamp->source];
    if (!s->info || cc_rejected(p, stamp->source, index ? f->alias : a->path))
        return 0;
    if (!strcmp(stamp->token, s->info->token))
        return 1;
    struct cc_entry e = {0};
    int rc = cc_lookup(s->catalog, index ? f->alias : a->path, &e, err);
    bool same = !rc && (uint32_t)e.kind == a->kind &&
                (e.kind == CC_DIR || (e.verified && !cc_key_cmp(&a->key, &e.key)));
    cc_entry_clear(&e);
    return rc < 0 ? -1 : (int)same;
}

int cc_any_donor(const struct cc_project *p, const struct cc_selection *a,
                 const struct cc_placement *attempt, struct cc_error *err)
{
    if (a->kind == CC_DIR)
        return 1; /* All data needed to create this directory is in the decision. */
    for (uint32_t j = 0; j < a->n_facts; j++) {
        if (attempt && attempt->origins[j].observed_change)
            continue;
        int available = cc_approved_donor(p, a, j, err);
        if (available)
            return available;
    }
    return 0;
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

int cc_approve_selections(struct cc_project *p, struct cc_error *err)
{
    if (!p->n || p->missing || p->image)
        return cc_fail(err, "No placements or a linked catalog is missing");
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

int cc_materialize(const struct cc_project *p, const struct cc_selection *a,
                   struct cc_placement *item, bool live, struct cc_error *err)
{
    if (a->source == CC_NO_SOURCE) {
        item->dest = a->dest;
        cc_new_folder_policy(item);
        return 0;
    }
    if (!a->n_facts)
        return cc_fail(err, "Missing approved origins: %s", a->dest);
    item->dest = a->dest;
    item->count = a->n_facts;
    for (uint32_t i = 0; i < a->n_facts; i++) {
        const struct cc_fact *f = &a->facts[i];
        const struct cc_stamp *stamp = &p->stamps[f->stamp];
        const struct cc_source *s = &p->sources[stamp->source];
        struct cc_origin *o = item->origins + i;
        if (cc_cancelled)
            return cc_fail(err, "Cancelled while resolving approved origins");
        int available = live ? cc_approved_donor(p, a, i, err) : 0;
        if (available < 0)
            return -1;
        memcpy(o->uuid, s->uuid, sizeof(o->uuid));
        o->label = stamp->label;
        o->root = stamp->root;
        o->live = available && s->online ? s->binding : NULL;
        o->pinned_root_plus_one = live ? s->pinned_root_plus_one : 0;
        o->eligible = !cc_rejected(p, stamp->source, i ? f->alias : a->path);
        o->unavailable = CC_DONOR_OFFLINE;
        if (live && !available && s->info && o->eligible)
            o->unavailable = CC_DONOR_STALE;
        else if (live && !s->online) {
            if (s->binding_error == EACCES || s->binding_error == EPERM)
                o->unavailable = CC_DONOR_ACCESS;
            else if (s->binding_error == EIO)
                o->unavailable = CC_DONOR_IO;
        }
        o->entry = (struct cc_entry){.path = i ? f->alias : a->path,
                                     .key = a->key,
                                     .kind = a->kind,
                                     .verified = a->kind == CC_FILE,
                                     .metadata = f->metadata,
                                     .metadata_size = f->metadata_size,
                                     .meta_flags = f->meta_flags,
                                     .mtime_ns = f->mtime_ns,
                                     .atime_ns = f->atime_ns,
                                     .ctime_ns = f->ctime_ns,
                                     .btime_ns = f->btime_ns,
                                     .mode = f->mode,
                                     .uid = f->uid,
                                     .gid = f->gid};
    }
    return 0;
}
