#include "approval.h"
#include "decisions.h"
#include <stdlib.h>
#include <string.h>

void cc_drop_facts(struct cc_selection *a)
{
    for (uint32_t i = 0; i < a->n_facts; i++) {
        free(a->facts[i].alias);
        free(a->facts[i].metadata);
    }
    free(a->facts);
    a->facts = NULL;
    a->n_facts = 0;
}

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
    a->facts = calloc(item->count, sizeof(*a->facts));
    if (!a->facts)
        return cc_fail(err, "Cannot retain approved origins");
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
        f->metadata_size = e->metadata_size;
        f->metadata = e->metadata;
        e->metadata = NULL;
    }
    return 0;
}

/* The same ordering used for output conflicts puts all descendants of
 * each rule immediately after it. Once redundant children are removed,
 * at most one preceding rule can cover the candidate. */
static int rule_order(const void *x, const void *y)
{
    return cc_path_order(*(const char *const *)x, *(const char *const *)y);
}

static bool omitted(const char *const *rules, size_t count, const char *path)
{
    if (!count)
        return true; /* Detach the whole source. */
    if (count == 1)
        return cc_under(rules[0], path);
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (cc_path_order(rules[mid], path) <= 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo && cc_under(rules[lo - 1], path);
}

/* An explicit exclusion is stronger than losing a donor. Forget the
 * affected decision, including reversible draft edits, so a later undo
 * cannot reintroduce an excluded occurrence. */
static bool revoke_excluded(struct cc_project *p, struct cc_selection *a, size_t source,
                            const char *const *rules, size_t count)
{
    for (uint32_t i = 0; i < a->n_facts; i++) {
        const struct cc_fact *f = a->facts + i;
        if (p->stamps[f->stamp].source == source && omitted(rules, count, i ? f->alias : a->path)) {
            if (p->image) {
                /* The private row borrows facts from the immutable image. */
                a->facts = NULL;
                a->n_facts = 0;
            } else
                cc_drop_facts(a);
            return true;
        }
    }
    return false;
}

static void apply_rules(struct cc_project *p, size_t source, const char *const *rules, size_t count)
{
    for (size_t i = 0; i < p->n; i++)
        if (revoke_excluded(p, p->items + i, source, rules, count))
            p->approved = false;
    for (size_t j = 0; j < p->history.count; j++) {
        struct cc_delta *d = &p->history.edits[j];
        if (d->op != CC_EDIT_RESTORE && d->op != CC_EDIT_ORIGIN && d->op != CC_EDIT_REPLACE)
            continue;
        for (size_t i = 0; i < d->n; i++) {
            struct cc_selection *a = &d->saved[i];
            if (a->source == source && omitted(rules, count, a->path)) {
                /* Every older delta refers to ordinals in the sequence
                 * containing this row. Do not retain or resurrect it. */
                cc_forget(p);
                return;
            }
            revoke_excluded(p, a, source, rules, count);
        }
    }
}

void cc_approval_exclude(struct cc_project *p, size_t source, const char *path)
{
    apply_rules(p, source, &path, path != NULL);
    if (!path) {
        /* Detach compacts the registry. Unreferenced stamps are discarded
         * when writing the new project payload. */
        for (size_t i = 0; i < p->n_stamps; i++)
            if (p->stamps[i].source > source)
                p->stamps[i].source--;
    }
}

/* A change to the user's donor policy needs a fresh decision for any
 * affected placement, including ones currently on the undo stack. */
void cc_revoke_donors(struct cc_project *p, size_t source, const char *path)
{
    for (size_t i = 0; i < p->n; i++)
        if (revoke_excluded(p, &p->items[i], source, &path, 1))
            p->approved = false;
    for (size_t i = 0; i < p->history.count; i++) {
        struct cc_delta *d = &p->history.edits[i];
        if (d->op == CC_EDIT_RESTORE || d->op == CC_EDIT_REPLACE)
            for (size_t j = 0; j < d->n; j++)
                revoke_excluded(p, &d->saved[j], source, &path, 1);
    }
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

/* Shared catalogs can be edited in another project. Local edits apply
 * exclusions before recording the new publication. An external change
 * requires one pass over decisions, regardless of the number of rules. */
int cc_reconcile_approval(struct cc_project *p, struct cc_error *err)
{
    if (!p->n_stamps && !p->history.count)
        return 0;
    for (size_t i = 0; i < p->count; i++) {
        const struct cc_info *info = p->sources[i].info;
        if (!info || !info->n_exclude || !strcmp(p->sources[i].token, info->token))
            continue;
        if (cc_private_selections(p, err))
            return -1;
        const char **rules = calloc(info->n_exclude, sizeof(*rules));
        if (!rules)
            return cc_fail(err, "Cannot check catalog exclusions");
        memcpy(rules, info->exclude, info->n_exclude * sizeof(*rules));
        qsort(rules, info->n_exclude, sizeof(*rules), rule_order);
        size_t n = 0;
        for (size_t j = 0; j < info->n_exclude; j++) {
            if (!n || !cc_under(rules[n - 1], rules[j]))
                rules[n++] = rules[j];
        }
        apply_rules(p, i, rules, n);
        free(rules);
    }
    if (!p->approved)
        return 0;
    /* A blocked placement does not prevent independent work. If every
     * placement lost all donors, require review before creating a target. */
    for (size_t i = 0; i < p->n; i++) {
        int available = cc_any_donor(p, p->items + i, NULL, err);
        if (available)
            return available > 0 ? 0 : -1;
    }
    p->approved = false;
    return 0;
}
