#include "portable.h"
#include "results.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

int cc_source_id(struct cc_project *p, const char *uuid)
{
    for (size_t i = 0; i < p->count; i++)
        if (!strcmp(p->sources[i].uuid, uuid))
            return (int)i;
    return -1;
}

void cc_batch_clear(struct cc_batch *batch)
{
    for (size_t i = 0; i < batch->shown; ++i) {
        free(batch->notices[i].path);
        free(batch->notices[i].requested);
        free(batch->notices[i].existing);
    }
    free(batch->results);
    free(batch->conflicts);
    free(batch->notices);
    free(batch->seen);
    *batch = (struct cc_batch){0};
}

static int notice(struct cc_batch *batch, size_t source, const char *path, const char *dest,
                  const char *existing, const char *reason, struct cc_error *err)
{
    if (!existing) {
        ++batch->skipped;
    }
    if (batch->offset) {
        --batch->offset;
        return 0;
    }
    if (!batch->preview || batch->shown >= batch->limit) {
        return 0;
    }
    struct cc_plan_notice *row = batch->notices + batch->shown++;
    row->source = source;
    row->path = strdup(path);
    row->requested = strdup(dest);
    row->existing = existing ? strdup(existing) : NULL;
    row->reason = reason;
    if (!row->path || !row->requested || (existing && !row->existing)) {
        return cc_fail(err, "Cannot allocate preview choices");
    }
    return 0;
}

static int append_item(struct cc_project *p, struct cc_batch *batch, size_t source,
                       struct cc_entry *e, const char *dest, struct cc_error *err)
{
    if (cc_cancelled) {
        return cc_fail(err, "Cancelled");
    }
    if (source != CC_NO_SOURCE && cc_rejected(p, source, e->path)) {
        /* A rejected subtree counts as one omission. Never visit its children. */
        return notice(batch, source, e->path, dest, NULL, "rejected", err);
    }
    if (e->kind != CC_DIR && (e->kind != CC_FILE || !e->verified)) {
        if (batch->eligible) {
            return notice(batch, source, e->path, dest, NULL,
                          e->kind == CC_FILE ? "unverified" : "special", err);
        }
        return cc_fail(err, "Cannot place special or unresolved entry: %s", e->path);
    }
    if (batch->eligible && (e->meta_flags & CC_META_PARTIAL)) {
        return notice(batch, source, e->path, dest, NULL, "metadata", err);
    }
    batch->empty += e->kind == CC_FILE && !e->key.size;
    batch->folders += e->kind == CC_DIR;
    if (e->kind == CC_FILE && e->key.size) {
        if (e->key.size > UINT64_MAX - batch->logical) {
            return cc_fail(err, "Selected byte count overflow");
        }
        batch->logical += e->key.size;
        if (cc_covered(p, e, source)) {
            size_t index = p->index[cc_slot_for(p, &e->key)] - 1;
            if (index < batch->before && batch->seen) {
                uint8_t mask = (uint8_t)(1u << (index % 8));
                if (!(batch->seen[index / 8] & mask)) {
                    batch->seen[index / 8] |= mask;
                    batch->overlap += e->key.size;
                }
            }
            p->duplicates++;
            return notice(batch, source, e->path, dest, p->items[index].dest,
                          index < batch->before ? "planned" : "batch", err);
        }
    }
    if (p->n == p->capacity) {
        size_t cap = p->capacity ? p->capacity * 2 : 32;
        if (cap <= p->capacity)
            return cc_fail(err, "Plan exceeds the address space");
        struct cc_selection *items = cc_scratch_grow(&p->placements, cap, sizeof(*items));
        if (!items)
            return cc_fail(err, errno == ENOSPC ?
                           "Insufficient temporary space to expand the plan. Free space and retry" :
                           "Cannot allocate space for more placements");
        p->items = items;
        p->capacity = cap;
    }
    struct cc_selection *a = &p->items[p->n++];
    *a = (struct cc_selection){.path = strdup(e->path),
                               .dest = strdup(dest),
                               .key = e->key,
                               .kind = e->kind,
                               .source = source};
    if (!a->path || !a->dest)
        return cc_fail(err, "Out of memory");
    if (p->n >= p->slots / 2)
        return cc_reindex(p, err);
    return cc_index_item(p, p->n - 1, err);
}

