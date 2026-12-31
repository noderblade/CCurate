#include "internal.h"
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
                        .original = end ? NULL : a,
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

int cc_plan_tree(const struct cc_project *p, const char *dir, uint64_t offset, uint64_t limit,
                 struct cc_error *err)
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
    struct child c;
    last = first;
    while (last < p->n && (!prefix || cc_under(dir, p->by_destination[last]->dest))) {
        if (cc_cancelled)
            return cc_fail(err, "Virtual folder query cancelled");
        last = read_child(p, last, prefix, &c);
        folders += c.directory;
        children++;
    }
    fprintf(cc_output(), "folder\t%zu\n", children);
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
            limit--;
        }
    }
    return cc_cancelled ? cc_fail(err, "Virtual folder query cancelled") : 0;
}
