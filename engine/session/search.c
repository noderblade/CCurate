/* Keep literal search cheap. Compound queries inspect the same catalog rows
 * and only resolve full content keys after cheap metadata tests succeed. */
#include "search.h"
#include "selection.h"
#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

struct range {
    uint64_t lo, hi;
    bool active, unknown;
};

enum state { any, verified, unverified, empty, rejected, reviewed, unreviewed };

struct cc_search {
    struct cc_project *p;
    const char *literal;
    char *text, *name, *path, *ext;
    uint32_t formats;
    struct range size, date, created, paths, sources;
    int source, plan;
    enum cc_kind kind;
    enum state status;
    struct cc_group_map *maps;
    size_t probes;
    bool indexed, need_plan, need_paths, need_sources, distinct;
    unsigned char **seen;
    cc_search_fn collect;
    struct cc_exceptions *omit;
};

void cc_search_omit(struct cc_search *q, struct cc_exceptions *list)
{
    q->omit = list;
}

static const char *const kinds[] = {"", "file", "dir", "link", "special", NULL};
static const char *const states[] = {"",         "verified", "unverified", "empty",
                                     "rejected", "reviewed", "unreviewed", NULL};

static int option(const char *const *names, const char *s)
{
    for (int i = 1; names[i]; i++)
        if (!strcmp(names[i], s))
            return i;
    return 0;
}

static int hex(unsigned char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    return ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}

static int next_term(char **in, char **term)
{
    char *p = *in;
    p += strspn(p, " \t");
    if (!*p)
        return 0;
    char *out = p;
    *term = p;
    bool quoted = false;
    while (*p && (quoted || (*p != ' ' && *p != '\t'))) {
        if (*p == '"') {
            p++;
            quoted = !quoted;
            continue;
        }
        if (*p == '\\') {
            p++;
            if (!*p)
                return -1;
            if (*p == 'x') {
                int a = hex(p[1]), b = a >= 0 ? hex(p[2]) : -1;
                if (b < 0 || !(a || b))
                    return -1;
                *out++ = (char)(a * 16 + b);
                p += 3;
                continue;
            }
        }
        *out++ = *p++;
    }
    *in = p + (*p != 0);
    *out = 0;
    return quoted ? -1 : 1;
}

enum unit { count, bytes, calendar };

static int endpoint(const char *s, enum unit unit, bool upper, uint64_t *out)
{
    uint64_t n = 0;
    const char *start = s;
    while (*s >= '0' && *s <= '9') {
        unsigned digit = *s++ - '0';
        if (n > (UINT64_MAX - digit) / 10)
            return -1;
        n = n * 10 + digit;
    }
    if (s == start)
        return -1;
    if (unit == calendar) {
        if (s - start != 4 || !n)
            return -1;
        if (!*s) {
            *out = n * 10000 + (upper ? 1231 : 101);
            return 0;
        }
        if (strlen(s) != 6 || s[0] != '-' || s[3] != '-' || strspn(s + 1, "0123456789") != 2 ||
            strspn(s + 4, "0123456789") != 2)
            return -1;
        int month = (s[1] - '0') * 10 + s[2] - '0', day = (s[4] - '0') * 10 + s[5] - '0';
        const int days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        bool leap = month == 2 && !(n % 4) && (n % 100 || !(n % 400));
        if (!month || month > 12 || !day || day > days[month] + leap)
            return -1;
        *out = n * 10000 + month * 100 + day;
        return 0;
    }
    if (unit == bytes && *s) {
        static const char *const units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", NULL};
        int i = 0;
        while (units[i] && strcasecmp(units[i], s))
            i++;
        if (!units[i] || n > (UINT64_MAX >> (10 * i)))
            return -1;
        n <<= 10 * i;
    } else if (*s)
        return -1;
    *out = n;
    return 0;
}

static int bounds(struct range *r, char *s, enum unit unit)
{
    if (r->active)
        return -1;
    r->active = true;
    if (unit == calendar && !strcmp(s, "unknown")) {
        r->unknown = true;
        return 0;
    }
    char *high = strstr(s, "..");
    if (high) {
        *high = 0;
        high += 2;
        if (!*high && !*s)
            return -1;
    } else
        high = s;
    r->hi = UINT64_MAX;
    if ((*s && endpoint(s, unit, false, &r->lo)) || (*high && endpoint(high, unit, true, &r->hi)))
        return -1;
    return r->lo > r->hi ? -1 : 0;
}

