/* One byte per catalog group carries the least settled decision in scope.
 * Only the subsequent exact merge can combine decisions across sources. */
#include "decisions.h"
#include "../compare/members.h"
#include "../session/internal.h"
#include "../transfer/coverage.h"
#include "ccurate/embedded.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum { planned_bit = 128 };

struct measurement {
    struct cc_project *p;
    struct cc_coverage_page *page;
    struct cc_coverage_proof *proof;
    struct cc_error *err;
    const char *folder, *target;
    int source;
    uint8_t **states;
    enum cc_coverage_bucket state;
    size_t remaining, representative;
    uint64_t ordinal, first_group, past_group;
};

void cc_coverage_clear(struct cc_coverage_page *page)
{
    if (!page)
        return;
    for (size_t i = 0; i < page->length; ++i)
        free(page->rows[i].path);
    free(page->observed);
    *page = (struct cc_coverage_page){0};
}

static int options(struct measurement *m, int n, char **args)
{
    struct cc_coverage_page *page = m->page;
    page->filter = CC_COV_COUNT;
    for (int i = 0; i < n; ++i) {
        const char *option = args[i];
        if (++i == n || !*args[i])
            return cc_fail(m->err, "Supply a value for %s", option);
        if (!strcmp(option, "--source") && m->source < 0) {
            m->source = cc_source_id(m->p, args[i]);
            if (m->source < 0)
                return cc_fail(m->err, "Choose a source in this project");
        } else if (!strcmp(option, "--folder") && !m->folder && cc_valid_path(args[i])) {
            m->folder = args[i];
        } else if (!strcmp(option, "--archive") && !m->target) {
            m->target = args[i];
        } else if (!strcmp(option, "--list") && page->filter == CC_COV_COUNT) {
            for (size_t j = 0; j < CC_COV_COUNT; ++j)
                if (!strcmp(args[i], cc_coverage_name(j)))
                    page->filter = j;
            if (page->filter == CC_COV_COUNT || ++i == n || cc_decimal(args[i], &page->offset))
                return cc_fail(m->err, "Choose a coverage category and nonnegative offset");
        } else {
            return cc_fail(m->err, "Invalid or repeated coverage option: %s", option);
        }
    }
    if (m->folder && m->source < 0)
        return cc_fail(m->err, "Choose a source for the relative folder");
    if (!m->target && page->filter >= CC_COV_VERIFIED && page->filter <= CC_COV_MISSING)
        return cc_fail(m->err, "Select a live archive for this category");
    return 0;
}

static bool in_scope(const struct measurement *m, const char *path)
{
    return !m->folder || cc_under(m->folder, path);
}

static enum cc_coverage_bucket decision(const struct measurement *m, size_t id, const char *path)
{
    if (cc_rejected(m->p, id, path))
        return CC_COV_OMITTED;
    return cc_reviewed(m->p, id, path) ? CC_COV_REVIEWED : CC_COV_UNREVIEWED;
}

/* Retrieve a path only for the visible page. The first occurrence may be
 * outside a selected subtree, or it may already have a different decision. */
static char *example(struct measurement *m, size_t id, const struct cc_key *key)
{
    struct cc_catalog *catalog = m->p->sources[id].catalog;
    struct cc_group g;
    if (cc_group(catalog, m->ordinal, &g, m->err) || cc_key_cmp(key, &g.key))
        return NULL;
    for (uint64_t j = 0; j < g.count; ++j) {
        uint64_t row;
        struct cc_entry e = {0};
        if (cc_cancelled || cc_occurrence(catalog, &g, j, &row, m->err) ||
            cc_row(catalog, row, &e, m->err) || !e.verified || cc_key_cmp(&e.key, key)) {
            cc_entry_clear(&e);
            return NULL;
        }
        if (in_scope(m, e.path) && decision(m, id, e.path) == m->state) {
            char *path = e.path;
            e.path = NULL;
            cc_entry_clear(&e);
            return path;
        }
        cc_entry_clear(&e);
    }
    return NULL;
}

static int record(struct measurement *m, enum cc_coverage_bucket bucket, size_t id,
                  const char *path, uint64_t size, const struct cc_key *key)
{
    struct cc_coverage_page *page = m->page;
    struct cc_coverage_total *t = page->totals + bucket;
    if (t->count == UINT64_MAX || size > UINT64_MAX - t->bytes)
        return cc_fail(m->err, "Coverage exceeds 64-bit totals");
    if (page->filter == bucket && t->count >= page->offset && page->length < CC_COVERAGE_LIMIT) {
        struct cc_coverage_item *item = &page->rows[page->length];
        item->path = path ? strdup(path) : example(m, id, key);
        if (!item->path)
            return cc_fail(m->err, "Cannot resolve coverage item");
        memcpy(item->uuid, m->p->sources[id].uuid, sizeof(item->uuid));
        item->bytes = size;
        ++page->length;
    }
    ++t->count;
    t->bytes += size;
    return 0;
}

