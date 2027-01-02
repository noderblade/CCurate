#include "ccurate/manual.h"
#include "ccurate/review_reply.h"
#include "internal.h"
#include "selection.h"
#include <inttypes.h>
#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct subject {
    int id;
    const char *path;
};

struct scope {
    uint64_t files, bytes, incomplete, offline, readable;
    const char *kind;
    cc_manual_fn visit;
    void *context;
    struct cc_project *p;
    struct cc_error *err;
    uint8_t **seen;
    int source, lock;
};

static int compare_subject(const void *x, const void *y)
{
    const struct subject *a = x, *b = y;
    return a->id == b->id ? cc_path_order(a->path, b->path) : a->id < b->id ? -1 : 1;
}

int cc_manual_priority(struct cc_error *err)
{
    if (cc_cancelled) {
        return cc_fail(err, "Cancelled. Partial results are incomplete");
    }
    int fd = cc_guard("scan priority", true, err);
    if (fd < 0) {
        return cc_fail(err, "Scan requested. Analysis incomplete. Review scope to run again");
    }
    close(fd);
    return 0;
}

/* Filter recorded container hints only. Scope review must never open,
 * decode or classify a file on a mounted source. */
static bool accept_kind(const char *kind, uint8_t hint)
{
    if (!kind)
        return true;
    const char *name = cc_format_name(hint);
    if (!name)
        return false;
    if (!strcmp(kind, "pdf"))
        return !strcmp(name, "pdf");
    if (!strcmp(kind, "video"))
        return !strcmp(name, "mp4") || !strcmp(name, "mov") || !strcmp(name, "avi") ||
               !strcmp(name, "ebml");
    static const char *const images[] = {"jpeg", "png",  "gif", "webp", "tiff", "cr2",
                                         "avif", "heif", "bmp", "psd",  "jxl",  "cr3"};
    for (size_t i = 0; i < sizeof(images) / sizeof(*images); ++i) {
        if (!strcmp(name, images[i]))
            return true;
    }
    return false;
}

static int account(struct scope *scope, struct cc_source *s, struct cc_entry *e,
                   struct cc_error *err)
{
    if (e->kind != CC_FILE || !accept_kind(scope->kind, e->format_hint)) {
        return 0;
    }
    /* Multiple result tabs can overlap each other or an explicit folder.
     * One bit per source row is enough. Never deduplicate by content. */
    if (scope->seen) {
        uint8_t **bits = scope->seen + (s - scope->p->sources);
        if (!*bits)
            *bits = calloc(s->info->rows / 8 + 1, 1);
        if (!*bits || e->row >= s->info->rows)
            return cc_fail(err, "Cannot index the combined analysis scope");
        uint8_t mask = 1u << (e->row % 8);
        if ((*bits)[e->row / 8] & mask)
            return 0;
        (*bits)[e->row / 8] |= mask;
    }
    if (e->key.size > UINT64_MAX - scope->bytes) {
        return cc_fail(err, "Selected files exceed 64-bit totals");
    }
    scope->files++;
    scope->bytes += e->key.size;
    scope->incomplete += !e->verified;
    scope->offline += !s->online;
    scope->readable += s->online && e->verified && e->key.size;
    return scope->visit ? scope->visit(scope->context, s, e, err) : 0;
}

/* The review token covers the publication, current bindings, chosen tool and
 * byte-exact scope. A changed filter or a different tool needs a new review. */
static int token_for(const struct cc_project *p, const char *tool, int n, char **args,
                     char token[65], struct cc_error *err)
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    unsigned char digest[32];
    int ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) &&
             EVP_DigestUpdate(ctx, p->snapshot, sizeof(p->snapshot)) &&
             EVP_DigestUpdate(ctx, tool, strlen(tool) + 1);
    for (int i = 0; ok && i < n; ++i) {
        ok = EVP_DigestUpdate(ctx, args[i], strlen(args[i]) + 1);
    }
    ok = ok && EVP_DigestFinal_ex(ctx, digest, NULL);
    EVP_MD_CTX_free(ctx);
    if (!ok) {
        return cc_fail(err, "Cannot identify the selected scope");
    }
    cc_hex(digest, sizeof(digest), token);
    return 0;
}

/* Traverse only the selected directory ranges. The work queue stores range
 * boundaries, never a copy of the selected file list or file data. */
