/* Offline project reports describe decisions and catalog evidence. Execution
 * outcomes belong to the separate, destination-backed archive export. */
#include "ccurate/report_text.h"
#include "ccurate/review_reply.h"
#include "ccurate/embedded.h"
#include "internal.h"
#include "search.h"
#include "selection.h"
#include "usage_groups.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct report {
    FILE *out;
    struct cc_project *p;
    struct cc_error *err;
    bool html, json, usage, preview;
    struct cc_review_reply *reply;
    unsigned examples;
    uint64_t unresolved;
    bool *contributors;
    size_t sources;
    struct cc_totals total;
    uint64_t files, logical, unknown, empty;
};

struct row {
    const char *type, *name, *uuid, *path, *dest, *state, *filter, *value, *time, *digest;
    const char *verification, *metadata, *availability, *scanned, *units;
    const struct cc_totals *total;
    uint64_t files, logical, unknown, empty, sources, partial;
    bool inventory;
    const char *grouping, *measure, *child, *bucket;
    const struct cc_usage_bucket *usage;
};

static const char *const fields[] = {
    "type",   "name",           "uuid",          "path",   "destination",   "status",
    "filter", "value",          "utc",           "sha512", "verification",  "metadata",
    "availability", "scanned_utc", "units",      "encoding", "groups",
    "bytes",  "covered_groups", "covered_bytes", "files",  "logical_bytes", "unverified",
    "empty",  "sources", "metadata_partial",
};

static const char *const usage_fields[] = {"grouping", "measure", "child_filter", "bucket",
                                            "repeated_bytes", "potential_growth", "unverified_bytes"};

