#include "internal.h"
#include "selection.h"
#include <stdlib.h>
#include <string.h>

/* Only the omitted identities are retained. The immutable catalog row
 * resolves the source and raw path without depending on display order. */
struct cc_exception {
    size_t id;
    uint64_t row;
    bool seen;
};

static int compare_exception(const void *a, const void *b)
{
    const struct cc_exception *left = a, *right = b;
    if (left->id != right->id)
        return left->id < right->id ? -1 : 1;
    return (left->row > right->row) - (left->row < right->row);
}

int cc_exception_prefix(int n, char **args, struct cc_error *err)
{
    if (!n || strcmp(args[0], "--except"))
        return 0;
    uint64_t count;
    if (n < 4 || cc_decimal(args[1], &count) || !count || count > (uint64_t)n - 3)
        return cc_fail(err, "Specify an exception count, source paths and a result scope");
    return (int)count + 2;
}

int cc_read_exceptions(struct cc_project *p, struct cc_exceptions *list, int n, char **args,
                       struct cc_error *err)
{
    int prefix = cc_exception_prefix(n, args, err);
    if (prefix <= 0)
        return prefix;
    list->count = list->remaining = (size_t)prefix - 2;
    list->rows = cc_scratch_table(&list->storage, list->count, sizeof(*list->rows));
    if (!list->rows)
        return cc_fail(err, "Cannot allocate selection exceptions");
    for (int i = 2; i < prefix; ++i) {
        const char *path = args[i];
        if (cc_cancelled)
            return cc_fail(err, "Selection cancelled");
        if (strlen(path) < 38 || path[36] != ':' || !cc_valid_path(path + 37))
            return cc_fail(err, "Specify an excluded path as UUID:PATH");
        char uuid[37] = {0};
        memcpy(uuid, path, 36);
        int id = cc_source_id(p, uuid);
        struct cc_entry e = {0};
        if (id < 0 || !p->sources[id].catalog ||
            cc_lookup(p->sources[id].catalog, path + 37, &e, err))
            return cc_fail(err, "Excluded path unavailable. Review the selection again");
        list->rows[i - 2] = (struct cc_exception){.id = (size_t)id, .row = e.row};
        cc_entry_clear(&e);
    }
    qsort(list->rows, list->count, sizeof(*list->rows), compare_exception);
    return prefix;
}

bool cc_exception_hit(struct cc_exceptions *list, size_t id, uint64_t row)
{
    if (!list->count)
        return false;
    const struct cc_exception key = {.id = id, .row = row};
    struct cc_exception *hit =
        bsearch(&key, list->rows, list->count, sizeof(key), compare_exception);
    if (hit && !hit->seen) {
        hit->seen = true;
        --list->remaining;
    }
    return hit != NULL;
}

int cc_complete_exceptions(struct cc_exceptions *list, int rc, struct cc_error *err)
{
    cc_scratch_clear(&list->storage);
    list->rows = NULL;
    if (!rc && list->remaining)
        return cc_fail(err, "An excluded path is repeated or outside the current selection");
    return rc;
}