static int account_path(struct measurement *m, size_t id, const struct cc_entry *row)
{
    struct cc_source *s = m->p->sources + id;
    bool regular = row->kind == CC_FILE;
    bool content = regular && row->verified && row->key.size;
    bool pending = (regular && !row->verified) || (!regular && row->kind != CC_DIR) ||
                   row->read_issue != CC_READ_OK;
    uint64_t size = regular ? row->key.size : 0;
    if (pending && record(m, CC_COV_UNRESOLVED, id, row->path, size, NULL))
        return -1;
    bool planned = false;
    if (content) {
        uint32_t ordinal;
        if (cc_group_ref(s->catalog, row->row, &ordinal, m->err) || ordinal >= s->info->groups)
            return cc_fail(m->err, "Invalid group in the selected catalog");
        enum cc_coverage_bucket state = decision(m, id, row->path);
        uint8_t prior = m->states[id][ordinal];
        if (m->folder && !prior) {
            /* Only touch digests that occur inside this folder. */
            if (!m->proof && m->p->n) {
                struct cc_group g;
                if (cc_group(s->catalog, ordinal, &g, m->err))
                    return -1;
                struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = g.key};
                if (cc_covered(m->p, &e, id))
                    prior = planned_bit;
            }
            if (!m->past_group || ordinal < m->first_group)
                m->first_group = ordinal;
            if (ordinal >= m->past_group)
                m->past_group = (uint64_t)ordinal + 1;
        }
        planned = prior & planned_bit;
        if ((prior & ~planned_bit) < (int)state)
            m->states[id][ordinal] = (prior & planned_bit) | state;
    }
    bool incomplete = row->meta_flags & CC_META_INCOMPLETE;
    if (!pending) {
        bool name, metadata = true;
        if (m->proof) {
            if (cc_proof_origin(m->proof, s->uuid, row, &name, &metadata, m->err))
                return -1;
            incomplete |= name && !metadata;
        } else {
            /* The plan can carry multiple original names for a single
             * content key. Only an archive read can confirm those names. */
            name = content ? planned : cc_covered(m->p, row, id);
        }
        if (!name && record(m, content ? CC_COV_NAMES : CC_COV_MARKERS, id, row->path, size, NULL))
            return -1;
    }
    return incomplete ? record(m, CC_COV_METADATA, id, row->path, size, NULL) : 0;
}

/* Mark plan membership before scanning path rows. Looking up the digest for
 * every path individually causes a random digest-page read per occurrence
 * on a large catalog. Use direct probes for small plans and an ordered
 * group scan for broad ones. No additional per-group buffer is needed. */
static int mark_plan(struct measurement *m, size_t id)
{
    struct cc_source *s = m->p->sources + id;
    if (m->p->n <= 4096) {
        for (size_t i = 0; i < m->p->n; ++i) {
            const struct cc_selection *a = m->p->items + i;
            if (a->kind != CC_FILE || !a->key.size)
                continue;
            struct cc_group g;
            int rc = cc_find(s->catalog, &a->key, &g, m->err);
            if (rc < 0)
                return -1;
            if (!rc)
                m->states[id][g.index] = planned_bit;
        }
    } else {
        for (uint64_t i = 0; i < s->info->groups; ++i) {
            if (cc_cancelled)
                return cc_fail(m->err, "Coverage cancelled");
            struct cc_group g;
            if (cc_group(s->catalog, i, &g, m->err))
                return -1;
            struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = g.key};
            if (cc_covered(m->p, &e, id))
                m->states[id][i] = planned_bit;
        }
    }
    return 0;
}

