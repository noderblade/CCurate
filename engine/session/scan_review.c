#include "ccurate/embedded.h"
#include "ccurate/pending.h"
#include "ccurate/links.h"
#include "ccurate/binding.h"
#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

void cc_pending_clear(struct cc_pending_list *list)
{
    if (!list)
        return;
    for (unsigned i = 0; i < list->count; ++i)
        free(list->rows[i].path);
    *list = (struct cc_pending_list){0};
}

/* The catalog itself is the durable retry list. A scan, correction or
 * exclusion replaces that list and its evidence in the same publication.
 * Row offsets bound work for sparse pending items on large disks. */
int cc_pending_rows(const struct cc_source *s, uint64_t start, bool details,
                    struct cc_error *err)
{
    if (start > s->info->rows) {
        return cc_fail(err, "The inventory changed. Reopen Scan");
    }
    uint64_t total = details ? s->info->issues : s->info->unverified;
    struct cc_pending_list *reply = cc_active_job ? cc_active_job->pending_list : NULL;
    if (reply) {
        reply->total = total;
        memcpy(reply->token, s->info->token, sizeof(reply->token));
    }
    if (!total) {
        return 0;
    }
    uint64_t i = start;
    unsigned count = 0;
    /* A desktop batch is indexed by issue number. Skip gaps until a full
     * batch is ready, retaining the catalog row cursor for the next one. */
    while (i < s->info->rows && (reply || i - start < 65536) && count < CC_PENDING_BATCH) {
        if (cc_cancelled) {
            return cc_fail(err, "Unverified file lookup cancelled");
        }
        struct cc_entry e = {0};
        if (cc_row_meta(s->catalog, i++, &e, err)) {
            return -1;
        }
        bool pending = e.kind == CC_FILE && !e.verified;
        if (pending || (details && (e.meta_flags & CC_META_INCOMPLETE))) {
            const char *attrs = cc_attribute_problem(&e), *tags = cc_header_problem(&e);
            if (reply) {
                reply->rows[reply->count++] = (struct cc_pending_row){
                    .path = e.path, .size = e.key.size, .reason = cc_read_problem(&e),
                    .attributes = attrs, .header = tags, .file = e.kind == CC_FILE,
                    .unverified = pending};
                e.path = NULL;
            } else {
                fprintf(cc_output(), "%s\t%" PRIu64 "\t", pending ? "pending" : "metadata",
                        e.key.size);
                escaped(e.path);
                if (details)
                    fprintf(cc_output(), "\t%s\t%s%s%s", cc_read_problem(&e), attrs,
                            *attrs && *tags ? " " : "", tags);
                fputc('\n', cc_output());
            }
            ++count;
        }
        cc_entry_clear(&e);
    }
    if (i < s->info->rows && count < total) {
        if (reply)
            reply->next = i;
        else
            fprintf(cc_output(), "next\t%" PRIu64 "\n", i);
    }
    return 0;
}

static int compare_paths(const void *left, const void *right)
{
    return strcmp(*(const char *const *)left, *(const char *const *)right);
}

int cc_retry_pending(const struct cc_source *s, const char *const *paths, size_t count,
                     struct cc_error *err)
{
    if (!s->online || s->volume_conflict || strcmp(s->token, s->info->token)) {
        return cc_fail(err, "Reconnect the same source and refresh any changed catalog first");
    }
    if (!count)
        return cc_fail(err, "Choose at least one unresolved file");
    /* Sorting a pointer index preserves the submitted order and makes
     * duplicate detection O(n log n) for large explicit selections. */
    struct cc_scratch table = {0};
    const char **sorted = cc_scratch_grow(&table, count, sizeof(*sorted));
    if (!sorted)
        return cc_fail(err, "Cannot reserve space for the retry selection");
    int rc = -1;
    memcpy(sorted, paths, count * sizeof(*sorted));
    qsort(sorted, count, sizeof(*sorted), compare_paths);
    for (size_t i = 0; i < count; ++i) {
        if (cc_cancelled || !cc_valid_path(sorted[i])) {
            cc_fail(err, "Retry cancelled or invalid path");
            goto done;
        }
        if (i && !strcmp(sorted[i - 1], sorted[i])) {
            cc_fail(err, "The same path was selected twice");
            goto done;
        }
        struct cc_entry e = {0};
        int found = cc_lookup(s->catalog, sorted[i], &e, err);
        bool pending = !found && e.kind == CC_FILE &&
                       (!e.verified || (e.meta_flags & CC_META_INCOMPLETE));
        cc_entry_clear(&e);
        if (!pending) {
            if (found >= 0)
                cc_fail(err, "Choose only files with unresolved content or metadata");
            goto done;
        }
    }
    cc_progress("Retrying %zu unresolved files\n", count);
    struct cc_root_hint expected = {.birth_ns = s->root_birth_ns};
    memcpy(expected.volume, s->volume, sizeof(expected.volume));
    rc = cc_retry_open(s->file, s->catalog, s->binding, sorted, count, &expected, err);
done:
    cc_scratch_clear(&table);
    return rc;
}