static int format_set(const char *list, uint32_t *mask)
{
    for (;;) {
        size_t len = strcspn(list, ",");
        unsigned i = 0;
        const char *name;
        while ((name = cc_format_name(i)) &&
               (strlen(name) != len || strncasecmp(name, list, len)))
            ++i;
        if (!len || !name || i >= 32)
            return -1;
        *mask |= UINT32_C(1) << i;
        if (!list[len])
            return 0;
        list += len + 1;
    }
}

static int parse(struct cc_search *q, char *field, struct cc_error *err)
{
    char *v = strchr(field, ':');
    if (!v || v == field || !v[1])
        return cc_fail(err, "Use a field and a nonempty value for each search filter");
    *v++ = 0;
    int rc = 0;
    if (!strcmp(field, "source") && q->source < 0) {
        q->source = cc_source_id(q->p, v);
        if (q->source < 0)
            for (size_t i = 0; i < q->p->count; i++)
                if (q->p->sources[i].catalog && !strcmp(q->p->sources[i].info->label, v)) {
                    if (q->source >= 0)
                        return cc_fail(err, "Source label is ambiguous. Use its UUID");
                    q->source = (int)i;
                }
        if (q->source < 0 || !q->p->sources[q->source].catalog)
            return cc_fail(err, "Choose a source label or UUID in the selected catalogs");
        return 0;
    }
    if (!strcmp(field, "name") && !q->name)
        q->name = v;
    else if (!strcmp(field, "path") && !q->path)
        q->path = v;
    else if (!strcmp(field, "ext") && !q->ext && *v != ',' && v[strlen(v) - 1] != ',' &&
             !strstr(v, ",,"))
        q->ext = v;
    else if (!strcmp(field, "format") && !q->formats)
        rc = format_set(v, &q->formats);
    else if (!strcmp(field, "distinct") && !q->distinct && !strcmp(v, "yes"))
        q->distinct = true;
    else if (!strcmp(field, "kind") && !q->kind)
        rc = (q->kind = option(kinds, v)) ? 0 : -1;
    else if (!strcmp(field, "status") && !q->status)
        rc = (q->status = option(states, v)) ? 0 : -1;
    else if (!strcmp(field, "plan") && q->plan < 0) {
        q->plan = !strcmp(v, "in") ? 1 : !strcmp(v, "out") ? 0 : -1;
        rc = q->plan < 0 ? -1 : 0;
    } else if (!strcmp(field, "size"))
        rc = bounds(&q->size, v, bytes);
    else if (!strcmp(field, "sources"))
        rc = bounds(&q->sources, v, count);
    else if (!strcmp(field, "paths"))
        rc = bounds(&q->paths, v, count);
    else if (!strcmp(field, "date") || !strcmp(field, "year"))
        rc = bounds(&q->date, v, calendar);
    else if (!strcmp(field, "created"))
        rc = bounds(&q->created, v, calendar);
    else
        return cc_fail(err, "Unknown or repeated search filter %.48s", field);
    if (rc)
        return cc_fail(err, "Invalid or repeated search filter %.48s", field);
    return 0;
}

static struct cc_search *open_query(struct cc_project *p, const char *query, bool browse,
                                    struct cc_error *err)
{
    if (p->missing && !browse) {
        cc_fail(err, "Search incomplete. Locate missing catalogs first");
        return NULL;
    }
    struct cc_search *q = calloc(1, sizeof(*q));
    if (!q) {
        cc_fail(err, "Cannot allocate search filters");
        return NULL;
    }
    q->p = p;
    q->source = q->plan = -1;
    if (strncmp(query, "? ", 2)) {
        size_t marks = strspn(query, "?");
        q->literal = query + (marks > 1 && query[marks] == ' ');
        return q;
    }
    q->text = strdup(query + 2);
    if (!q->text) {
        cc_fail(err, "Cannot allocate search text");
        goto fail;
    }
    char *cursor = q->text, *term = NULL;
    int rc;
    while ((rc = next_term(&cursor, &term)) > 0)
        if (parse(q, term, err))
            goto fail;
    if (!term || rc < 0) {
        cc_fail(err, "Enter search filters with balanced quotes and valid escapes");
        goto fail;
    }
    if (p->missing && (q->sources.active || q->paths.active)) {
        cc_fail(err, "Locate missing catalogs before filtering by source or path count");
        goto fail;
    }
    return q;
fail:
    cc_search_close(q);
    return NULL;
}

struct cc_search *cc_search_open(struct cc_project *p, const char *query, struct cc_error *err)
{
    return open_query(p, query, false, err);
}

