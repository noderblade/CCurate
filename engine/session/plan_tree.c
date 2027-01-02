#include "internal.h"
#include "ccurate/review_reply.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* Each direct child occupies one contiguous range in the validated plan
 * order. Implicit parents are projections and never become placements. */
struct child {
    const struct cc_selection *original;
    const char *path;
    size_t length, placements;
    uint64_t bytes;
    bool directory;
};

static size_t read_child(const struct cc_project *p, size_t i, size_t prefix, struct child *c)
{
    const struct cc_selection *a = p->by_destination[i];
    const char *path = a->dest;
    const char *end = strchr(path + prefix, '/');
    size_t length = end ? (size_t)(end - path) : strlen(path);
    *c = (struct child){.path = path,
                        .length = length,
                        .original = end || a->source == CC_NO_SOURCE ? NULL : a,
                        .directory = end || a->kind == CC_DIR};
    do {
        a = p->by_destination[i++];
        c->placements++;
        if (a->kind == CC_FILE)
            c->bytes += a->key.size;
        if (i == p->n || !c->directory || cc_cancelled)
            break;
        const char *next = p->by_destination[i]->dest;
        if (strncmp(path, next, length) || next[length] != '/')
            break;
    } while (true);
    return i;
}

static int retain_child(struct cc_listing *list, const struct cc_project *p, const struct child *c,
                        struct cc_error *err)
{
    if (!list->items || list->length >= list->capacity)
        return cc_fail(err, "The requested result exceeds the supplied page");
    struct cc_listing_item *item = list->items + list->length++;
    *item = (struct cc_listing_item){.path = strndup(c->path, c->length),
                                     .paths = c->placements,
                                     .kind = c->directory ? CC_DIR : CC_FILE,
                                     .planned = true};
    if (c->original) {
        item->original_path = strdup(c->original->path);
        memcpy(item->uuid, p->sources[c->original->source].uuid, sizeof(item->uuid));
        item->key = c->original->key;
    }
    item->key.size = c->bytes;
    if (!item->path || (c->original && !item->original_path))
        return cc_fail(err, "Cannot retain virtual output paths");
    return 0;
}

int cc_plan_tree(const struct cc_project *p, const char *dir, uint64_t offset, uint64_t limit,
                 const char *focus, struct cc_error *err)
{
    size_t first = 0, last = p->n, prefix = 0;
    if (*dir) {
        if (!cc_valid_path(dir))
            return cc_fail(err, "Invalid virtual directory");
        prefix = strlen(dir) + 1;
        while (first < last) {
            size_t mid = first + (last - first) / 2;
            if (cc_path_order(p->by_destination[mid]->dest, dir) < 0)
                first = mid + 1;
            else
                last = mid;
        }
        if (first == p->n || !cc_under(dir, p->by_destination[first]->dest))
            return cc_fail(err, "Virtual folder no longer exists");
        if (!strcmp(p->by_destination[first]->dest, dir)) {
            if (p->by_destination[first]->kind != CC_DIR)
                return cc_fail(err, "Select a virtual folder");
            first++;
        }
    }
    size_t folders = 0, children = 0;
    size_t position = SIZE_MAX, length = focus ? strlen(focus) : 0;
    bool file = false;
    struct child c;
    last = first;
    while (last < p->n && (!prefix || cc_under(dir, p->by_destination[last]->dest))) {
        if (cc_cancelled)
            return cc_fail(err, "Virtual folder query cancelled");
        last = read_child(p, last, prefix, &c);
        if (focus && c.length == length && !memcmp(c.path, focus, length)) {
            position = c.directory ? folders : children - folders;
            file = !c.directory;
        }
        folders += c.directory;
        children++;
    }
    if (focus) {
        if (position == SIZE_MAX || !limit) {
            return cc_fail(err, "The selected placement is unavailable");
        }
        offset = (position + (file ? folders : 0)) / limit * limit;
    }
    struct cc_listing *list = cc_active_job ? cc_active_job->listing : NULL;
    if (list) {
        list->matches = list->total = children;
        list->offset = offset;
    } else if (focus) {
        fprintf(cc_output(), "folder\t%zu\t%" PRIu64 "\n", children, offset);
    } else {
        fprintf(cc_output(), "folder\t%zu\n", children);
    }
    /* Two passes over immutable pointers keep paging independent of the
     * number of rows or length of user-controlled names. */
    for (unsigned pass = 0; pass < 2 && limit; ++pass) {
        if (!pass && offset >= folders) {
            offset -= folders;
            continue;
        }
        for (size_t i = first; i < last && limit;) {
            i = read_child(p, i, prefix, &c);
            if (cc_cancelled)
                return cc_fail(err, "Virtual folder query cancelled");
            if (c.directory != (pass == 0))
                continue;
            if (offset) {
                offset--;
                continue;
            }
            limit--;
            if (list) {
                if (retain_child(list, p, &c, err))
                    return -1;
                continue;
            }
            char *path = strndup(c.path, c.length);
            if (!path)
                return cc_fail(err, "Cannot allocate virtual folder name");
            fprintf(cc_output(), "child\t%s\t", c.directory ? "dir" : "file");
            escaped(path);
            free(path);
            fprintf(cc_output(), "\t%" PRIu64 "\t%zu\t%s\t", c.bytes, c.placements,
                    c.original ? p->sources[c.original->source].uuid : "");
            if (c.original)
                escaped(c.original->path);
            fputc('\n', cc_output());
        }
    }
    if (list)
        list->ready = true;
    return cc_cancelled ? cc_fail(err, "Virtual folder query cancelled") : 0;
}