static int emit(struct report *r, const struct row *row)
{
    FILE *out = r->out;
    if (r->preview) {
        if (!strcmp(row->type, "source"))
            r->unresolved += row->unknown;
        if (row->path && *row->path && strcmp(row->type, "scope") && r->examples < 5) {
            if (r->reply) {
                struct cc_report_preview *page = &r->reply->report;
                char *path = strdup(row->path);
                if (!path)
                    return cc_fail(r->err, "Out of memory copying report sample");
                page->examples[page->count].path = path;
                if (row->uuid && *row->uuid)
                    memcpy(page->examples[page->count].uuid, row->uuid, 37);
                ++page->count;
            } else {
                fprintf(out, "example\t%s\t", row->uuid ? row->uuid : "");
                escaped(row->path);
                fputc('\n', out);
            }
            ++r->examples;
        } else if (!strcmp(row->type, "total")) {
            const struct cc_totals *t = row->total;
            if (r->reply) {
                struct cc_report_preview *page = &r->reply->report;
                page->usage = r->usage;
                page->files = row->files;
                page->logical = row->logical;
                page->bytes = t->bytes;
                page->covered_bytes = t->covered_bytes;
                page->groups = t->groups;
                page->covered_groups = t->covered_groups;
                page->empty = row->empty;
                page->sources = row->sources;
                page->unknown = row->unknown;
                page->unresolved = r->unresolved;
                page->pending = row->usage ? row->usage->pending : 0;
                return cc_cancelled ? cc_fail(r->err, "Report preview cancelled") : 0;
            }
            if (!r->usage)
                fprintf(out,
                        "coverage\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                        "\t%" PRIu64 "\n",
                        t->covered_groups, t->groups, t->covered_bytes, row->empty, row->sources,
                        r->unresolved);
            fprintf(out, "summary\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t",
                    row->files, row->logical, t->bytes, row->unknown);
            if (row->usage)
                fprintf(out, "%" PRIu64, row->usage->pending);
            fprintf(out, "\t%" PRIu64 "\n", t->bytes - t->covered_bytes);
        }
        return cc_cancelled ? cc_fail(r->err, "Report preview cancelled") : 0;
    }
    const char *text[] = {row->type,  row->name,   row->uuid,  row->path, row->dest,
                          row->state, row->filter, row->value, row->time, row->digest,
                          row->verification, row->metadata, row->availability, row->scanned,
                          row->units};
    const char *extra[] = {row->grouping, row->measure, row->child, row->bucket};
    size_t strings = sizeof(text) / sizeof(*text);
    size_t base = sizeof(fields) / sizeof(*fields);
    size_t end = base + (r->usage ? sizeof(usage_fields) / sizeof(*usage_fields) : 0);
    bool raw = true, header = !row->type;
    if (r->json)
        for (size_t i = 0; i < strings; i++)
            if (text[i] && !cc_utf8(text[i]))
                raw = false;
    if (r->json && r->usage)
        for (size_t i = 0; i < sizeof(extra) / sizeof(*extra); i++)
            if (extra[i] && !cc_utf8(extra[i]))
                raw = false;
    struct cc_totals t = row->total ? *row->total : (struct cc_totals){0};
    uint64_t numbers[] = {t.groups,     t.bytes,      t.covered_groups, t.covered_bytes, row->files,
                          row->logical, row->unknown, row->empty,       row->sources, row->partial};
    _Static_assert(sizeof(fields) / sizeof(*fields) ==
                       sizeof(text) / sizeof(*text) + 1 + sizeof(numbers) / sizeof(*numbers),
                   "Mismatched report schema");
    if (r->html)
        fputs("<tr>", out);
    if (r->json)
        fputc('{', out);
    for (size_t i = 0; i < end; i++) {
        const char *field = i < base ? fields[i] : usage_fields[i - base];
        const char *s = NULL;
        bool numeric = false;
        char value[32];
        if (header)
            s = field;
        else if (i >= base) {
            size_t k = i - base;
            if (k < sizeof(extra) / sizeof(*extra))
                s = extra[k];
            else if (row->usage) {
                const struct cc_usage_bucket *b = row->usage;
                uint64_t amount = k == 4 ? b->bytes - b->distinct - b->pending
                                : k == 5 ? b->growth : b->pending;
                snprintf(value, sizeof(value), "%" PRIu64, amount);
                numeric = true;
                s = value;
            }
        } else if (i < strings)
            s = text[i];
        else if (i == strings)
            s = r->json ? (raw ? "utf8" : "bytes") : "escaped";
        else {
            size_t k = i - strings - 1;
            if (k < 2    ? row->total != NULL
                : k < 4  ? row->total && strcmp(row->type, "source")
                : k == 8 ? row->sources > 0 || !strcmp(row->type, "scope") || !strcmp(row->type, "total")
                : k == 9 ? !strcmp(row->type, "source") && row->inventory
                         : row->inventory) {
                snprintf(value, sizeof(value), "%" PRIu64, numbers[k]);
                numeric = true;
                s = value;
            }
        }
        if (r->json) {
            if (!s)
                continue;
            fprintf(out, "%s\"%s\":", i ? "," : "", field);
            if (numeric)
                fputs(s, out);
            else
                cc_json_string(out, s, raw);
        } else {
            if (r->html)
                fputs(header ? "<th scope=\"col\">" : "<td>", out);
            else
                fputs(i ? ",\"" : "\"", out);
            if (s)
                cc_table_field(out, s, r->html, !header);
            fputs(r->html ? (header ? "</th>" : "</td>") : "\"", out);
        }
    }
    fputs(r->html ? "</tr>\n" : r->json ? "}\n" : "\r\n", out);
    return ferror(out) || cc_cancelled ? cc_fail(r->err, "Report write failed or cancelled") : 0;
}

static int inventory(struct report *r, uint64_t files, uint64_t logical, uint64_t unknown,
                     uint64_t empty)
{
    if (files > UINT64_MAX - r->files || logical > UINT64_MAX - r->logical)
        return cc_fail(r->err, "Report exceeds 64-bit totals");
    r->files += files;
    r->logical += logical;
    r->unknown += unknown;
    r->empty += empty;
    return 0;
}