/* Read-only browsing may use an incomplete project. Reports and bulk edits
 * keep using cc_search_open so they cannot silently adopt a smaller scope. */
struct cc_search *cc_search_browse(struct cc_project *p, const char *query, bool paged,
                                   struct cc_error *err)
{
    struct cc_search *q = open_query(p, query, true, err);
    if (q && p->missing && !paged && q->source < 0) {
        cc_search_close(q);
        cc_fail(err, "Use source:UUID or a paged search to inspect available catalogs");
        return NULL;
    }
    if (q && p->missing && !paged)
        cc_progress("Partial coverage. Counts include only the available catalogs.\n");
    return q;
}

bool cc_search_source(const struct cc_search *q, size_t id)
{
    return q->p->sources[id].catalog && (q->source < 0 || id == (size_t)q->source);
}

void cc_search_close(struct cc_search *q)
{
    if (!q)
        return;
    if (q->maps)
        for (size_t i = 0; i < q->p->count; i++) {
            free(q->maps[i].paths);
            free(q->maps[i].sources);
            free(q->maps[i].marked);
            free(q->maps[i].covered);
        }
    if (q->seen) {
        for (size_t i = 0; i < q->p->count; ++i) {
            free(q->seen[i]);
        }
        free(q->seen);
    }
    free(q->maps);
    free(q->text);
    free(q);
}

static bool inside(const struct range *r, uint64_t value)
{
    return !r->active || (value >= r->lo && value <= r->hi);
}

static bool day_in(const struct range *r, int64_t ns, bool missing)
{
    if (!r->active)
        return true;
    time_t sec = ns / 1000000000 - (ns % 1000000000 < 0);
    struct tm tm;
#ifdef _WIN32
    if (missing || gmtime_s(&tm, &sec))
#else
    if (missing || !gmtime_r(&sec, &tm))
#endif
        return r->unknown;
    uint64_t date = (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
    return !r->unknown && inside(r, date);
}

#ifdef _WIN32
static const char *find_text(const char *text, const char *part)
{
    size_t n = strlen(part);
    if (!n)
        return text;
    for (; *text; ++text)
        if (!strncasecmp(text, part, n))
            return text;
    return NULL;
}
#else
#define find_text strcasestr
#endif

static bool extension(const char *name, const char *list)
{
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name || !dot[1])
        return false;
    size_t len = strlen(dot + 1);
    while (*list) {
        size_t n = strcspn(list, ",");
        if (len == n && !strncasecmp(list, dot + 1, n))
            return true;
        list += n + (list[n] != 0);
    }
    return false;
}

static bool metadata(const struct cc_search *q, size_t id, const struct cc_entry *e)
{
    if (q->literal)
        return find_text(e->path, q->literal) != NULL;
    if ((q->kind && q->kind != e->kind) ||
        (q->formats && (!e->verified || !e->key.size ||
                        !(q->formats & (UINT32_C(1) << e->format_hint)))) ||
        (q->size.active && (e->kind != CC_FILE || !inside(&q->size, e->key.size))) ||
        ((q->paths.active || q->sources.active) && !e->verified) ||
        (q->path && !find_text(e->path, q->path)))
        return false;
    if (q->name || q->ext) {
        const char *name = strrchr(e->path, '/');
        name = name ? name + 1 : e->path;
        if ((q->name && !find_text(name, q->name)) ||
            (q->ext && (e->kind != CC_FILE || !extension(name, q->ext))))
            return false;
    }
    if (!day_in(&q->date, e->mtime_ns, false) || !day_in(&q->created, e->btime_ns, !e->btime_ns))
        return false;
    switch (q->status) {
    case verified:
        return e->verified;
    case unverified:
        return e->kind == CC_FILE && !e->verified;
    case empty:
        return e->verified && !e->key.size;
    case rejected:
        return cc_rejected(q->p, id, e->path);
    case reviewed:
    case unreviewed:
        return cc_reviewed(q->p, id, e->path) == (q->status == reviewed);
    default:
        return true;
    }
}

/* A narrow query needs only a few direct full-key lookups. For a broad
 * count filter, switch once to a sorted merge across all catalogs. */
