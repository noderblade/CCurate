#include "decisions.h"
#include "portable.h"
#include "approval.h"
#include <stdlib.h>
#include <string.h>

bool cc_has_decision(const struct cc_project *p, const struct cc_decision *key)
{
    size_t i = cc_decision_position(p, key);
    return i < p->n_decisions && !cc_decision_order(p->decisions + i, key);
}

bool cc_reviewed(const struct cc_project *p, size_t source, const char *path)
{
    struct cc_decision key = {.source = source, .path = (char *)path, .kind = CC_REVIEWED};
    return cc_has_decision(p, &key);
}

static void compact(struct cc_project *p)
{
    size_t n = 0;
    for (size_t i = 0; i < p->n_decisions; i++)
        if (p->decisions[i].path || p->decisions[i].key)
            p->decisions[n++] = p->decisions[i];
    p->n_decisions = n;
}

void cc_decision_detach(struct cc_project *p, size_t source)
{
    for (size_t i = 0; i < p->n_decisions; i++) {
        struct cc_decision *d = p->decisions + i;
        if (d->key)
            continue;
        if (d->source == source)
            cc_decision_clear(d);
        else if (d->source > source)
            d->source--;
    }
    compact(p);
}

int cc_current_decision(struct cc_project *p, const struct cc_decision *d, struct cc_error *err)
{
    if (!d->key) {
        struct cc_catalog *catalog = p->sources[d->source].catalog;
        if (!catalog)
            return 1; /* A missing catalog is unknown, never evidence of deletion. */
        struct cc_entry e = {0};
        int found = cc_lookup(catalog, d->path, &e, err);
        cc_entry_clear(&e);
        return found < 0 ? -1 : !found;
    }
    for (size_t i = 0; i < p->count; i++) {
        struct cc_catalog *catalog = p->sources[i].catalog;
        if (!catalog)
            continue;
        struct cc_group g;
        int found = cc_find(catalog, d->key, &g, err);
        if (found <= 0)
            return found < 0 ? -1 : 1;
    }
    return p->missing;
}

int cc_decision_prune(struct cc_project *p, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot modify a shared view");
    for (size_t i = 0; i < p->n_decisions; i++) {
        if (cc_cancelled)
            return cc_fail(err, "Decision review cancelled");
        int found = cc_current_decision(p, p->decisions + i, err);
        if (found < 0)
            return -1;
        if (!found)
            cc_decision_clear(p->decisions + i);
    }
    compact(p);
    return 0;
}

static int update(struct cc_project *p, struct cc_decision key, bool on, struct cc_error *err)
{
    size_t pos = cc_decision_position(p, &key);
    bool exists = pos < p->n_decisions && !cc_decision_order(p->decisions + pos, &key);
    if (key.kind == CC_REJECTED && !exists) {
        const char *ancestor = cc_rejection(p, key.source, key.path);
        if (ancestor)
            return on ? 0 : cc_fail(err, "Restore the rejected parent first: %s", ancestor);
    }
    if (exists == on)
        return 0;
    if (key.kind == CC_REJECTED) {
        cc_revoke_donors(p, key.source, key.path);
        if (on) {
            for (size_t i = pos; i < p->n_decisions; i++) {
                struct cc_decision *d = p->decisions + i;
                if (d->kind != CC_REJECTED || d->source != key.source ||
                    !cc_under(key.path, d->path))
                    break;
                cc_decision_clear(d);
            }
            compact(p);
        }
    }
    if (!on) {
        cc_decision_clear(p->decisions + pos);
        compact(p);
        return 0;
    }
    if (p->n_decisions >= SIZE_MAX / sizeof(*p->decisions))
        return cc_fail(err, "Too many project decisions");
    struct cc_decision copy = {.kind = key.kind, .source = key.source};
    if (key.key) {
        copy.key = malloc(sizeof(*key.key));
        if (copy.key)
            *copy.key = *key.key;
    } else
        copy.path = strdup(key.path);
    if (key.name)
        copy.name = strdup(key.name);
    if ((!copy.key && !copy.path) || (key.name && !copy.name)) {
        cc_decision_clear(&copy);
        return cc_fail(err, "Cannot allocate decision");
    }
    struct cc_decision *list =
        cc_scratch_grow(&p->decision_rows, p->n_decisions + 1, sizeof(*list));
    if (!list) {
        cc_decision_clear(&copy);
        return cc_fail(err, "Cannot grow decision set");
    }
    p->decisions = list;
    memmove(list + pos + 1, list + pos, (p->n_decisions - pos) * sizeof(*list));
    list[pos] = copy;
    p->n_decisions++;
    return 0;
}

int cc_set_decision(struct cc_project *p, const char *op, size_t source, struct cc_entry *e,
                    int n, char **args, struct cc_error *err)
{
    struct cc_decision key = {.source = source, .path = e->path};
    if (p->image)
        return cc_fail(err, "Cannot modify a shared view");
    if ((!strcmp(op, "review") || !strcmp(op, "reject")) && n == 1)
        key.kind = !strcmp(op, "review") ? CC_REVIEWED : CC_REJECTED;
    else if ((!strcmp(op, "tag") || !strcmp(op, "collection")) && n == 3 && *args[1]) {
        key.kind = !strcmp(op, "tag") ? CC_TAG : CC_COLLECTION;
        key.name = args[1];
        if (!strcmp(args[0], "content")) {
            if (!e->verified || !e->key.size)
                return cc_fail(err, "Content labels require verified, nonempty files");
            key.key = &e->key;
            key.path = NULL;
            key.source = 0;
        } else if (strcmp(args[0], "path"))
            return cc_fail(err, "Choose path or content");
    } else
        return cc_fail(err, "Invalid project decision");
    const char *state = args[n - 1];
    if (key.kind == CC_REVIEWED && !strcmp(state, "toggle"))
        return update(p, key, !cc_has_decision(p, &key), err);
    if (strcmp(state, "on") && strcmp(state, "off"))
        return cc_fail(err, "Choose on or off");
    return update(p, key, !strcmp(state, "on"), err);
}

int cc_set_goal(struct cc_project *p, const char *goal, struct cc_error *err)
{
    static const char *const goals[] = {"all", "subset", "decide"};
    if (p->image)
        return cc_fail(err, "Cannot modify a shared view");
    for (int i = CC_GOAL_ALL; i <= CC_GOAL_DECIDE; i++) {
        if (!strcmp(goal, goals[i])) {
            p->goal = i;
            return 0;
        }
    }
    return cc_fail(err, "Choose all, subset or decide");
}