static int visit_root(struct scope *scope, struct cc_source *s, const char *path,
                      struct cc_error *err)
{
    if (*path) {
        struct cc_entry e = {0};
        if (cc_lookup(s->catalog, path, &e, err)) {
            return cc_fail(err, "Selected path is unavailable in the current catalog");
        }
        bool directory = e.kind == CC_DIR;
        int rc = directory || e.kind == CC_FILE ? account(scope, s, &e, err)
                                                : cc_fail(err, "Choose files or folders");
        cc_entry_clear(&e);
        if (!directory || rc) {
            return rc;
        }
    }
    struct frame {
        uint64_t row, count;
    };
    size_t size = 32, depth = 1;
    struct frame *stack = calloc(size, sizeof(*stack));
    if (!stack) {
        return cc_fail(err, "Cannot allocate the scope walk");
    }
    int rc = cc_children(s->catalog, path, &stack->row, &stack->count, err);
    uint64_t steps = 0;
    while (!rc && depth) {
        struct frame *frame = stack + depth - 1;
        if (cc_cancelled || (scope->visit && !(steps++ % 32) && cc_manual_priority(err))) {
            rc = cc_cancelled ? cc_fail(err, "Cancelled. Partial results are incomplete") : -1;
            break;
        }
        if (!frame->count) {
            --depth;
            continue;
        }
        struct cc_entry e = {0};
        frame->count--;
        rc = scope->visit ? cc_row(s->catalog, frame->row++, &e, err)
                          : cc_row_meta(s->catalog, frame->row++, &e, err);
        if (!rc && e.kind == CC_DIR) {
            if (depth == size) {
                struct frame *next = size <= SIZE_MAX / 2 / sizeof(*next)
                                         ? realloc(stack, 2 * size * sizeof(*next))
                                         : NULL;
                if (!next) {
                    cc_entry_clear(&e);
                    rc = cc_fail(err, "Cannot extend the scope walk");
                    break;
                }
                stack = next;
                size *= 2;
            }
            rc = cc_children(s->catalog, e.path, &stack[depth].row, &stack[depth].count, err);
            ++depth;
        } else if (!rc) {
            rc = account(scope, s, &e, err);
        }
        cc_entry_clear(&e);
    }
    free(stack);
    return rc;
}

unsigned cc_quality_checks(const char *list)
{
    static const char *const names[] = {"dates", "fields", "embedded", "type"};
    unsigned mask = 0;
    for (;;) {
        size_t len = strcspn(list, ",");
        unsigned bit = 0;
        for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
            if (len == strlen(names[i]) && !memcmp(list, names[i], len))
                bit = 1u << i;
        }
        if (!bit || (mask & bit))
            return 0;
        mask |= bit;
        if (!list[len])
            return mask;
        list += len + 1;
    }
}

static int source_lock(struct scope *scope, int id)
{
    if (!scope->visit || id == scope->source)
        return 0;
    if (scope->lock >= 0)
        close(scope->lock);
    scope->source = id;
    scope->lock = cc_guard(scope->p->sources[id].file, false, scope->err);
    return scope->lock < 0 ? -1 : 0;
}

static int selected_row(const char *uuid, struct cc_entry *row, uint64_t paths, size_t sources,
                        void *context)
{
    (void)paths;
    (void)sources;
    struct scope *scope = context;
    int id = cc_source_id(scope->p, uuid);
    if (id < 0)
        return cc_fail(scope->err, "Selected source is no longer available");
    if (source_lock(scope, id) ||
        (scope->visit && !(scope->files % 32) && cc_manual_priority(scope->err)))
        return -1;
    struct cc_source *s = scope->p->sources + id;
    if (row->kind == CC_DIR)
        return visit_root(scope, s, row->path, scope->err);
    return account(scope, s, row, scope->err);
}