static int file_row(struct report *r, const char *uuid, struct cc_entry *e, uint64_t paths,
                    size_t sources, bool group)
{
    char digest[129];
    bool verified = e->kind == CC_FILE && e->verified;
    bool covered = cc_covered(r->p, e, cc_source_id(r->p, uuid));
    if (verified)
        cc_hex(e->key.sha512, 64, digest);
    if (e->kind == CC_FILE &&
        (e->key.size > UINT64_MAX / paths ||
         inventory(r, paths, paths * e->key.size, !verified, verified && !e->key.size)))
        return cc_fail(r->err, "Report size overflow");
    struct cc_totals t = {1, e->key.size, covered, covered ? e->key.size : 0};
    struct row row = {.type = group ? "group" : "selection",
                      .total = group ? &t : NULL,
                      .uuid = uuid,
                      .path = e->path,
                      .state = e->kind == CC_DIR    ? "directory"
                               : e->kind != CC_FILE ? "special"
                               : !verified          ? "unverified"
                               : covered            ? "planned"
                                                    : "outside",
                      .verification = e->kind != CC_FILE ? "not applicable"
                                      : verified ? "indexed SHA-512" : "unverified",
                      .metadata = group ? "representative path only"
                                  : e->meta_flags & CC_META_INCOMPLETE ? "partial"
                                                                        : "indexed",
                      .digest = verified ? digest : NULL,
                      .sources = sources,
                      .inventory = e->kind == CC_FILE,
                      .files = paths,
                      .logical = paths * e->key.size,
                      .unknown = !verified,
                      .empty = !e->key.size && verified};
    return emit(r, &row);
}

static void add_key(struct report *r, const struct cc_key *key)
{
    r->total.groups++;
    r->total.bytes += key->size;
    struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = *key};
    if (cc_covered(r->p, &e, 0)) {
        r->total.covered_groups++;
        r->total.covered_bytes += key->size;
    }
}

static int group_row(const char *uuid, struct cc_entry *e, uint64_t paths, size_t sources,
                     void *context)
{
    struct report *r = context;
    if (!paths || e->kind != CC_FILE || !e->verified || !e->key.size)
        return cc_fail(r->err, "Invalid verified group");
    if (file_row(r, uuid, e, paths, sources, true))
        return -1;
    add_key(r, &e->key);
    return 0;
}

static int search_row(const char *uuid, struct cc_entry *e, uint64_t paths, size_t sources,
                      void *context)
{
    return file_row(context, uuid, e, paths, sources, false);
}

struct result_scope {
    struct report *r;
    const struct cc_source *directory;
    uint8_t *seen;
};

/* A group result already has one row per key. A directory can have many
 * names for the same key, so keep one bit per local group, never paths. */
static int selected_row(const char *uuid, struct cc_entry *e, uint64_t paths, size_t sources,
                        void *context)
{
    struct result_scope *scope = context;
    struct report *r = scope->r;
    if (file_row(r, uuid, e, paths, sources, false))
        return -1;
    if (e->kind != CC_FILE || !e->verified || !e->key.size)
        return 0;
    if (scope->directory) {
        uint32_t group;
        if (cc_group_ref(scope->directory->catalog, e->row, &group, r->err) ||
            group >= scope->directory->info->groups)
            return cc_fail(r->err, "Invalid selected directory content");
        uint8_t mask = 1u << (group % 8);
        if (scope->seen[group / 8] & mask)
            return 0;
        scope->seen[group / 8] |= mask;
    }
    add_key(r, &e->key);
    return 0;
}

static int selected_results(struct report *r, int n, char **args, bool directory, int prefix)
{
    struct result_scope scope = {.r = r};
    if (directory) {
        int id = cc_source_id(r->p, args[prefix + 1]);
        if (id < 0 || !r->p->sources[id].info)
            return cc_fail(r->err, "Selected catalog unavailable");
        scope.directory = &r->p->sources[id];
        uint64_t groups = scope.directory->info->groups;
        if (groups > UINT32_MAX || !(scope.seen = calloc(groups / 8 + 1, 1)))
            return cc_fail(r->err, "Cannot allocate the directory report index");
    }
    int rc = cc_visit_selected(r->p, n, args, selected_row, &scope, r->err);
    free(scope.seen);
    return rc;
}

struct selected_path {
    int id;
    const char *path;
};

static int by_name(const void *x, const void *y)
{
    const struct selected_path *a = x, *b = y;
    return a->id == b->id ? strcmp(a->path, b->path) : a->id < b->id ? -1 : 1;
}