static bool affected(const struct cc_project *p, const struct cc_selection *item, size_t id,
                     const char *path)
{
    if (item->source == id && (!path || cc_under(path, item->path))) {
        return true;
    }
    for (uint32_t i = 0; i < item->n_facts; ++i) {
        const struct cc_fact *fact = item->facts + i;
        if (p->stamps[fact->stamp].source == id &&
            (!path || cc_under(path, i ? fact->alias : item->path))) {
            return true;
        }
    }
    return false;
}

int cc_link_effect(const char *project, const char *uuid, const char *catalog, const char *scope,
                   struct cc_link_effect *effect, struct cc_error *err)
{
    struct cc_project p = {0};
    *effect = (struct cc_link_effect){0};
    int rc = cc_project_read(project, &p, err);
    if (!rc) {
        int id = cc_source_id(&p, uuid);
        if (id < 0 || strcmp(p.sources[id].file, catalog))
            rc = 1;
        else if (!(effect->project = strdup(p.name)))
            rc = cc_fail(err, "Cannot load linked project name");
        else
            for (size_t i = 0; i < p.n; ++i) {
                if (cc_cancelled) {
                    free(effect->project);
                    *effect = (struct cc_link_effect){0};
                    rc = cc_fail(err, "Linked project review cancelled");
                    break;
                }
                effect->placements += affected(&p, p.items + i, (size_t)id, scope);
            }
    }
    cc_project_close(&p);
    return rc;
}

void cc_exclusion_clear(struct cc_exclusion_review *reply)
{
    if (!reply)
        return;
    for (size_t i = 0; i < reply->count; ++i)
        free(reply->rules[i]);
    for (size_t i = 0; i < reply->n_projects; ++i) {
        free(reply->projects[i].file);
        free(reply->projects[i].effect.project);
    }
    free(reply->projects);
    free(reply->rules);
    free(reply->path);
    *reply = (struct cc_exclusion_review){0};
}

/* A NULL scope requests the saved rules only. Count affected groups once
 * per local content key for a proposed exclusion, including offline. */
int cc_exclusion_impact(const struct cc_project *p, size_t id, const char *path,
                        struct cc_error *err)
{
    const struct cc_source *s = p->sources + id;
    struct cc_exclusion_review *reply = cc_active_job ? cc_active_job->exclusion : NULL;
    if (cc_cancelled)
        return cc_fail(err, "Exclusion review cancelled");
    if (reply) {
        memcpy(reply->uuid, s->info->uuid, sizeof(reply->uuid));
        memcpy(reply->token, s->info->token, sizeof(reply->token));
        memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
    }
    if (!path) {
        size_t count = s->info->n_exclude;
        if (reply && count && !(reply->rules = calloc(count, sizeof(*reply->rules))))
            return cc_fail(err, "Cannot reserve saved exclusion rules");
        for (size_t i = 0; i < count; ++i) {
            if (cc_cancelled)
                return cc_fail(err, "Saved exclusions lookup cancelled");
            if (reply) {
                if (!(reply->rules[i] = strdup(s->info->exclude[i])))
                    return cc_fail(err, "Cannot save exclusion path");
                ++reply->count;
            } else {
                fprintf(cc_output(), "exclude\t");
                escaped(s->info->exclude[i]);
                fputc('\n', cc_output());
            }
        }
        return 0;
    }
    if (!cc_valid_path(path)) {
        return cc_fail(err, "Choose a source-relative path or folder");
    }
    uint8_t *seen = calloc(1 + s->info->groups / 8, 1);
    if (!seen) {
        return cc_fail(err, "Cannot allocate exclusion group counters");
    }
    uint64_t paths = 0, files = 0, bytes = 0, groups = 0, placements = 0;
    int rc = 0;
    for (uint64_t i = 0; i < s->info->rows && !rc; ++i) {
        if (cc_cancelled) {
            rc = cc_fail(err, "Exclusion review cancelled");
            break;
        }
        struct cc_entry e = {0};
        if (cc_row_meta(s->catalog, i, &e, err)) {
            rc = -1;
            break;
        }
        if (cc_under(path, e.path)) {
            ++paths;
            if (e.kind == CC_FILE) {
                ++files;
                bytes += e.key.size;
                if (e.verified && e.key.size) {
                    uint32_t group;
                    rc = cc_group_ref(s->catalog, i, &group, err);
                    if (!rc && !(seen[group / 8] & (1u << (group % 8)))) {
                        seen[group / 8] |= 1u << (group % 8);
                        ++groups;
                    }
                }
            }
        }
        cc_entry_clear(&e);
    }
    free(seen);
    if (rc) {
        return -1;
    }
    for (size_t i = 0; i < p->n; ++i) {
        if (cc_cancelled) {
            return cc_fail(err, "Plan dependency check cancelled");
        }
        placements += affected(p, p->items + i, id, path);
    }
    if (reply) {
        if (!(reply->path = strdup(path)))
            return cc_fail(err, "Cannot save exclusion scope");
        reply->paths = paths;
        reply->files = files;
        reply->bytes = bytes;
        reply->groups = groups;
        reply->placements = placements;
        return 0;
    }
    fprintf(cc_output(),
            "impact\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t", paths,
            files, bytes, groups, placements);
    escaped(path);
    fputc('\n', cc_output());
    return 0;
}
