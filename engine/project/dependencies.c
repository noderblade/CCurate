#include "ccurate/plan_check.h"
#include "portable.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

struct dependency {
    size_t chosen, available;
    /* Count a source once for a file even if it supplies many aliases. */
    size_t last;
};

struct validation {
    size_t ok, bad, folders, created, empty, offline, alternatives;
    uint64_t paths, attrs, partial;
    struct dependency *sources;
};

void cc_plan_check_clear(struct cc_plan_check *check)
{
    if (!check)
        return;
    free(check->sources);
    *check = (struct cc_plan_check){0};
}

static int retain_summary(const struct cc_project *p, const struct validation *v,
                          struct cc_plan_check *check, struct cc_error *err)
{
    check->sources = calloc(p->count ? p->count : 1, sizeof(*check->sources));
    if (!check->sources)
        return cc_fail(err, "Cannot retain approval dependencies");
    for (size_t i = 0; i < p->count; ++i) {
        const struct cc_source *s = p->sources + i;
        if (v ? !v->sources[i].chosen && !v->sources[i].available : s->catalog != NULL)
            continue;
        struct cc_plan_source *out = check->sources + check->count++;
        memcpy(out->uuid, s->uuid, sizeof(out->uuid));
        out->missing = !s->catalog;
        out->online = s->online;
        if (v) {
            out->chosen = v->sources[i].chosen;
            out->available = v->sources[i].available;
        }
    }
    memcpy(check->snapshot, p->snapshot, sizeof(check->snapshot));
    if (v) {
        check->ok = v->ok;
        check->bad = v->bad;
        check->folders = v->folders;
        check->created = v->created;
        check->empty = v->empty;
        check->paths = v->paths;
        check->attrs = v->attrs;
        check->partial = v->partial;
        check->offline = v->offline;
        check->alternatives = v->alternatives;
        check->validation = true;
    }
    return 0;
}

static int dependency_counts(struct cc_project *p, const struct cc_selection *a, size_t position,
                             struct validation *v, struct cc_error *err)
{
    size_t donors = 0;
    bool bound = false;
    v->folders += a->kind == CC_DIR;
    v->empty += a->kind == CC_FILE && !a->key.size;
    if (a->source == CC_NO_SOURCE) {
        v->created++;
        return 0;
    }
    v->sources[a->source].chosen++;
    for (uint32_t j = 0; j < a->n_facts; ++j) {
        const struct cc_fact *f = a->facts + j;
        if (v->attrs > UINT64_MAX - f->metadata_size || v->paths == UINT64_MAX) {
            return cc_fail(err, "Approval totals overflow");
        }
        v->paths++;
        v->attrs += f->metadata_size;
        v->partial += !!(f->meta_flags & CC_META_PARTIAL);
        if (a->kind != CC_FILE || !a->key.size) {
            continue;
        }
        uint32_t source = p->stamps[f->stamp].source;
        struct dependency *s = v->sources + source;
        if (s->last == position + 1) {
            continue;
        }
        int eligible = cc_approved_donor(p, a, j, err);
        if (eligible < 0) {
            return -1;
        }
        if (eligible) {
            s->last = position + 1;
            s->available++;
            donors++;
            bound |= p->sources[source].online;
        }
    }
    v->offline += a->kind == CC_FILE && a->key.size && !bound;
    v->alternatives += donors > 1;
    return 0;
}

/* The project remains disposable. Never treat a successful catalog review as
 * a physical verification of any source path or of the destination. */
int cc_check_selections(struct cc_project *p, void (*escaped)(const char *), struct cc_error *err)
{
    struct cc_plan_check *check = cc_active_job ? cc_active_job->plan_check : NULL;
    if (!p->n || p->missing || p->image) {
        if (check && retain_summary(p, NULL, check, err))
            return -1;
        for (size_t i = 0; !check && i < p->count; ++i) {
            if (!p->sources[i].catalog) {
                fprintf(cc_output(), "missing\t%s\n", p->sources[i].uuid);
            }
        }
        return cc_fail(err, "No placements or a linked catalog is missing");
    }
    struct validation v = {0};
    v.sources = calloc(p->count ? p->count : 1, sizeof(*v.sources));
    if (!v.sources) {
        return cc_fail(err, "Cannot allocate approval summary");
    }
    int rc = -1;
    for (size_t i = 0; i < p->n; i++) {
        struct cc_selection *a = p->items + i;
        struct cc_error problem = {0};
        if (cc_cancelled) {
            cc_fail(err, "Approval review cancelled");
            goto done;
        }
        if (cc_prepare_selection(p, a, &problem)) {
            if (cc_cancelled) {
                cc_fail(err, "Approval review cancelled");
                goto done;
            }
            enum cc_issue_action kind =
                a->kind == CC_FILE && a->key.size ? CC_ISSUE_FILE : CC_ISSUE_OTHER;
            cc_plan_issue(CC_VALIDATION, a->dest, problem.message, p->sources[a->source].uuid,
                          a->path, kind, NULL);
            ++v.bad;
            if (!check && cc_issue_preview(v.bad)) {
                fputs("invalid\t", cc_output());
                escaped(a->dest);
                fprintf(cc_output(), "\t%s\t", p->sources[a->source].uuid);
                escaped(a->path);
                fputc('\t', cc_output());
                escaped(problem.message);
                fprintf(cc_output(), "\t%s\n", kind == CC_ISSUE_FILE ? "file" : "other");
            }
            continue;
        }
        if (dependency_counts(p, a, i, &v, err)) {
            goto done;
        }
        v.ok++;
    }
    if (check) {
        if (retain_summary(p, &v, check, err))
            goto done;
    } else {
        fprintf(cc_output(),
                "validation\t%zu\t%zu\t%zu\t%zu\t%zu\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                "\t%zu\t%zu\n",
                v.ok, v.bad, v.folders, v.created, v.empty, v.paths, v.attrs, v.partial, v.offline,
                v.alternatives);
        for (size_t i = 0; i < p->count; ++i) {
            const struct dependency *s = v.sources + i;
            if (s->chosen || s->available) {
                fprintf(cc_output(), "dependency\t%s\t%zu\t%zu\t%s\n", p->sources[i].uuid, s->chosen,
                        s->available, p->sources[i].online ? "bound" : "offline");
            }
        }
    }
    rc = v.bad ? cc_fail(err, "%" PRIu64 " plan entries require review",
                          (uint64_t)v.bad)
               : 0;
done:
    free(v.sources);
    return rc;
}