static int by_key(const void *x, const void *y)
{
    return cc_key_cmp(x, y);
}

static int selection(struct report *r, int single, int n, char **paths)
{
    struct cc_key *keys = calloc(n, sizeof(*keys));
    struct selected_path *sorted = calloc(n, sizeof(*sorted));
    int rc = -1;
    if (!keys || !sorted) {
        cc_fail(r->err, "Cannot allocate selected path list");
        goto done;
    }
    for (int i = 0; i < n; ++i) {
        sorted[i].id = single < 0 ? cc_source_id(r->p, paths[2 * i]) : single;
        sorted[i].path = single < 0 ? paths[2 * i + 1] : paths[i];
        if (sorted[i].id < 0 || !r->p->sources[sorted[i].id].catalog) {
            cc_fail(r->err, "Selected catalog unavailable");
            goto done;
        }
    }
    qsort(sorted, n, sizeof(*sorted), by_name);
    int count = 0;
    for (int i = 0; i < n; i++) {
        struct cc_entry e = {0};
        struct cc_source *s = &r->p->sources[sorted[i].id];
        if (!cc_valid_path(sorted[i].path) || (i && !by_name(sorted + i - 1, sorted + i)) ||
            cc_lookup(s->catalog, sorted[i].path, &e, r->err)) {
            cc_entry_clear(&e);
            cc_fail(r->err, "Choose distinct indexed paths from this source");
            goto done;
        }
        if (e.verified && e.kind == CC_FILE && e.key.size)
            keys[count++] = e.key;
        int failed = file_row(r, s->uuid, &e, 1, 1, false);
        cc_entry_clear(&e);
        if (failed)
            goto done;
    }
    qsort(keys, count, sizeof(*keys), by_key);
    for (int i = 0; i < count; i++)
        if (!i || cc_key_cmp(keys + i, keys + i - 1))
            add_key(r, keys + i);
    rc = 0;
done:
    free(sorted);
    free(keys);
    return rc;
}

static int plan(struct report *r, const bool *selected, bool whole)
{
    struct cc_project *p = r->p;
    for (size_t i = 0; i < p->n; i++) {
        const struct cc_selection *a = p->items + i;
        bool generated = a->source == CC_NO_SOURCE;
        if (generated ? !whole : !selected[a->source])
            continue;
        char digest[129];
        cc_hex(a->key.sha512, 64, digest);
        struct row row = {.type = "plan",
                          .uuid = generated ? "" : p->sources[a->source].uuid,
                          .path = a->path,
                          .dest = a->dest,
                          .state = p->approved ? "approved decision" : "draft decision",
                          .verification = "plan only, copy unknown",
                          .digest = a->kind == CC_FILE ? digest : NULL,
                          .inventory = true,
                          .files = a->kind == CC_FILE,
                          .logical = a->key.size,
                          .empty = a->kind == CC_FILE && !a->key.size};
        if (emit(r, &row))
            return -1;
        for (uint32_t j = 1; j < a->n_facts; j++) {
            const struct cc_fact *f = a->facts + j;
            size_t id = p->stamps[f->stamp].source;
            if (!selected[id])
                continue;
            struct row other = {.type = "alias",
                                .uuid = p->sources[id].uuid,
                                .path = f->alias,
                                .dest = a->dest,
                                .state = "recorded origin",
                                .verification = "approval evidence, copy unknown",
                                .digest = digest};
            if (emit(r, &other))
                return -1;
        }
    }
    return 0;
}

static int usage_member(void *context, const struct cc_source *s, const struct cc_entry *e,
                        const char *bucket, bool covered)
{
    struct report *r = context;
    time_t when = (time_t)s->info->scanned;
    char date[32];
    struct tm utc;
    bool dated = when > 0 && gmtime_r(&when, &utc) &&
                 strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%SZ", &utc);
    size_t index = s - r->p->sources;
    if (!r->contributors[index]) {
        r->contributors[index] = true;
        ++r->sources;
    }
    const struct row row = {.type = "selection",
                            .uuid = s->uuid,
                            .name = s->info->label,
                            .path = e->path,
                            .bucket = bucket,
                            .scanned = dated ? date : "full scan required",
                            .availability = s->volume_conflict ? "binding conflict"
                                            : s->online        ? "connected"
                                                               : "offline",
                            .verification = !e->verified   ? "unverified"
                                            : !e->key.size ? "empty file"
                                                           : "indexed SHA-512",
                            .state = !e->verified ? "unknown"
                                     : covered    ? "planned"
                                                  : "outside plan",
                            .inventory = true,
                            .files = 1,
                            .logical = e->key.size,
                            .unknown = !e->verified,
                            .empty = e->verified && !e->key.size};
    return emit(r, &row);
}