/* Compute both parents from a private revision. Reuse the edit and validation
 * path, including every subtree collision, then discard the edited image. */
static char *parent_name(const char *path)
{
    const char *leaf = strrchr(path, '/');
    return leaf ? strndup(path, (size_t)(leaf - path)) : strdup("");
}

struct change_totals {
    uint64_t count, bytes, empty, folders;
};

static struct change_totals beneath(const struct cc_project *p, const char *path)
{
    struct change_totals total = {0};
    for (size_t i = 0; i < p->n && !cc_cancelled; i++) {
        const struct cc_selection *item = p->items + i;
        if (*path && !cc_under(path, item->dest)) {
            continue;
        }
        total.count++;
        total.bytes += item->key.size;
        total.empty += item->kind == CC_FILE && !item->key.size;
        total.folders += item->kind == CC_DIR;
    }
    return total;
}

static void parent_change(const char *parent, struct change_totals before, struct change_totals after)
{
    fputs("parent\t", cc_output());
    escaped(parent);
    fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
            before.count, after.count, before.bytes, after.bytes);
}

int cc_edit_impact(struct cc_project *p, const char *from, const char *to, struct cc_error *err)
{
    char *old = parent_name(from);
    char *next = to ? parent_name(to) : NULL;
    int rc = -1;
    if (!old || (to && !next)) {
        cc_fail(err, "Cannot allocate affected paths");
        goto done;
    }
    bool different = next && strcmp(old, next);
    struct change_totals change = beneath(p, from);
    struct change_totals a = beneath(p, old);
    struct change_totals b = different ? beneath(p, next) : a;
    uint64_t total = p->planned_bytes;
    if (cc_plan_edit(p, from, to, err)) {
        goto done;
    }
    struct cc_review_reply *reply = cc_active_job->review_reply;
    if (reply) {
        reply->kind = CC_REVIEW_EDIT;
        memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
        struct cc_edit_review *edit = &reply->edit;
        *edit = (struct cc_edit_review){.count = change.count, .bytes = change.bytes,
                                        .empty = change.empty, .folders = change.folders,
                                        .before = total, .after = p->planned_bytes,
                                        .parents = different ? 2 : 1};
        edit->parent[0].before = a.bytes;
        edit->parent[0].after = beneath(p, old).bytes;
        edit->parent[0].path = old;
        old = NULL;
        if (different) {
            edit->parent[1].before = b.bytes;
            edit->parent[1].after = beneath(p, next).bytes;
            edit->parent[1].path = next;
            next = NULL;
        }
        rc = cc_cancelled ? cc_fail(err, "Edit preview interrupted") : 0;
        goto done;
    }
    fprintf(cc_output(), "edit\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
            "\t%" PRIu64 "\t%" PRIu64 "\n", change.count, change.bytes, change.empty,
            change.folders, total, p->planned_bytes);
    parent_change(old, a, beneath(p, old));
    if (different) {
        parent_change(next, b, beneath(p, next));
    }
    rc = cc_cancelled || ferror(cc_output()) ? cc_fail(err, "Edit preview interrupted") : 0;
done:
    free(old);
    free(next);
    return rc;
}