static int scan_paths(struct measurement *m, size_t id)
{
    struct cc_source *s = m->p->sources + id;
    const struct cc_info *info = s->info;
    if (!info)
        return cc_fail(m->err, "Coverage unknown. Locate missing catalog %s first", s->uuid);
    if (info->groups >= SIZE_MAX || !(m->states[id] = calloc((size_t)info->groups + 1, 1)))
        return cc_fail(m->err, "Cannot allocate coverage decisions");
    if (!m->folder && !m->proof && mark_plan(m, id))
        return -1;
    if (!info->scanned && record(m, CC_COV_UNAVAILABLE, id, "", 0, NULL))
        return -1;
    for (size_t i = 0; i < info->n_exclude; ++i)
        if (in_scope(m, info->exclude[i]) &&
            record(m, CC_COV_EXCLUDED, id, info->exclude[i], 0, NULL))
            return -1;
    uint64_t first = 0, count = info->rows;
    if (m->folder) {
        struct cc_entry e = {0};
        int found = cc_lookup(s->catalog, m->folder, &e, m->err);
        bool folder = !found && e.kind == CC_DIR;
        first = e.row;
        count = 1;
        cc_entry_clear(&e);
        if (!folder)
            return cc_fail(m->err, "Choose an indexed folder in the selected source");
    }
    /* Breadth-first catalogs give a subtree one contiguous range at each
     * depth. Empty folders have no range and cannot split their siblings. */
    while (count) {
        uint64_t next = 0, children = 0;
        for (uint64_t i = first; i < first + count; ++i) {
            if (cc_cancelled)
                return cc_fail(m->err, "Coverage cancelled");
            if (!(i % 65536))
                cc_progress("Counting paths    /    %" PRIu64 " of %" PRIu64, i, info->rows);
            struct cc_entry e;
            if (m->proof ? cc_row(s->catalog, i, &e, m->err)
                         : cc_row_meta(s->catalog, i, &e, m->err))
                return -1;
            int rc = in_scope(m, e.path) ? account_path(m, id, &e)
                                         : cc_fail(m->err, "Invalid coverage folder range");
            if (!rc && m->folder && e.kind == CC_DIR) {
                uint64_t row, n;
                rc = cc_child_range(s->catalog, &e, &row, &n, m->err);
                if (!rc && n) {
                    if (row < first + count || (children && row != next + children))
                        rc = cc_fail(m->err, "Invalid coverage child range");
                    if (!children)
                        next = row;
                    children += n;
                }
            }
            cc_entry_clear(&e);
            if (rc)
                return -1;
        }
        first = next;
        count = children;
    }
    return 0;
}

/* A single rejected occurrence never settles its remaining aliases. Only
 * the maximum within this scope determines the group decision. */
static int measure_group_member(void *ctx, const struct cc_key *key, size_t id, uint64_t ordinal,
                                bool first, size_t count, struct cc_error *err)
{
    struct measurement *m = ctx;
    if (first) {
        m->state = 0;
        m->remaining = count;
    }
    if (ordinal >= m->p->sources[id].info->groups || !m->remaining)
        return cc_fail(err, "Invalid coverage group");
    uint8_t state = m->states[id][ordinal] & ~planned_bit;
    if (state > m->state) {
        m->state = state;
        m->representative = id;
        m->ordinal = ordinal;
    }
    if (--m->remaining)
        return 0;
    if (!m->state)
        return m->folder ? 0 : cc_fail(err, "Incomplete coverage group");
    id = m->representative;
    struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = *key};
    bool planned = cc_covered(m->p, &e, id);
    if (record(m, planned ? CC_COV_PLANNED : m->state, id, NULL, key->size, key) ||
        (!planned && record(m, CC_COV_OUTSIDE, id, NULL, key->size, key)))
        return -1;
    if (m->proof) {
        bool verified;
        if (cc_proof_content(m->proof, key, &verified, err) ||
            record(m, verified ? CC_COV_VERIFIED : CC_COV_MISSING, id, NULL, key->size, key) ||
            (!verified && planned && record(m, CC_COV_PENDING, id, NULL, key->size, key)))
            return -1;
    }
    return 0;
}

static int single_source(void *ctx, size_t id, const struct cc_group *group, uint64_t paths,
                         size_t sources, struct cc_error *err)
{
    (void)paths;
    return measure_group_member(ctx, &group->key, id, group->index, true, sources, err);
}