static int add_path(struct cc_project *p, struct cc_batch *batch, size_t source,
                    const char *path, const char *dest, struct cc_error *err)
{
    if (!cc_valid_path(dest) || cc_under(".ccurate", dest))
        return cc_fail(err, "Unsafe output path");
    if (!batch->eligible && cc_rejected(p, source, path))
        return cc_fail(err, "Restore this rejected path before adding it to the plan");
    struct cc_catalog *c = p->sources[source].catalog;
    struct cc_entry e = {0};
    size_t start = p->n;
    if (cc_lookup(c, path, &e, err))
        return cc_fail(err, "Cannot resolve source entry: %s", path);
    int rc = append_item(p, batch, source, &e, dest, err);
    cc_entry_clear(&e);
    /* Queue new directories in the plan itself, with no recursion per path. */
    for (size_t i = start; !rc && i < p->n; i++) {
        if (p->items[i].kind != CC_DIR)
            continue;
        uint64_t first, n;
        if (cc_children(c, p->items[i].path, &first, &n, err))
            return -1;
        for (uint64_t j = 0; j < n && !rc; j++) {
            if (cc_row(c, first + j, &e, err))
                return -1;
            const char *leaf = strrchr(e.path, '/');
            char *name = cc_join(p->items[i].dest, leaf ? leaf + 1 : e.path);
            rc = name ? append_item(p, batch, source, &e, name, err) : cc_fail(err, "Out of memory");
            free(name);
            cc_entry_clear(&e);
        }
    }
    if (rc)
        return rc;
    if (start != p->n)
        p->approved = false;
    return 0;
}

/* The caller discards the private working copy on failure. A new edit
 * truncates only the redo branch. The retained tail is valid on its own. */
struct cc_delta *cc_remember_edit(struct cc_project *p, enum cc_edit op, size_t n,
                                  size_t spans, struct cc_error *err)
{
    struct cc_history *history = &p->history;
    while (history->count > history->cursor)
        cc_release_delta(&history->edits[--history->count]);
    if (history->count == CC_MAX_EDITS) {
        cc_release_delta(history->edits);
        history->count--;
        memmove(history->edits, history->edits + 1, history->count * sizeof(*history->edits));
    }
    struct cc_delta *d = &history->edits[history->count++];
    history->cursor = history->count;
    *d = (struct cc_delta){.op = op, .n = n, .n_spans = spans};
    d->spans = cc_scratch_table(&d->ranges, spans, sizeof(*d->spans));
    if (!d->spans) {
        cc_fail(err, "Cannot allocate plan edit");
        return NULL;
    }
    return d;
}

/* Every source contributes to the same evolving index and contiguous undo
 * span. A failure at any point abandons the private copy before publication. */
/* A query is evaluated in full against the unchanged plan before the
 * first placement. Only ordinal pairs survive the selection pass. */
static int add_results(struct cc_project *p, struct cc_batch *batch, struct cc_result_source *source,
                       struct cc_error *err)
{
    size_t last = SIZE_MAX;
    char *base = NULL;
    int rc = 0;
    for (size_t i = 0; i < batch->count && !rc; ++i) {
        struct cc_result_row ref;
        if (source && source->spill) {
            if (fread(&ref, sizeof(ref), 1, source->spill) != 1) {
                rc = cc_fail(err, "Cannot read the selected result stream");
                break;
            }
        } else {
            ref = batch->results[i];
        }
        size_t id = ref.source;
        if (id >= p->count || !p->sources[id].catalog || cc_cancelled) {
            rc = cc_fail(err, "Cancelled or unavailable catalog");
            break;
        }
        struct cc_source *s = &p->sources[id];
        if (id != last) {
            free(base);
            base = source && source->directory ? strdup(batch->folder)
                                                : cc_join(batch->folder, s->uuid);
            last = id;
        }
        struct cc_entry e = {0};
        if (!base || cc_row(s->catalog, ref.row, &e, err)) {
            rc = cc_fail(err, "Cannot read the matching source row");
            break;
        }
        bool directory = source && source->directory;
        const char *leaf = directory ? strrchr(e.path, '/') : NULL;
        char *dest = cc_join(base, leaf ? leaf + 1 : e.path);
        if (directory && dest) {
            rc = add_path(p, batch, id, e.path, dest, err);
        } else if (!dest || !cc_valid_path(dest) || cc_under(".ccurate", dest) || e.kind != CC_FILE) {
            rc = cc_fail(err, "Invalid placement in the matching files");
        } else {
            rc = append_item(p, batch, id, &e, dest, err);
        }
        free(dest);
        cc_entry_clear(&e);
    }
    free(base);
    if (!rc && p->n != batch->before) {
        p->approved = false;
    }
    return rc;
}