static int usage_summary(void *context, const struct cc_usage_bucket *b)
{
    struct report *r = context;
    struct cc_totals t = {b->groups, b->distinct, b->groups - b->outside, b->distinct - b->growth};
    const struct row row = {.type = b->name ? "bucket" : "total",
                            .bucket = b->name,
                            .state = "Distinct verified nonempty content. Growth is estimated.",
                            .total = &t,
                            .inventory = true,
                            .files = b->files,
                            .logical = b->bytes,
                            .unknown = b->unknown,
                            .empty = b->empty,
                            .sources = b->name ? 0 : r->sources,
                            .usage = b};
    return emit(r, &row);
}

static int usage_report(struct report *r, int n, char **args, const char *date)
{
    bool scoped = !strcmp(args[1], "--usage-scope");
    if (scoped ? n < 9 : n != 9 && n != 10)
        return cc_fail(r->err, "Specify Disk Usage scope, grouping, measure and filters");
    const char *measures[] = {"logical", "files",      "distinct", "repeated",
                              "growth",  "unverified", NULL};
    size_t measure = 0;
    while (measures[measure] && strcmp(measures[measure], args[5]))
        ++measure;
    bool eligible = !strcmp(args[6], "eligible");
    if (!measures[measure] || (!eligible && strcmp(args[6], "all")))
        return cc_fail(r->err, "Invalid Disk Usage measure or eligibility");
    int id = -1;
    if (scoped) {
        if (strcmp(args[2], "-") && (id = cc_source_id(r->p, args[2])) < 0)
            return cc_fail(r->err, "Unknown source");
    } else if (!strcmp(args[2], "--all")) {
        if (*args[3] || *args[8])
            return cc_fail(r->err, "Select a source before restricting folder names");
    } else {
        id = cc_source_id(r->p, args[2]);
        uint64_t first, count;
        if (id < 0 || !r->p->sources[id].catalog ||
            cc_children(r->p->sources[id].catalog, args[3], &first, &count, r->err))
            return cc_fail(r->err, "Locate the selected source and directory");
    }
    const char *bucket = scoped ? (*args[7] ? args[7] : NULL) : n == 10 ? args[9] : NULL;
    size_t count = id >= 0 ? 1 : r->p->count;
    int start = 9;
    if (scoped && !strcmp(args[8], "matches")) {
        int prefix = cc_exception_prefix(n - start, args + start, r->err);
        if (prefix < 0)
            return -1;
        start += prefix;
    }
    bool statistic = scoped && !strcmp(args[8], "matches") && n >= start + 3 &&
                     !strcmp(args[start], "statistic");
    if (scoped && id < 0) {
        const char *subject = args[8];
        int at = start;
        if (statistic) {
            subject = args[start + 2];
            at = start + 3;
            if (!strcmp(subject, "chart") && n - at >= 6) {
                if (strcmp(args[at], "-"))
                    count = 1;
                subject = args[at + 5];
                at += 6;
            }
        }
        /* The outer matches wrapper carries the metric. Report the source
         * population of its predicate, independently of the visible bucket. */
        if (!strcmp(subject, "matches") && at < n) {
            int prefix = cc_exception_prefix(n - at, args + at, r->err);
            if (prefix < 0)
                return -1;
            at += prefix;
            if (at < n)
                subject = args[at++];
        }
        if (!strcmp(subject, "source") || !strcmp(subject, "folder") ||
            !strcmp(subject, "entry") || !strcmp(subject, "directory")) {
            count = 1;
        } else if (!strcmp(subject, "sources") || !strcmp(subject, "contribution") ||
                   !strcmp(subject, "pair")) {
            count = n - at;
        } else if (!strcmp(subject, "groups") && n - at > 2) {
            count = n - at - 2;
        } else if (!strcmp(subject, "search") && n - at == 1) {
            struct cc_search *query = cc_search_open(r->p, args[at], r->err);
            if (!query)
                return -1;
            count = 0;
            for (size_t i = 0; i < r->p->count; ++i)
                count += cc_search_source(query, i);
            cc_search_close(query);
        } else if (!strcmp(subject, "selection")) {
            count = 0;
            for (int i = at; i < n; i += 2) {
                int source = cc_source_id(r->p, args[i]);
                if (source < 0)
                    return cc_fail(r->err, "Unknown selected source");
                if (!r->contributors[source]) {
                    r->contributors[source] = true;
                    ++count;
                }
            }
        } else if (!strcmp(subject, "plan")) {
            count = 0;
            for (size_t i = 0; i < r->p->n; ++i) {
                const struct cc_selection *item = r->p->items + i;
                if (item->kind == CC_FILE && !r->contributors[item->source] &&
                    (!*args[3] || cc_under(args[3], item->dest))) {
                    r->contributors[item->source] = true;
                    ++count;
                }
            }
        }
        memset(r->contributors, 0, r->p->count * sizeof(*r->contributors));
    }
    const struct row intro = {
        .type = "scope",
        .name = r->p->name,
        .time = date,
        .filter = "usage",
        .value = scoped ? args[8] : args[7],
        .uuid = id < 0 ? NULL : args[2],
        .path = args[3],
        .units = "bytes",
        .grouping = args[4],
        .measure = args[5],
        .state = eligible && cc_active_job && cc_active_job->mask
                     ? "unsecured at Files check, rejected paths excluded"
                     : args[6],
        .child = scoped ? NULL : args[8],
        .bucket = bucket,
        .sources = count,
        .verification = "indexed facts only, live bytes and copies unchecked",
        .metadata = "Known sources use project catalogs. Shared groups count once in the union."};
    if (emit(r, &intro))
        return -1;
    const struct cc_usage_writer writer = {r, usage_member, usage_summary};
    if (scoped) {
        /* A bucket export must not disclose unrelated marks, omitted paths,
         * destination roots or private evidence tokens. */
        int end = n;
        if (!strcmp(args[8], "selection"))
            end = start;
        if (!strcmp(args[8], "matches") && start < n && !strcmp(args[start], "directory") &&
            n - start > 5)
            end = start + 5;
        if (statistic) {
            const char *subject = args[start + 2];
            if (!strcmp(subject, "selection") || !strcmp(subject, "matches") ||
                !strcmp(subject, "chart") || !strcmp(subject, "entry"))
                end = start + 3;
        }
        for (int i = start; i < end; ++i) {
            struct row item = {.type = "scope-argument", .filter = args[8], .value = args[i]};
            if (emit(r, &item))
                return -1;
        }
        return cc_usage_scoped(r->p, id, args[3], args[4], 0, UINT64_MAX, bucket, eligible, n - 8,
                               args + 8, &writer, r->err);
    }
    return cc_usage_export(r->p, id, args[3], args[4], bucket, args[7], eligible,
                           *args[8] ? args[8] : NULL, &writer, r->err);
}