static int measure(struct measurement *m, int n, char **args)
{
    if (options(m, n, args))
        return -1;
    if (!m->p->count)
        return cc_fail(m->err, "Attach a source to calculate coverage");
    if (m->source < 0 && m->p->missing)
        return cc_fail(m->err, "Coverage unknown. Locate missing catalogs first");
    m->page->stale = m->p->stale || m->p->missing;
    if (m->target && cc_proof_open(&m->proof, m->target, m->page, m->err))
        return -1;
    if (m->source >= 0) {
        if (scan_paths(m, m->source))
            return -1;
        if (m->folder) {
            struct cc_catalog *catalog = m->p->sources[m->source].catalog;
            for (uint64_t i = m->first_group; i < m->past_group; ++i) {
                if (cc_cancelled)
                    return cc_fail(m->err, "Coverage cancelled");
                if (!m->states[m->source][i])
                    continue;
                struct cc_group g;
                if (cc_group(catalog, i, &g, m->err) ||
                    single_source(m, m->source, &g, g.count, 1, m->err))
                    return -1;
            }
            return 0;
        }
        char *id = m->p->sources[m->source].uuid;
        return cc_visit_groups(m->p, 1, &id, NULL, NULL, single_source, m, m->err);
    }
    for (size_t i = 0; i < m->p->count; ++i)
        if (scan_paths(m, i))
            return -1;
    return cc_visit_members(m->p, measure_group_member, m, m->err);
}

/* Distinguish the three content goals from exact name and metadata gaps.
 * A decision is not a read and an unavailable archive is not a failure. */
static void assess(struct cc_coverage_page *page)
{
    const struct cc_coverage_total *t = page->totals;
    if (page->stale || t[CC_COV_UNAVAILABLE].count)
        return;
    if (!t[CC_COV_PLANNED].count)
        page->subset = CC_GOAL_EMPTY;
    else if (!page->archive)
        page->subset = CC_GOAL_UNCHECKED;
    else
        page->subset = t[CC_COV_PENDING].count ? CC_GOAL_INCOMPLETE : CC_GOAL_MET;
    if (t[CC_COV_UNRESOLVED].count || t[CC_COV_EXCLUDED].count)
        return;
    page->decisions = t[CC_COV_REVIEWED].count || t[CC_COV_UNREVIEWED].count
                          ? CC_GOAL_INCOMPLETE : CC_GOAL_MET;
    if (page->archive)
        page->all = t[CC_COV_MISSING].count ? CC_GOAL_INCOMPLETE : CC_GOAL_MET;
    else
        page->all = CC_GOAL_UNCHECKED;
}

static int print_page(const struct measurement *m, const char *goal)
{
    const struct cc_coverage_page *page = m->page;
    FILE *out = cc_output();
    fprintf(out, "goal\t%s\n", goal);
    static const char *const status[] = {"unknown", "unchecked", "empty", "incomplete", "met"};
    fprintf(out, "goals\t%s\t%s\t%s\n", status[page->all], status[page->subset],
            status[page->decisions]);
    if (m->source >= 0) {
        fprintf(out, "scope\t%s\t", m->p->sources[m->source].uuid);
        escaped(m->folder ? m->folder : "");
        fputc('\n', out);
    }
    if (page->archive)
        fprintf(out, "archive\t%s\tlive\n", page->archive_id);
    if (page->stale)
        fputs("warning\tProject references require review\n", out);
    for (size_t i = 0; i < CC_COV_COUNT; ++i) {
        if (!page->archive && i >= CC_COV_VERIFIED && i <= CC_COV_MISSING)
            continue;
        const struct cc_coverage_total *t = page->totals + i;
        fprintf(out, "%s\t%" PRIu64 "\t%" PRIu64 "\n", cc_coverage_name(i), t->count, t->bytes);
    }
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_coverage_item *item = page->rows + i;
        fprintf(out, "item\t%s\t", item->uuid);
        escaped(item->path);
        fprintf(out, "\t%" PRIu64 "\n", item->bytes);
    }
    return ferror(out) ? cc_fail(m->err, "Cannot write coverage results") : 0;
}

int cc_coverage(struct cc_project *p, const char *goal, int n, char **args, struct cc_error *err)
{
    struct cc_coverage_page local = {0};
    struct cc_coverage_page *page = cc_active_job->coverage ? cc_active_job->coverage : &local;
    struct measurement m = {.p = p, .page = page, .err = err, .source = -1};
    m.states = calloc(p->count + 1, sizeof(*m.states));
    if (!m.states)
        return cc_fail(err, "Cannot allocate coverage scope");
    int rc = measure(&m, n, args);
    if (cc_proof_close(m.proof, rc ? NULL : err))
        rc = -1;
    for (size_t i = 0; i < p->count; ++i)
        free(m.states[i]);
    free(m.states);
    if (!rc && cc_cancelled)
        rc = cc_fail(err, "Coverage cancelled");
    if (!rc)
        assess(page);
    if (!rc && page == &local)
        rc = print_page(&m, goal);
    if (rc || page == &local)
        cc_coverage_clear(page);
    return rc;
}