static int batch_edit(struct cc_project *p, struct cc_batch *batch, size_t source, bool mixed,
                      int n, char **args, struct cc_result_source *rows, struct cc_error *err)
{
    int width = mixed ? 3 : 2;
    if (p->image || (batch->folder ? (!mixed || n || !batch->count) : n < width || n % width)) {
        return cc_fail(err, "Choose complete source and destination pairs for this edit");
    }
    batch->before = p->n;
    p->duplicates = 0;
    uint64_t previous_bytes = p->planned_bytes;
    if (mixed && batch->preview) {
        if (batch->limit > 10000) {
            return cc_fail(err, "Limit the choice page to 10000 rows");
        }
        if (p->n && !(batch->seen = calloc(p->n / 8 + 1, 1))) {
            return cc_fail(err, "Cannot index the selected content");
        }
        if (batch->limit && !(batch->notices = calloc(batch->limit, sizeof(*batch->notices)))) {
            return cc_fail(err, "Cannot allocate choice page");
        }
    }
    if (batch->folder && add_results(p, batch, rows, err)) {
        return -1;
    }
    for (int i = 0; i < n; i += width) {
        if (mixed) {
            int id = cc_source_id(p, args[i]);
            if (id < 0) {
                return cc_fail(err, "Unknown source UUID");
            }
            source = (size_t)id;
        }
        if (source >= p->count || !p->sources[source].catalog) {
            return cc_fail(err, "Locate the missing source catalog first");
        }
        if (add_path(p, batch, source, args[i + width - 2], args[i + width - 1], err)) {
            return -1;
        }
    }
    if (cc_check_destinations(p, mixed && batch->preview ? batch : NULL, err)) {
        return -1;
    }
    size_t added = p->n - batch->before;
    if (batch->preview) {
        if (mixed && cc_active_job && cc_active_job->review_reply)
            return 0;
        uint64_t total = p->planned_bytes, extra = total - previous_bytes;
        fprintf(cc_output(), "impact\t%zu\t%llu\t%zu\t%llu\n", added,
                (unsigned long long)extra, p->duplicates, (unsigned long long)total);
        if (mixed) {
            fprintf(cc_output(), "skipped\t%zu\nsummary\t%llu\t%llu\t%zu\t%zu\t%llu\n",
                    batch->skipped, (unsigned long long)batch->logical,
                    (unsigned long long)(extra + batch->overlap), batch->empty, batch->folders,
                    (unsigned long long)batch->overlap);
        }
        return 0;
    }
    if (added) {
        struct cc_delta *d = cc_remember_edit(p, CC_EDIT_DROP, added, 1, err);
        if (!d) {
            return -1;
        }
        d->spans[0] = (struct cc_span){batch->before, added};
    }
    fprintf(cc_output(), "Added %zu placements, %zu already covered", added, p->duplicates);
    if (mixed) {
        fprintf(cc_output(), ", %zu skipped", batch->skipped);
    }
    fputc('\n', cc_output());
    return 0;
}

int cc_plan_results(struct cc_project *p, struct cc_batch *batch, struct cc_result_source *source,
                    struct cc_error *err)
{
    if (source->spill && (fflush(source->spill) || fseek(source->spill, 0, SEEK_SET)))
        return cc_fail(err, "Cannot finish the selected result stream");
    return batch_edit(p, batch, 0, true, 0, NULL, source, err);
}

int cc_plan_mixed(struct cc_project *p, struct cc_batch *batch, int n, char **args,
                  struct cc_error *err)
{
    return batch_edit(p, batch, 0, true, n, args, NULL, err);
}

int cc_plan_mkdir(struct cc_project *p, const char *path, struct cc_error *err)
{
    if (p->image || !cc_valid_path(path) || cc_under(".ccurate", path)) {
        return cc_fail(err, "Choose a relative folder outside the reserved .ccurate directory");
    }
    struct cc_batch batch = {0};
    struct cc_entry folder = {.kind = CC_DIR, .path = ""};
    if (append_item(p, &batch, CC_NO_SOURCE, &folder, path, err) ||
        cc_check_destinations(p, NULL, err)) {
        return -1;
    }
    struct cc_delta *d = cc_remember_edit(p, CC_EDIT_DROP, 1, 1, err);
    if (!d) {
        return -1;
    }
    d->spans[0] = (struct cc_span){p->n - 1, 1};
    p->approved = false;
    return 0;
}

int cc_plan_batch(struct cc_project *p, size_t source, int n, char **pairs, bool preview,
                  struct cc_error *err)
{
    struct cc_batch batch = {.preview = preview};
    return batch_edit(p, &batch, source, false, n, pairs, NULL, err);
}