static int index_counts(struct cc_search *q, struct cc_error *err)
{
    for (size_t i = 0; i < q->p->count; i++) {
        if (!cc_search_source(q, i))
            continue;
        size_t n = q->p->sources[i].info->groups;
        if (!n)
            continue;
        struct cc_group_map *m = q->maps + i;
        if (q->sources.active || q->need_sources)
            m->sources = calloc(n, sizeof(*m->sources));
        if (q->paths.active || q->need_paths)
            m->paths = calloc(n, sizeof(*m->paths));
        if (q->need_plan)
            m->covered = calloc((n + 7) / 8, 1);
        if ((!m->sources && (q->sources.active || q->need_sources)) ||
            (!m->paths && (q->paths.active || q->need_paths)) || (!m->covered && q->need_plan))
            return cc_fail(err, "Cannot allocate project multiplicity table");
    }
    /* A reader can borrow an explicit subset of a saved project. A source
     * filter narrows returned rows only. Multiplicity still spans all
     * checked catalogs, with map slots in the exact order of this merge. */
    size_t available = 0;
    for (size_t i = 0; i < q->p->count; ++i)
        available += q->p->sources[i].catalog != NULL;
    if (available == q->p->count) {
        if (cc_group_maps(q->p, q->maps, NULL, err))
            return -1;
    } else {
        struct cc_group_map *maps = calloc(available, sizeof(*maps));
        char **ids = calloc(available, sizeof(*ids));
        if (!available || !maps || !ids) {
            free(ids);
            free(maps);
            return cc_fail(err, "Cannot collect selected search catalogs");
        }
        size_t used = 0;
        for (size_t i = 0; i < q->p->count; ++i) {
            if (q->p->sources[i].catalog) {
                maps[used] = q->maps[i];
                ids[used++] = q->p->sources[i].uuid;
            }
        }
        struct cc_totals unused;
        int rc = cc_scope_maps(q->p, (int)available, ids, maps, &unused, err);
        free(ids);
        free(maps);
        if (rc)
            return -1;
    }
    q->indexed = true;
    return 0;
}

/* Apply the filters before coalescing aliases. A search for a secondary
 * name must retain that matching path as its representative. A bitmap of
 * local group ordinals is enough once future catalogs are joined by key. */
static int first_match(struct cc_search *q, size_t id, uint32_t ordinal, const struct cc_key *key,
                       struct cc_error *err)
{
    if (q->seen[id] && (q->seen[id][ordinal / 8] & (1u << (ordinal % 8)))) {
        return 0;
    }
    for (size_t j = id; j < q->p->count; ++j) {
        struct cc_source *s = &q->p->sources[j];
        if (!cc_search_source(q, j) || !s->info->groups) {
            continue;
        }
        uint64_t index = ordinal;
        if (j != id) {
            struct cc_group group;
            int rc = cc_find(s->catalog, key, &group, err);
            if (rc < 0) {
                return -1;
            }
            if (rc) {
                continue;
            }
            index = group.index;
        }
        if (!q->seen[j]) {
            q->seen[j] = calloc((s->info->groups + 7) / 8, 1);
        }
        if (!q->seen[j] || index >= s->info->groups) {
            return cc_fail(err, "Cannot index the filtered content");
        }
        q->seen[j][index / 8] |= 1u << (index % 8);
    }
    return 1;
}

