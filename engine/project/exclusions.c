#include "approval.h"
#include "decisions.h"
#include <stdlib.h>
#include <string.h>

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

/* The same ordering used for output conflicts puts all descendants of
 * each rule immediately after it. Once redundant children are removed,
 * at most one preceding rule can cover the candidate. */
static int rule_order(const void *x, const void *y)
{
    return cc_path_order(*(const char *const *)x, *(const char *const *)y);
}

int cc_apply_catalog_exclusions(struct cc_project *p, size_t i, struct cc_error *err)
{
    const struct cc_info *info = p->sources[i].info;
    if (!info || !info->n_exclude)
        return 0;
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
    return 0;
}
