/* Compare only a saved approval and a ledger of the same archive. The
 * optional live pass never opens a catalog or follows an original name. */
#include "reader.h"
#include "../project/approval.h"
#include "../project/portable.h"
#include "../transfer/internal.h"
#ifdef _WIN32
#include "input.h"
#endif

enum result {
    recorded, matched, directory, pending, different, missing, changed,
    unreadable, extra_record, untracked, results
};

static const char *const labels[] = {
    "recorded", "matched", "directory", "pending", "different", "missing", "changed",
    "unreadable", "extra_record", "untracked"
};

struct finding {
    const char *path, *reason;
    const struct cc_selection *plan;
    const struct cc_operation *op;
    uint64_t bytes;
    enum result result;
    bool seen;
};

struct comparison {
    struct finding *items;
    size_t count, capacity, indexed, complete;
    uint64_t complete_bytes;
};

static int compare_paths(const void *x, const void *y)
{
    const struct finding *a = x, *b = y;
    return cc_transfer_order(a->path, b->path);
}

static size_t position(const struct comparison *list, const char *path)
{
    size_t low = 0, high = list->indexed;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (cc_transfer_order(list->items[mid].path, path) < 0)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

static int join(struct comparison *list, const struct cc_project *p,
                const struct cc_book *book, struct cc_error *err)
{
    if (p->n > SIZE_MAX - book->count)
        return cc_fail(err, "Too many placements to compare");
    list->capacity = p->n + book->count;
    list->items = calloc(list->capacity, sizeof(*list->items));
    if (!list->items)
        return cc_fail(err, "Cannot index the approved placements");
    list->count = list->indexed = p->n;
    for (size_t i = 0; i < p->n; ++i) {
        const struct cc_selection *a = p->by_destination[i];
        list->items[i] = (struct finding){.path = a->dest, .plan = a, .result = pending,
                            .reason = "No ledger entry", .bytes = a->kind == CC_FILE ? a->key.size : 0};
    }
    for (size_t i = 0; i < book->count; ++i) {
        const struct cc_operation *op = book->ops + i;
        size_t pos = position(list, op->item.dest);
        if (pos == p->n || strcmp(list->items[pos].path, op->item.dest)) {
            const struct cc_entry *e = &op->item.origins->entry;
            list->items[list->count++] = (struct finding){
                .path = op->item.dest, .op = op, .result = extra_record,
                .reason = op->executed ? "Moved outside plan" : "Recorded outside plan",
                .bytes = e->kind == CC_FILE ? e->key.size : 0};
        } else {
            list->items[pos].op = op;
        }
    }
    /* The shared approval projection borrows all metadata. Reuse a single
     * scratch span sized for the largest group, even on large projects. */
    struct cc_origin *origins = NULL;
    size_t capacity = 0;
    for (size_t i = 0; i < p->n; ++i) {
        struct finding *row = list->items + i;
        size_t need = row->plan->n_facts ? row->plan->n_facts : 1;
        if (need > capacity) {
            free(origins);
            origins = calloc(need, sizeof(*origins));
            if (!origins)
                return cc_fail(err, "Cannot allocate approval comparison");
            capacity = need;
        }
        struct cc_placement item = {.origins = origins};
        if (cc_cancelled || cc_materialize(p, row->plan, &item, false, err) ||
            !cc_valid_placement(&item)) {
            free(origins);
            return cc_fail(err, "Interrupted or invalid approval at %s", row->path);
        }
        if (!row->op)
            continue;
        if (!cc_same_approval(&item, &row->op->item)) {
            row->result = different;
            row->reason = "Different approval or original metadata";
        } else if (row->op->state == CC_COMPLETE) {
            row->result = recorded;
            row->reason = "Matching completion record";
            ++list->complete;
            list->complete_bytes += row->bytes;
        } else {
            row->reason = row->op->state == CC_READY ? "Staged only" : "Intent only";
        }
    }
    free(origins);
    if (list->count != p->n)
        qsort(list->items, list->count, sizeof(*list->items), compare_paths);
    list->indexed = list->count;
    return 0;
}

static int extra(struct comparison *list, const char *path, enum cc_kind kind,
                 uint64_t bytes, struct cc_error *err)
{
    if (list->capacity == list->count) {
        if (list->count > SIZE_MAX / 2 / sizeof(*list->items))
            return cc_fail(err, "Too many untracked entries");
        size_t next = 2 * list->count;
        struct finding *items = realloc(list->items, next * sizeof(*items));
        if (!items)
            return cc_fail(err, "Cannot record untracked entries");
        list->items = items;
        list->capacity = next;
    }
    char *copy = strdup(path);
    if (!copy)
        return cc_fail(err, "Cannot retain untracked path");
    list->items[list->count++] = (struct finding){
        .path = copy, .result = untracked, .seen = true, .bytes = kind == CC_FILE ? bytes : 0,
        .reason = kind == CC_FILE ? "Untracked file" : kind == CC_DIR ? "Untracked directory"
                                                                     : "Untracked link or special object"};
    return 0;
}

static int inspect(void *context, const char *path, enum cc_kind kind, int fd,
                   uint64_t bytes, struct cc_error *err)
{
    struct comparison *list = context;
    size_t pos = position(list, path);
    bool known = pos < list->indexed && !strcmp(list->items[pos].path, path);
    if (kind != CC_DIR) {
        /* A link or other non-directory prevented traversal. Do not call
         * descendants missing beneath either an implicit or a planned folder. */
        size_t child = pos + known;
        while (child < list->indexed && cc_under(path, list->items[child].path)) {
            struct finding *blocked = list->items + child++;
            if (blocked->result == recorded) {
                blocked->result = unreadable;
                blocked->reason = "Parent is not a regular directory";
            }
        }
    }
    if (!known) {
        if (kind == CC_DIR && pos < list->indexed && cc_under(path, list->items[pos].path))
            return 0;
        return extra(list, path, kind, bytes, err);
    }
    struct finding *row = list->items + pos;
    if (row->seen)
        return cc_fail(err, "Archive entry enumerated twice: %s", path);
    row->seen = true;
    if (row->result != recorded)
        return 0;
    if (kind == CC_SPECIAL || fd < 0) {
        row->result = unreadable;
        row->reason = "Not an accessible ordinary file or folder";
    } else if (kind != (enum cc_kind)row->plan->kind) {
        row->result = changed;
        row->reason = "Different object type";
    } else if (kind == CC_DIR) {
        row->result = directory;
        row->reason = "Directory present";
    } else {
        struct cc_key actual;
        struct cc_error why = {0};
        if (bytes != row->bytes) {
            row->result = changed;
            row->reason = "Different length";
        } else if (cc_hash_fd(fd, &actual, &why)) {
            row->result = unreadable;
            row->reason = "Cannot finish reading the file";
        } else if (actual.size != row->bytes || (bytes && cc_key_cmp(&actual, &row->plan->key))) {
            row->result = changed;
            row->reason = "Different SHA-512 or length";
        } else {
            row->result = matched;
            row->reason = bytes ? "SHA-512 and length matched" : "Empty file present";
        }
    }
    return 0;
}

static int report(struct comparison *list, const struct cc_project *p, const char *token,
                  const char *root, bool all, uint64_t offset, uint64_t limit,
                  struct cc_error *err)
{
    size_t count[results] = {0}, issues = 0;
    uint64_t bytes[results] = {0};
    if (list->count != list->indexed)
        qsort(list->items, list->count, sizeof(*list->items), compare_paths);
    for (size_t i = 0; i < list->count; ++i) {
        struct finding *row = list->items + i;
        if (root && row->result == recorded) {
            row->result = missing;
            row->reason = "Completed entry absent from the live tree";
#ifdef _WIN32
            wchar_t *wide = cc_windows_path(row->path);
            if (!wide || wcspbrk(wide, L"\\:*?\"<>|")) {
                row->result = unreadable;
                row->reason = "Name cannot be checked on Windows";
            }
            free(wide);
#endif
        }
        if (cc_cancelled || bytes[row->result] > UINT64_MAX - row->bytes)
            return cc_fail(err, "Interrupted or comparison totals overflowed");
        ++count[row->result];
        bytes[row->result] += row->bytes;
        issues += row->result >= pending;
    }
    printf("page\t%zu\t%" PRIu64 "\n", all ? list->count : issues, offset);
    cc_reader_field("project", p->name);
    cc_reader_field("publication", token);
    cc_reader_field("archive", p->archive);
    cc_reader_field("result", issues ? "Needs attention" :
                    root ? "Bytes and directory presence matched" : "Completion records matched");
    cc_reader_field("evidence", root ? "Live bytes and names only. Metadata not checked."
                                     : "Ledger only. Live archive files were not checked.");
    printf("planned\t%zu\t%" PRIu64 "\ncomplete_records\t%zu\t%" PRIu64 "\nissues\t%zu\n",
           p->n, p->planned_bytes, list->complete, list->complete_bytes, issues);
    for (unsigned i = 0; i < results; ++i)
        printf("%s\t%zu\t%" PRIu64 "\n", labels[i], count[i], bytes[i]);
    for (size_t i = 0; i < list->count && limit; ++i) {
        struct finding *row = list->items + i;
        if (!all && row->result < pending)
            continue;
        if (offset) {
            --offset;
            continue;
        }
        --limit;
        const struct cc_operation *op = row->op;
        const char *supplier = op && op->supplier ? op->item.origins[op->supplier - 1].uuid :
            op && op->state == CC_COMPLETE && op->item.origins->entry.key.size &&
            op->item.origins->entry.kind == CC_FILE ? "reused" : "none";
        printf("entry\t%s\t", labels[row->result]);
        cc_reader_escape(row->path);
        printf("\t%" PRIu64 "\t%s\t%s\t%s\t%d\t", row->bytes, row->reason,
               root ? (row->seen ? "present" : "not observed") : "offline", supplier, !!op);
        if (op && op->executed)
            cc_reader_escape(op->executed);
        putchar('\n');
    }
    return 0;
}

int cc_archive_reconcile(const struct cc_book *book, int n, char **args, struct cc_error *err)
{
    if (!n)
        return cc_fail(err, "Choose an approved project bound to this ledger");
    const char *file = *args++, *expected = NULL, *root = NULL;
    --n;
    bool all = false;
    while (n > 0) {
        if (!strcmp(args[0], "--all") && !all) {
            all = true;
        } else if (n >= 2 && !strcmp(args[0], "--project-publication") && !expected) {
            expected = *++args;
            --n;
        } else if (n >= 2 && !strcmp(args[0], "--live") && !root) {
            root = *++args;
            --n;
        } else {
            break;
        }
        ++args;
        --n;
    }
    uint64_t offset = 0, limit = 100;
    /* One complete result for a desktop live check. Scrolling must not
     * trigger another read of the archive or combine different runs. */
    if (n == 1 && !strcmp(args[0], "--stream"))
        limit = UINT64_MAX;
    else if (n && (n != 2 || cc_reader_decimal(args[0], &offset) ||
              cc_reader_decimal(args[1], &limit) || !limit || limit > 10000))
        return cc_fail(err, "Supply the offset and page size after the comparison options");
    struct cc_project p = {0};
    FILE *stream = cc_open_project_image(file, &p, err);
    struct comparison list = {0};
    int rc = -1;
    if (!stream)
        goto done;
    char token[65];
    cc_hex(p.prior, sizeof(p.prior), token);
    if (expected && strcmp(expected, token))
        cc_fail(err, "Project publication changed. Compare the saved plan again.");
    else if (!p.approved || !p.n || !*p.archive)
        cc_fail(err, "Choose an approved project bound to an archive");
    else if (strcmp(p.archive, book->uuid))
        cc_fail(err, "The project is bound to another archive");
    else if (!join(&list, &p, book, err) &&
             (!root || !cc_archive_inventory(book, root, inspect, &list, err)))
        rc = report(&list, &p, token, root, all, offset, limit, err);
done:
    for (size_t i = 0; i < list.count; ++i)
        if (!list.items[i].plan && !list.items[i].op)
            free((char *)list.items[i].path);
    free(list.items);
    if (stream)
        fclose(stream);
    cc_project_release(&p);
    return rc;
}