static int examine(struct cc_search *q, size_t id, struct cc_entry *e, uint64_t *offset,
                   uint64_t *limit, cc_match_fn visit, void *context, struct cc_error *err)
{
    if (!metadata(q, id, e))
        return 0;
    struct cc_source *s = q->p->sources + id;
    bool content = e->verified && e->key.size;
    bool filter = q->paths.active || q->sources.active || q->need_paths || q->need_sources;
    if (q->distinct && !content) {
        return 0;
    }
    if (!q->distinct && !filter && q->plan < 0 && *offset) {
        (*offset)--;
        return 0;
    }
    uint64_t paths = e->verified, sources = e->verified;
    bool full = false;
    uint32_t ordinal = 0;
    if (content && (q->distinct || filter || visit || q->need_plan)) {
        if (cc_group_ref(s->catalog, e->row, &ordinal, err))
            return -1;
        if ((filter || q->need_plan) && !q->indexed && ++q->probes == 4096 && index_counts(q, err))
            return -1;
        if (q->indexed) {
            struct cc_group_map *m = q->maps + id;
            if (m->paths)
                paths = m->paths[ordinal];
            if (m->sources)
                sources = m->sources[ordinal];
            if ((m->paths && !inside(&q->paths, m->paths[ordinal])) ||
                (m->sources && !inside(&q->sources, m->sources[ordinal])))
                return 0;
        }
    }
    /* Building an order needs full keys only for direct probes. The
     * per-source maps above were populated by a full-key sorted merge. */
    bool need_key =
        q->collect ? (content && !q->indexed && (filter || q->need_plan)) : visit || !q->literal;
    if (e->verified && (need_key || q->distinct)) {
        uint64_t row = e->row;
        cc_entry_clear(e);
        if (cc_row(s->catalog, row, e, err))
            return -1;
    }
    bool covered = false;
    if (q->collect && content && q->indexed && q->need_plan)
        covered = q->maps[id].covered[ordinal / 8] & (1u << (ordinal % 8));
    else if (!q->collect || q->need_plan)
        covered = (!q->literal || q->collect) && cc_covered(q->p, e, id);
    if (q->plan >= 0 && covered != q->plan)
        return 0;
    if (content && filter && !q->indexed) {
        if (cc_matches(q->p, &e->key, NULL, &paths, &sources, err))
            return -1;
        full = true;
    }
    if (filter && (!q->indexed || !content) &&
        (!inside(&q->paths, paths) || !inside(&q->sources, sources)))
        return 0;
    if (q->distinct) {
        int first = first_match(q, id, ordinal, &e->key, err);
        if (first <= 0) {
            return first;
        }
    }
    /* A deselected representative must not promote a duplicate. Apply
     * exceptions after distinct selection, before counting group totals. */
    if (q->omit && cc_exception_hit(q->omit, id, e->row))
        return 0;
    if (*offset) {
        (*offset)--;
        return 0;
    }
    (*limit)--;
    if (q->collect)
        return q->collect(context, id, e, paths, sources, covered, err);
    if (visit) {
        if (content) {
            struct cc_group_map *m = q->maps + id;
            if (!m->marked)
                m->marked = calloc((s->info->groups + 7) / 8, 1);
            if (!m->marked)
                return cc_fail(err, "Cannot allocate matching content set");
            m->marked[ordinal / 8] |= 1u << (ordinal % 8);
        }
        return visit(s->uuid, e, 1, 1, context);
    }
    if (!q->literal && content && !full && cc_matches(q->p, &e->key, NULL, &paths, &sources, err))
        return -1;
    fprintf(cc_output(), "match\t%s\t", s->uuid);
    escaped(e->path);
    fprintf(cc_output(), "\t%" PRIu64, e->key.size);
    if (!q->literal)
        fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%d\t%d\t%s\t%" PRId64, paths, sources,
                covered, e->verified, kinds[e->kind], e->mtime_ns);
    if (q->p->missing)
        fputs("\tpartial-coverage", cc_output());
    fputc('\n', cc_output());
    return ferror(cc_output()) ? cc_fail(err, "Search output failed") : 0;
}

int cc_search_run(struct cc_search *q, uint64_t offset, uint64_t limit, cc_match_fn visit,
                  void *context, struct cc_totals *totals, struct cc_error *err)
{
    if (q->distinct) {
        q->seen = calloc(q->p->count + 1, sizeof(*q->seen));
        if (!q->seen) {
            return cc_fail(err, "Cannot allocate content cursors");
        }
    }
    if (visit || q->sources.active || q->paths.active || q->need_sources || q->need_paths ||
        q->need_plan) {
        q->maps = calloc(q->p->count + 1, sizeof(*q->maps));
        if (!q->maps)
            return cc_fail(err, "Cannot allocate search cursors");
    }
    for (size_t id = 0; id < q->p->count && limit; id++) {
        if (!cc_search_source(q, id))
            continue;
        struct cc_source *s = q->p->sources + id;
        for (uint64_t row = 0; row < s->info->rows && limit; row++) {
            if (cc_cancelled)
                return cc_fail(err, "Search cancelled");
            if (q->collect && !(row & 65535) && cc_active_job && cc_active_job->progress)
                cc_progress("Searching %" PRIu64 " of %" PRIu64 "    /    %" PRIu64
                            " of %" PRIu64 " entries",
                            (uint64_t)id + 1, (uint64_t)q->p->count, row, s->info->rows);
            struct cc_entry e = {0};
            int rc = cc_row_meta(s->catalog, row, &e, err);
            if (!rc)
                rc = examine(q, id, &e, &offset, &limit, visit, context, err);
            cc_entry_clear(&e);
            if (rc)
                return -1;
        }
    }
    return visit ? cc_group_maps(q->p, q->maps, totals, err) : 0;
}

int cc_search_collect(struct cc_search *q, bool paths, bool sources, bool plan, cc_search_fn fn,
                      void *ctx, struct cc_error *err)
{
    q->collect = fn;
    q->need_paths = paths;
    q->need_sources = sources;
    q->need_plan = (plan || q->plan >= 0) && q->p->n;
    return cc_search_run(q, 0, UINT64_MAX, NULL, ctx, NULL, err);
}
