#include "decisions.h"
#include "portable.h"
#include "approval.h"
#include "../session/internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* Decisions belong to the project. Occurrences use the short source index
 * and full path. Content labels use verified SHA-512 and byte count. */
static const char *const goals[] = {"all", "subset", "decide"};
static const char *const kinds[] = {"review", "reject", "tag", "collection"};

static size_t position(const struct cc_project *p, const struct cc_decision *key)
{
    size_t lo = 0, hi = p->n_decisions;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (cc_decision_order(p->decisions + mid, key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static bool contains(const struct cc_project *p, const struct cc_decision *key)
{
    size_t i = position(p, key);
    return i < p->n_decisions && !cc_decision_order(p->decisions + i, key);
}

bool cc_reviewed(const struct cc_project *p, size_t source, const char *path)
{
    struct cc_decision key = {.source = source, .path = (char *)path, .kind = CC_REVIEWED};
    return contains(p, &key);
}

/* No stored rejection can be nested under another rejection. Only an
 * exact or immediately preceding entry can cover the requested path. */
static const char *rejection(const struct cc_project *p, size_t source, const char *path)
{
    struct cc_decision key = {.source = source, .path = (char *)path, .kind = CC_REJECTED};
    size_t i = position(p, &key);
    if (i < p->n_decisions && !cc_subject_order(&key, p->decisions + i))
        return p->decisions[i].path;
    if (!i)
        return NULL;
    const struct cc_decision *d = p->decisions + i - 1;
    return d->kind == CC_REJECTED && d->source == source && cc_under(d->path, path)
               ? d->path : NULL;
}

bool cc_rejected(const struct cc_project *p, size_t source, const char *path)
{
    return p->n_decisions && rejection(p, source, path);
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

static int current(struct cc_project *p, const struct cc_decision *d, struct cc_error *err)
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
        int found = current(p, p->decisions + i, err);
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
    size_t pos = position(p, &key);
    bool exists = pos < p->n_decisions && !cc_decision_order(p->decisions + pos, &key);
    if (key.kind == CC_REJECTED && !exists) {
        const char *ancestor = rejection(p, key.source, key.path);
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
    struct cc_decision *list = realloc(p->decisions, (p->n_decisions + 1) * sizeof(*list));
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

static void show_labels(const struct cc_project *p, struct cc_decision key)
{
    for (size_t i = position(p, &key); i < p->n_decisions; i++) {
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

static int labels(struct cc_project *p, struct cc_error *err)
{
    size_t n = 0;
    const struct cc_decision **names = calloc(p->n_decisions + 1, sizeof(*names));
    if (!names)
        return cc_fail(err, "Cannot list labels");
    for (size_t i = 0; i < p->n_decisions; i++) {
        const struct cc_decision *d = p->decisions + i;
        if (!d->name)
            continue;
        int valid = p->stale ? current(p, d, err) : 1;
        if (valid < 0 || cc_cancelled) {
            free(names);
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
    free(names);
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
    for (size_t i = 0; i < p->n_decisions && limit; i++) {
        const struct cc_decision *d = p->decisions + i;
        if (!d->name || strcmp(kinds[d->kind], args[0]) || strcmp(d->name, args[1]))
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
            if (!found && !(e.verified && e.key.size && contains(p, &group))) {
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

enum bucket { PLANNED, OMITTED, REVIEWED, UNREVIEWED, UNRESOLVED, EXCLUDED, UNAVAILABLE, BUCKETS };
struct totals {
    struct cc_project *project;
    struct cc_error *err;
    uint64_t counts[BUCKETS], bytes[BUCKETS];
};

/* A group is omitted only if every occurrence was rejected. Reviewed means
 * all remaining occurrences were reviewed but are still outside the plan. */
static enum bucket occurrence(const struct cc_project *p, size_t source, const char *path)
{
    if (cc_rejected(p, source, path))
        return OMITTED;
    return cc_reviewed(p, source, path) ? REVIEWED : UNREVIEWED;
}

static int classify(const char *uuid, struct cc_entry *e, uint64_t paths, size_t sources,
                    void *context)
{
    (void)sources;
    struct totals *t = context;
    struct cc_project *p = t->project;
    int first = cc_source_id(p, uuid);
    if (first < 0 || !e->verified || !e->key.size || !paths ||
        e->key.size > t->bytes[UNRESOLVED] / paths)
        return cc_fail(t->err, "Inconsistent coverage totals");
    t->bytes[UNRESOLVED] -= e->key.size * paths;
    enum bucket state = cc_covered(p, e, first) ? PLANNED : occurrence(p, first, e->path);
    if (paths > 1 && (state == OMITTED || state == REVIEWED)) {
        uint64_t visited = 0;
        for (size_t i = 0; i < p->count && state != UNREVIEWED; i++) {
            struct cc_catalog *catalog = p->sources[i].catalog;
            struct cc_group g;
            int found = cc_find(catalog, &e->key, &g, t->err);
            if (found < 0)
                return -1;
            if (found)
                continue;
            for (uint64_t j = 0; j < g.count && state != UNREVIEWED; j++) {
                uint64_t row;
                struct cc_entry other = {0};
                if (cc_cancelled || cc_occurrence(catalog, &g, j, &row, t->err) ||
                    cc_row(catalog, row, &other, t->err) || !other.verified ||
                    cc_key_cmp(&e->key, &other.key)) {
                    cc_entry_clear(&other);
                    return cc_fail(t->err, "Cannot verify the coverage of all locations");
                }
                enum bucket choice = occurrence(p, i, other.path);
                if (choice > state)
                    state = choice;
                visited++;
                cc_entry_clear(&other);
            }
        }
        if (state != UNREVIEWED && visited != paths)
            return cc_fail(t->err, "Inconsistent location count");
    }
    t->counts[state]++;
    t->bytes[state] += e->key.size;
    return 0;
}

static int coverage(struct cc_project *p, struct cc_error *err)
{
    static const char *const fields[] = {"planned", "omitted", "reviewed", "unreviewed",
                                          "unresolved", "excluded", "unavailable"};
    struct totals t = {.project = p, .err = err};
    for (size_t i = 0; i < p->count; i++) {
        const struct cc_info *info = p->sources[i].info;
        if (!info)
            return cc_fail(err, "Coverage unknown. Locate missing catalogs first");
        if (info->logical_bytes > UINT64_MAX - t.bytes[UNRESOLVED])
            return cc_fail(err, "Coverage exceeds 64-bit totals");
        t.bytes[UNRESOLVED] += info->logical_bytes;
        t.counts[UNRESOLVED] += info->unverified;
        t.counts[EXCLUDED] += info->n_exclude;
    }
    if (cc_content(p, 0, UINT64_MAX, classify, &t, err))
        return -1;
    fprintf(cc_output(), "goal\t%s\n", goals[p->goal]);
    for (size_t i = 0; i < BUCKETS; i++)
        fprintf(cc_output(), "%s\t%" PRIu64 "\t%" PRIu64 "\n", fields[i], t.counts[i], t.bytes[i]);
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
    if (p->image)
        return cc_fail(err, "Cannot modify a shared view");
    if ((!strcmp(op, "review") || !strcmp(op, "reject")) && n == 3)
        key.kind = !strcmp(op, "review") ? CC_REVIEWED : CC_REJECTED;
    else if ((!strcmp(op, "tag") || !strcmp(op, "collection")) && n == 5 && *args[3]) {
        key.kind = !strcmp(op, "tag") ? CC_TAG : CC_COLLECTION;
        key.name = args[3];
        if (!strcmp(args[2], "content")) {
            if (!e->verified || !e->key.size)
                return cc_fail(err, "Content labels require verified, nonempty files");
            key.key = &e->key;
            key.path = NULL;
            key.source = 0;
        } else if (strcmp(args[2], "path"))
            return cc_fail(err, "Choose path or content");
    } else
        return cc_fail(err, "Invalid project decision");
    const char *state = args[n - 1];
    if (key.kind == CC_REVIEWED && !strcmp(state, "toggle"))
        return update(p, key, !contains(p, &key), err);
    if (strcmp(state, "on") && strcmp(state, "off"))
        return cc_fail(err, "Choose on or off");
    return update(p, key, !strcmp(state, "on"), err);
}

int cc_decide(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err)
{
    /* The dispatcher publishes the project exactly once after success. A bad
     * path or cancellation leaves the on-disk decisions unchanged. */
    if (!strcmp(op, "review") && n >= 1 && !strcmp(args[0], "--batch")) {
        if (p->image || n < 4 || n % 2 || (strcmp(args[1], "on") && strcmp(args[1], "off"))) {
            return cc_fail(err, "Choose on or off followed by source and path pairs");
        }
        for (int i = 2; i < n; i += 2) {
            if (cc_cancelled) {
                return cc_fail(err, "Batch review cancelled");
            }
            if (!strcmp(args[i], "--batch")) {
                return cc_fail(err, "Invalid source in batch review");
            }
            char *entry[] = {args[i], args[i + 1], args[1]};
            if (cc_decide(p, "review", 3, entry, err)) {
                return -1;
            }
        }
        return 0;
    }
    if (!n && (!strcmp(op, "goal") || !strcmp(op, "labels"))) {
        fprintf(cc_output(), "goal\t%s\n", goals[p->goal]);
        return !strcmp(op, "labels") ? labels(p, err) : 0;
    }
    if (!strcmp(op, "set-goal") && n == 1 && !p->image) {
        for (int i = CC_GOAL_ALL; i <= CC_GOAL_DECIDE; i++) {
            if (!strcmp(args[0], goals[i])) {
                p->goal = i;
                return 0;
            }
        }
        return cc_fail(err, "Choose all, subset or decide");
    }
    if (!strcmp(op, "coverage") && !n)
        return coverage(p, err);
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
