#include "approval.h"
#include "decisions.h"
#include <stdlib.h>
#include <string.h>

/* The same ordering used for output conflicts puts all descendants of
 * each rule immediately after it. Once redundant children are removed,
 * at most one preceding rule can cover the candidate. */
static int rule_order(const void *x, const void *y)
{
    return cc_path_order(*(const char *const *)x, *(const char *const *)y);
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
        cc_apply_rules(p, i, rules, n);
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
