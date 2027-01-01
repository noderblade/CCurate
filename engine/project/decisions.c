#include "decisions.h"
#include "portable.h"
#include "approval.h"
#include "../session/internal.h"
#include "../session/selection.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* Decisions belong to the project. Occurrences use the short source index
 * and full path. Content labels use verified SHA-512 and byte count. */
static const char *const goals[] = {"all", "subset", "decide"};
static const char *const kinds[] = {"review", "reject", "tag", "collection"};

static void show_labels(const struct cc_project *p, struct cc_decision key)
{
    for (size_t i = cc_decision_position(p, &key); i < p->n_decisions; i++) {
        const struct cc_decision *d = p->decisions + i;
        if (cc_subject_order(d, &key))
            break;
        fprintf(cc_output(), "%s\t%s\t", kinds[d->kind], d->key ? "content" : "path");
        escaped(d->name);
        fputc('\n', cc_output());
    }
}

static int by_name(const void *x, const void *y)
{
    const struct cc_decision *a = *(const struct cc_decision *const *)x;
    const struct cc_decision *b = *(const struct cc_decision *const *)y;
    return a->kind == b->kind ? strcmp(a->name, b->name) : (a->kind < b->kind ? -1 : 1);
}

/* Reviews and rejections precede every label in the decision order. */
static size_t first_label(const struct cc_project *p, enum cc_decision_kind kind)
{
    const struct cc_decision start = {.kind = kind, .path = ""};
    return cc_decision_position(p, &start);
}

static int labels(struct cc_project *p, struct cc_error *err)
{
    size_t first = first_label(p, CC_TAG), n = 0;
    if (first == p->n_decisions)
        return 0;
    struct cc_scratch storage = {0};
    const struct cc_decision **names =
        cc_scratch_grow(&storage, p->n_decisions - first, sizeof(*names));
    if (!names)
        return cc_fail(err, "Cannot list labels");
    for (size_t i = first; i < p->n_decisions; i++) {
        const struct cc_decision *d = p->decisions + i;
        if (!d->name)
            continue;
        int valid = p->stale ? cc_current_decision(p, d, err) : 1;
        if (valid < 0 || cc_cancelled) {
            cc_scratch_clear(&storage);
            return cc_fail(err, "Label query incomplete");
        }
        if (valid)
            names[n++] = d;
    }
    qsort(names, n, sizeof(*names), by_name);
    for (size_t i = 0; i < n; i++) {
        if (i && !by_name(names + i - 1, names + i))
            continue;
        fprintf(cc_output(), "%s\t", kinds[names[i]->kind]);
        escaped(names[i]->name);
        fputc('\n', cc_output());
    }
    cc_scratch_clear(&storage);
    return 0;
}

static void member(const struct cc_source *s, const struct cc_entry *e)
{
    fprintf(cc_output(), "match\t%s\t", s->uuid);
    escaped(e->path);
    fprintf(cc_output(), "\t%" PRIu64 "\n", e->key.size);
}

static int members(struct cc_project *p, char **args, struct cc_error *err)
{
    uint64_t skip, limit;
    if (p->missing)
        return cc_fail(err, "Locate missing catalogs to list all members");
    if (cc_decimal(args[2], &skip) || cc_decimal(args[3], &limit) ||
        (strcmp(args[0], "tag") && strcmp(args[0], "collection")))
        return cc_fail(err, "Choose tag or collection and a valid page");
    enum cc_decision_kind kind = !strcmp(args[0], "tag") ? CC_TAG : CC_COLLECTION;
    for (size_t i = first_label(p, kind); i < p->n_decisions && limit; i++) {
        const struct cc_decision *d = p->decisions + i;
        if (d->kind != kind)
            break;
        if (!d->name || strcmp(d->name, args[1]))
            continue;
        if (cc_cancelled)
            return cc_fail(err, "Label search cancelled");
        if (!d->key) {
            struct cc_source *s = p->sources + d->source;
            struct cc_entry e = {0};
            int found = cc_lookup(s->catalog, d->path, &e, err);
            if (found < 0)
                return -1;
            /* A path label and a content label can name the same member. */
            struct cc_decision group = {.key = &e.key, .kind = d->kind, .name = d->name};
            if (!found && !(e.verified && e.key.size && cc_has_decision(p, &group))) {
                if (skip)
                    skip--;
                else {
                    member(s, &e);
                    limit--;
                }
            }
            cc_entry_clear(&e);
            continue;
        }
        for (size_t j = 0; j < p->count && limit; j++) {
            struct cc_source *s = p->sources + j;
            struct cc_group g;
            int found = cc_find(s->catalog, d->key, &g, err);
            if (found < 0)
                return -1;
            if (found)
                continue;
            if (skip >= g.count) {
                skip -= g.count;
                continue;
            }
            for (uint64_t k = skip; k < g.count && limit; k++) {
                uint64_t row;
                struct cc_entry e = {0};
                if (cc_cancelled || cc_occurrence(s->catalog, &g, k, &row, err) ||
                    cc_row(s->catalog, row, &e, err) || !e.verified || cc_key_cmp(&e.key, d->key)) {
                    cc_entry_clear(&e);
                    return cc_fail(err, "Cannot validate label membership");
                }
                member(s, &e);
                cc_entry_clear(&e);
                limit--;
            }
            skip = 0;
        }
    }
    return 0;
}

static int decide_entry(struct cc_project *p, const char *op, size_t source, struct cc_entry *e,
                        int n, char **args, struct cc_error *err)
{
    struct cc_decision key = {.source = source, .path = e->path};
    if (!strcmp(op, "decisions") && n == 2) {
        fprintf(cc_output(), "state\t%d\t%d\n", cc_reviewed(p, source, e->path),
                cc_rejected(p, source, e->path));
        for (int kind = CC_TAG; kind <= CC_COLLECTION; kind++) {
            key.kind = kind;
            show_labels(p, key);
            if (e->verified && e->key.size)
                show_labels(p, (struct cc_decision){.kind = kind, .key = &e->key});
        }
        return 0;
    }
    return cc_set_decision(p, op, source, e, n - 2, args + 2, err);
}

int cc_decide(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err)
{
    /* The dispatcher publishes the project exactly once after success. A bad
     * path or cancellation leaves the on-disk decisions unchanged. */
    if (!strcmp(op, "review") && n >= 1 && !strcmp(args[0], "--batch"))
        return cc_review_paths(p, n - 1, args + 1, err);
    if (!n && (!strcmp(op, "goal") || !strcmp(op, "labels"))) {
        fprintf(cc_output(), "goal\t%s\n", goals[p->goal]);
        return !strcmp(op, "labels") ? labels(p, err) : 0;
    }
    if (!strcmp(op, "set-goal") && n == 1)
        return cc_set_goal(p, args[0], err);
    if (!strcmp(op, "coverage"))
        return cc_coverage(p, goals[p->goal], n, args, err);
    if (!strcmp(op, "members") && n == 4)
        return members(p, args, err);
    int id = n >= 2 ? cc_source_id(p, args[0]) : -1;
    if (id < 0 || !p->sources[id].catalog || !cc_valid_path(args[1]))
        return cc_fail(err, "Choose a catalog and a valid relative path");
    struct cc_entry e = {0};
    if (cc_lookup(p->sources[id].catalog, args[1], &e, err))
        return cc_fail(err, "Cannot locate the selected entry");
    int rc = decide_entry(p, op, id, &e, n, args, err);
    cc_entry_clear(&e);
    return rc;
}