int cc_manual_walk(struct cc_project *p, const char *tool, int n, char **args, const char *review,
                   cc_manual_fn visit, void *ctx, struct cc_error *err)
{
    if (n < 2 || (strcmp(tool, "similarity") && strcmp(tool, "quality"))) {
        return cc_fail(err, "Choose one manual check and source/path pairs");
    }
    char token[65];
    if (token_for(p, tool, n, args, token, err)) {
        return -1;
    }
    if (review && strcmp(review, token)) {
        return cc_fail(err, "Scope or project changed. Review it before starting");
    }
    const char *kind = NULL;
    if (!strcmp(args[0], "--kind")) {
        kind = args[1];
        if (n < 4 || (strcmp(kind, "image") && strcmp(kind, "video") && strcmp(kind, "pdf"))) {
            return cc_fail(err, "Choose an indexed image, video or PDF hint and a scope");
        }
        args += 2;
        n -= 2;
    }
    if (!strcmp(args[0], "--samples")) {
        if (strcmp(tool, "similarity") || n < 4 || strlen(args[1]) != 1 ||
            !strchr("1359", *args[1]))
            return cc_fail(err, "Choose 1, 3, 5 or 9 similarity samples and a scope");
        args += 2;
        n -= 2;
    } else if (!strcmp(args[0], "--checks")) {
        if (strcmp(tool, "quality") || n < 4 || !cc_quality_checks(args[1]))
            return cc_fail(err,
                           "Choose quality checks from dates,fields,embedded,type and a scope");
        args += 2;
        n -= 2;
    }
    struct cc_scratch subjects = {0};
    struct subject *items = cc_scratch_table(&subjects, n / 2, sizeof(*items));
    if (!items) {
        return cc_fail(err, "Cannot allocate reviewed scope");
    }
    int rc = -1, explicit = 0, scopes = 0;
    struct scope scope = {
        .visit = visit, .context = ctx, .kind = kind, .p = p, .err = err, .source = -1, .lock = -1};
    for (int i = 0; i < n; i += 2) {
        if (i + 1 >= n) {
            cc_fail(err, "Incomplete analysis selection");
            goto done;
        }
        if (!strcmp(args[i], "--matches")) {
            uint64_t count;
            if (cc_decimal(args[i + 1], &count) || !count || count > (uint64_t)(n - i - 2)) {
                cc_fail(err, "Specify --matches COUNT followed by one complete result scope");
                goto done;
            }
            ++scopes;
            i += (int)count;
            continue;
        }
        int id = cc_source_id(p, args[i]);
        if (id < 0 || !p->sources[id].catalog || (*args[i + 1] && !cc_valid_path(args[i + 1]))) {
            cc_fail(err, "Choose an available catalog and a relative folder or file");
            goto done;
        }
        items[explicit ++] = (struct subject){id, args[i + 1]};
    }
    if (scopes && (explicit || scopes > 1)) {
        scope.seen = calloc(p->count + 1, sizeof(*scope.seen));
        if (!scope.seen) {
            cc_fail(err, "Cannot allocate combined analysis scope");
            goto done;
        }
    }
    for (int i = 0; scopes && i < n; i += 2) {
        if (strcmp(args[i], "--matches"))
            continue;
        uint64_t count;
        if (cc_decimal(args[i + 1], &count) ||
            cc_visit_selected(p, (int)count, args + i + 2, selected_row, &scope, err))
            goto done;
        i += (int)count;
    }
    qsort(items, explicit, sizeof(*items), compare_subject);
    const struct subject *last = NULL;
    for (int i = 0; i < explicit; ++i) {
        const struct subject *item = items + i;
        bool same = last && item->id == last->id;
        if (same && (!*last->path || cc_under(last->path, item->path)))
            continue;
        last = item;
        if (source_lock(&scope, item->id) || (visit && cc_manual_priority(err)) ||
            visit_root(&scope, p->sources + item->id, item->path, err))
            goto done;
    }
    if (!visit && cc_active_job && cc_active_job->review_reply) {
        struct cc_review_reply *reply = cc_active_job->review_reply;
        reply->kind = CC_REVIEW_MANUAL;
        memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
        reply->manual = (struct cc_manual_review){.files = scope.files,
                                                  .bytes = scope.bytes,
                                                  .incomplete = scope.incomplete,
                                                  .offline = scope.offline,
                                                  .readable = scope.readable};
        memcpy(reply->manual.token, token, sizeof(reply->manual.token));
    } else if (!visit) {
        fprintf(cc_output(),
                "manual\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%s\n",
                scope.files, scope.bytes, scope.incomplete, scope.offline, scope.readable, token);
    }
    rc = 0;
done:
    if (scope.lock >= 0)
        close(scope.lock);
    if (scope.seen)
        for (size_t i = 0; i < p->count; ++i)
            free(scope.seen[i]);
    free(scope.seen);
    cc_scratch_clear(&subjects);
    return rc;
}