int cc_report(struct cc_project *p, int n, char **args, struct cc_error *err)
{
    struct report r = {.p = p,
                       .out = cc_output(),
                       .err = err,
                       .json = !strcmp(args[0], "jsonl"),
                       .html = !strcmp(args[0], "html")};
    r.usage = n > 1 && (!strcmp(args[1], "--usage") || !strcmp(args[1], "--usage-scope"));
    r.preview = !strcmp(args[0], "preview");
    if (r.preview && cc_active_job && cc_active_job->review_reply) {
        r.reply = cc_active_job->review_reply;
        r.reply->kind = CC_REVIEW_REPORT;
        memcpy(r.reply->snapshot, p->snapshot, sizeof(r.reply->snapshot));
    }
    if (!r.preview && !r.json && !r.html && strcmp(args[0], "csv"))
        return cc_fail(err, "Expected csv, jsonl or html");
    bool groups = n > 1 && !strcmp(args[1], "--groups"),
         mixed = n > 1 && !strcmp(args[1], "--mixed"),
         paths = mixed || (n > 1 && !strcmp(args[1], "--paths")),
         search = n > 1 && !strcmp(args[1], "--search");
    bool matches = n > 1 && !strcmp(args[1], "--matches");
    int selected_n = n - 2;
    char **selected_args = matches ? args + 2 : NULL;
    int prefix = matches ? cc_exception_prefix(selected_n, selected_args, err) : 0;
    if (prefix < 0)
        return -1;
    /* Keep selected_args intact for the visitor. The metadata below
     * addresses the underlying scope, independent of its exceptions. */
    args += prefix;
    n -= prefix;
    if (matches && n == 4 && !strcmp(args[2], "search")) {
        search = true;
        matches = false;
        ++args;
        --n;
    }
    const char *kind = matches && n > 2 ? args[2] : "";
    bool directory = !strcmp(kind, "directory"), pair = !strcmp(kind, "pair"),
         single = !strcmp(kind, "single"), marked_groups = !strcmp(kind, "groups");
    if (matches && !((directory && (n == 7 || n == 9)) || (pair && n == 5) || (single && n == 4) ||
                     (marked_groups && n >= 5) || (!strcmp(kind, "content") && n == 3)))
        return cc_fail(err, "Specify a directory, group, pair, single or content selection");
    if (search && n != 3)
        return cc_fail(err, "Specify one global search query");
    if (((groups || paths) && n < 4) || (mixed && n % 2))
        return cc_fail(err, "Specify a group filter or selected paths");
    int ids = search || mixed || r.usage ? 0 : paths ? 1 : n - (groups ? 4 : 1);
    char **scope = args + (paths ? 2 : groups ? 4 : 1);
    if (matches) {
        scope = args + (marked_groups ? 5 : 3);
        ids = directory ? 1 : pair ? 2 : marked_groups ? n - 5 : 0;
    }
    size_t count = ids ? (size_t)ids : p->count;
    bool *selected = calloc(p->count + 1, sizeof(*selected));
    if (!selected)
        return cc_fail(err, "Cannot allocate report scope");
    int rc = -1;
    struct cc_search *q = search ? cc_search_open(p, args[2], err) : NULL;
    if (search && !q)
        goto done;
    size_t included = 0;
    if (mixed) {
        for (int i = 2; i < n; i += 2) {
            int id = cc_source_id(p, args[i]);
            if (id < 0 || !p->sources[id].info) {
                cc_fail(err, "Every selected source must have a readable catalog");
                goto done;
            }
            if (!selected[id]) {
                selected[id] = true;
                ++included;
            }
        }
    }
    for (size_t i = 0; !mixed && !r.usage && i < count; i++) {
        if (q && !cc_search_source(q, i))
            continue;
        int id = ids ? cc_source_id(p, scope[i]) : (int)i;
        if (id < 0 || selected[id] || !p->sources[id].info) {
            cc_fail(err, "Choose distinct sources with available catalogs");
            goto done;
        }
        selected[id] = true;
        included++;
    }
    time_t now = time(NULL);
    struct tm utc;
    char date[32];
    if (!gmtime_r(&now, &utc) || !strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%SZ", &utc)) {
        cc_fail(err, "Cannot timestamp report");
        goto done;
    }
    if (r.html)
        fputs("<!doctype html><meta charset=\"utf-8\"><title>CCurate project report</title>"
              "<style>body{font:14px "
              "system-ui;color:#17233a;padding:20px}table{border-collapse:collapse}"
              "td,th{padding:8px;white-space:pre;border-bottom:1px solid #ddd}"
              "th{background:#193154;color:white;position:sticky;top:0}</style>"
              "<h1>CCurate project report</h1><table>\n",
              r.out);
    if (!r.json && !r.preview && emit(&r, &(struct row){0}))
        goto done;
    if (r.usage) {
        r.contributors = selected;
        if (usage_report(&r, n, args, date))
            goto done;
        goto finish;
    }
    struct row intro = {
        .type = "scope",
        .name = p->name,
        .time = date,
        .sources = included,
        .units = "bytes",
        .verification = directory && n == 9
                            ? "destination filter rechecked, listed entries have no confirmed copy"
                            : "indexed facts only, live bytes and copies unchecked",
        .uuid = directory || pair || single ? args[3] : NULL,
        .path = directory ? args[4] : NULL,
        .filter = marked_groups ? args[3]
                  : matches     ? kind
                  : groups      ? args[2]
                  : search      ? "search"
                  : paths       ? "exact paths"
                  : ids         ? "selected sources"
                                : "project",
        .value = directory               ? args[5]
                 : pair || marked_groups ? args[4]
                 : groups                ? args[3]
                 : search                ? args[2]
                                         : NULL,
        .state =
            directory ? args[6]
            : matches
                ? "One representative path per matching group"
                : "Bytes. Coverage means planned content. No copies confirmed by this report."};
    if (emit(&r, &intro))
        goto done;
    const bool exact = paths || search || matches;
    for (size_t i = 0; i < count; i++) {
        int id = ids ? cc_source_id(p, scope[i]) : (int)i;
        if (!selected[id])
            continue;
        const struct cc_info *m = p->sources[id].info;
        struct cc_totals t = {.groups = m->groups, .bytes = m->unique_bytes};
        time_t scan_time = (time_t)m->scanned;
        struct tm scan_utc;
        char full_scan[32];
        bool dated = scan_time > 0 && gmtime_r(&scan_time, &scan_utc) &&
                     strftime(full_scan, sizeof(full_scan), "%Y-%m-%dT%H:%M:%SZ", &scan_utc);
        const struct cc_source *s = p->sources + id;
        struct row source = {.type = "source",
                             .scanned = dated ? full_scan : "full scan required",
                             .availability = s->volume_conflict ? "binding conflict"
                                             : s->online        ? "connected"
                                                                : "offline",
                             .verification = exact           ? "see selected paths"
                                             : m->unverified ? "partial"
                                                             : "indexed SHA-512",
                             .partial = m->metadata_partial,
                             .uuid = m->uuid,
                             .name = m->label,
                             .state = strcmp(m->token, p->sources[id].token) ? "catalog changed"
                                                                             : "catalog",
                             .inventory = !exact,
                             .files = m->files,
                             .logical = m->logical_bytes,
                             .total = exact ? NULL : &t,
                             .unknown = m->unverified,
                             .empty = m->empty};
        if (emit(&r, &source) ||
            (!groups && !exact &&
             inventory(&r, m->files, m->logical_bytes, m->unverified, m->empty)))
            goto done;
    }
    if (matches) {
        if (selected_results(&r, selected_n, selected_args, directory, prefix))
            goto done;
    } else if (search) {
        if (cc_selected_search(p, q, selected_args ? selected_n : 0, selected_args, search_row, &r,
                               &r.total, err))
            goto done;
    } else if (paths) {
        if (selection(&r, mixed ? -1 : cc_source_id(p, scope[0]),
                      mixed ? (n - 2) / 2 : n - 3, args + (mixed ? 2 : 3)))
            goto done;
    } else if (groups) {
        if (cc_filtered_content(p, ids, scope, args[2], args[3], 0, UINT64_MAX, group_row, &r, err))
            goto done;
    } else if (cc_scope_totals(p, ids, scope, &r.total, err) || plan(&r, selected, !ids))
        goto done;
    struct row total = {.type = "total",
                        .state = "Distinct verified nonempty content",
                        .inventory = true,
                        .sources = included,
                        .files = r.files,
                        .logical = r.logical,
                        .unknown = r.unknown,
                        .empty = r.empty,
                        .total = &r.total};
    if (emit(&r, &total))
        goto done;
finish:
    if (r.html)
        fputs("</table>\n", r.out);
    rc = fflush(r.out) || ferror(r.out) ? cc_fail(err, "Failed to flush report") : 0;
done:
    cc_search_close(q);
    free(selected);
    return rc;
}
