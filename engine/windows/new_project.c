/* A draft only references catalogs explicitly supplied on the command
 * line. It neither follows recorded bindings nor opens source files. */
#include "reader.h"
#include "../project/portable.h"
#include "../project/decisions.h"
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef _WIN32
#include "input.h"
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#endif

int cc_draft_image(struct cc_project *p, FILE *file, struct cc_error *err)
{
    uint8_t digest[32];
    if (cc_project_encode(file, p, digest) || fflush(file) ||
#ifdef _WIN32
        _commit(fileno(file))) {
#else
        fsync(fileno(file))) {
#endif
        return cc_fail(err, "Cannot write and sync the draft");
    }
    off_t length = ftello(file);
    if (length < 0 || fseeko(file, 0, SEEK_SET)) {
        return cc_fail(err, "Cannot rewind the draft");
    }
    struct cc_project checked = {0};
    int rc = cc_project_decode(file, (uint64_t)length, &checked, err);
    if (!rc && memcmp(digest, checked.prior, sizeof(digest))) {
        rc = cc_fail(err, "The draft changed during verification");
    }
    cc_project_release(&checked);
    return rc;
}

#ifndef _WIN32
/* Exercise the same plan and round trip on POSIX. Publish using an
 * exclusive sibling and a no-replace link, never a truncating open. */
static int save_draft(struct cc_project *p, const char *path, bool preview, struct cc_error *err)
{
    char *copy = strdup(path);
    char *leaf = copy ? strrchr(copy, '/') : NULL;
    if (!leaf || !leaf[1]) {
        free(copy);
        return cc_fail(err, "Choose an absolute project filename");
    }
    *leaf++ = 0;
    char *parent = realpath(*copy ? copy : "/", NULL);
    char *temp = parent ? cc_join(parent, ".ccurate-project-XXXXXX") : NULL;
    char *target = parent ? cc_join(parent, leaf) : NULL;
    free(copy);
    struct stat st;
    int dir = parent ? open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW) : -1;
    int rc = 0;
    if (dir < 0 || !temp || !target || !lstat(target, &st) || errno != ENOENT) {
        rc = cc_fail(err, "Choose an unused project path in an existing folder");
    }
    for (size_t i = 0; !rc && i < p->count; ++i) {
        if (cc_under(p->sources[i].info->root, target)) {
            rc = cc_fail(err, "Keep the project outside every source root");
        }
    }
    if (!rc && !preview) {
        int fd = mkstemp(temp);
        FILE *file = fd >= 0 ? fdopen(fd, "w+b") : NULL;
        if (!file) {
            rc = cc_fail(err, "Cannot create a private project file");
            if (fd >= 0)
                close(fd);
        } else {
            rc = cc_draft_image(p, file, err);
            if (fclose(file) && !rc)
                rc = cc_fail(err, "Cannot close the verified draft");
        }
        if (!rc && (cc_cancelled || link(temp, target)))
            rc = cc_fail(err, "Cannot publish the draft without replacing an existing file");
        if (fd >= 0)
            unlink(temp);
        if (!rc && fsync(dir))
            rc = cc_fail(err, "Draft published. Check durability before proceeding");
    }
    if (dir >= 0)
        close(dir);
    free(temp);
    free(target);
    free(parent);
    return rc;
}
#endif

struct catalog_change {
    size_t source;
    char *prior_path;
};

static int attach_catalog(struct cc_project *p, const char *file, const char *token,
                          char **active, struct catalog_change *change, struct cc_error *err)
{
    if (p->count >= UINT16_MAX)
        return cc_fail(err, "Too many sources");
    struct cc_source *more = realloc(p->sources, (p->count + 1) * sizeof(*more));
    if (!more)
        return cc_fail(err, "Cannot allocate a source");
    p->sources = more;
    struct cc_source *s = p->sources + p->count++;
    *s = (struct cc_source){0};
    if (cc_catalog_open(file, &s->catalog, err))
        return -1;
    s->info = cc_catalog_info(s->catalog);
    if (strcmp(s->info->token, token))
        return cc_fail(err, "Catalog publication changed. Reopen it and review the selection");
    struct cc_source *saved = NULL;
    for (size_t i = 0; i + 1 < p->count; ++i) {
        if (strcmp(p->sources[i].uuid, s->info->uuid))
            continue;
        saved = p->sources + i;
        if (saved->catalog)
            return cc_fail(err, "Choose only one publication per source UUID");
        if (strcmp(saved->token, token)) {
            if (!change)
                return cc_fail(err, "The selected publication differs from the saved draft. "
                                    "Review the catalog change first");
            if (change->prior_path)
                return cc_fail(err, "Review one changed publication at a time");
        }
    }
    if (cc_catalog_verify(s->catalog, err))
        return -1;
#ifdef _WIN32
    s->file = cc_windows_link(s->catalog);
#else
    s->file = realpath(file, NULL);
#endif
    if (saved && s->file) {
        /* Only the explicitly selected catalog location changes. Keep
         * source order, bindings, facts, decisions and approval stamps. */
        if (change && strcmp(saved->token, token)) {
            change->prior_path = saved->file;
            change->source = saved - p->sources;
        } else {
            free(saved->file);
        }
        saved->file = s->file;
        saved->catalog = s->catalog;
        saved->info = s->info;
        *s = (struct cc_source){0};
        --p->count;
        *active = saved->uuid;
        return 0;
    }
    s->uuid = strdup(s->info->uuid);
    s->token = strdup(token);
    s->label = strdup(s->info->label);
    s->binding = strdup("");
    if (!s->file || !s->uuid || !s->token || !s->label || !s->binding)
        return cc_fail(err, "Cannot record the selected catalog");
    *active = s->uuid;
    return 0;
}

int cc_reviewed_catalog(struct cc_project *p, const char *file, const char *token,
                         char **active, struct cc_error *err)
{
    return attach_catalog(p, file, token, active, NULL, err);
}

static int publish_project(struct cc_project *p, const char *path, bool preview,
                           struct cc_error *err)
{
#ifdef _WIN32
    return cc_windows_save_draft(p, path, preview, err);
#else
    return save_draft(p, path, preview, err);
#endif
}

static FILE *open_draft(const char *file, const char *publication, struct cc_project *p,
                        struct cc_error *err)
{
    FILE *base = cc_open_project_image(file, p, err);
    if (!base)
        return NULL;
    char digest[65];
    cc_hex(p->prior, sizeof(p->prior), digest);
    if (strcmp(digest, publication))
        cc_fail(err, "The saved project changed. Reopen it before editing");
    else if (p->approved || *p->archive)
        cc_fail(err, "Only unapproved drafts without a bound archive can be continued");
    else
        return base;
    fclose(base);
    return NULL;
}

/* Resolve every explicit link before replaying history. Undo can restore
 * a preferred origin and must recheck it against the confirmed catalog. */
struct draft_change {
    char **args;
    char *source;
    int width;
};

static int option_width(const char *op, bool continuing, bool linked)
{
    if (!strcmp(op, "--catalog"))
        return 3;
    if (linked) {
        if (!strcmp(op, "--place") || !strcmp(op, "--review") || !strcmp(op, "--reject"))
            return 3;
        if (!strcmp(op, "--tag") || !strcmp(op, "--collection"))
            return 5;
    } else {
        if (!strcmp(op, "--notes") || !strcmp(op, "--folder") || !strcmp(op, "--goal") ||
            (continuing && !strcmp(op, "--remove")))
            return 2;
        if (continuing && !strcmp(op, "--prefer"))
            return 4;
        if (continuing && !strcmp(op, "--move"))
            return 3;
    }
    return 0;
}

static int draft_edit(struct cc_project *p, const struct draft_change *change, struct cc_error *err)
{
    char **args = change->args;
    if (!strcmp(args[0], "--notes")) {
        free(p->notes);
        p->notes = strdup(args[1]);
        return p->notes ? 0 : cc_fail(err, "Cannot store project notes");
    }
    if (!strcmp(args[0], "--goal"))
        return cc_set_goal(p, args[1], err);
    if (cc_reader_path(args[1], err))
        return -1;
    if (change->source) {
        int id = cc_source_id(p, change->source);
        struct cc_entry e = {0};
        if (id < 0 || cc_lookup(p->sources[id].catalog, args[1], &e, err))
            return cc_fail(err, "Cannot locate the selected entry");
        int rc = cc_set_decision(p, args[0] + 2, id, &e, change->width - 2, args + 2, err);
        cc_entry_clear(&e);
        return rc;
    }
    if (!strcmp(args[0], "--folder"))
        return cc_plan_mkdir(p, args[1], err);
    char *dest = !strcmp(args[0], "--move") ? args[2] : NULL;
    if (dest && cc_reader_path(dest, err))
        return -1;
    return cc_plan_edit(p, args[1], dest, err);
}

static void preview_step(const struct cc_project *p, bool redo)
{
    const struct cc_history *history = &p->history;
    if (redo ? history->cursor == history->count : !history->cursor)
        return;
    const struct cc_delta *d = history->edits + (redo ? history->cursor : history->cursor - 1);
    static const char *const operation[] = {"", "Remove", "Restore", "Rename",
                                            "Change origin", "Replace"};
    const char *first = d->op == CC_EDIT_RESTORE ? d->saved[0].dest :
                        d->op == CC_EDIT_RENAME ? d->from : p->items[d->spans[0].first].dest;
    printf("history\t%s\t%s\t%zu\t", redo ? "Redo" : "Undo", operation[d->op], d->n);
    cc_reader_escape(first);
    if (d->op == CC_EDIT_RENAME) {
        fputs(" -> ", stdout);
        cc_reader_escape(d->to);
    } else if (d->n > 1) {
        fputs(" ...", stdout);
    }
    putchar('\n');
}

int cc_new_draft(bool preview, int n, char **args, struct cc_error *err)
{
    if (n < 2 || !*args[1])
        return cc_fail(err, "Supply the new project file and title");
    struct cc_project p = {0};
    struct cc_batch batch = {.preview = preview, .limit = 20};
    char **pairs = calloc((size_t)n, sizeof(*pairs));
    struct draft_change *changes = calloc((size_t)n, sizeof(*changes));
    char **preferred = calloc((size_t)n, sizeof(*preferred));
    size_t picks = 0;
    char *active = NULL;
    int count = 0, edits = 0, rc = 0, i = 2;
    uint64_t steps = 0;
    bool redo = false;
    FILE *base = NULL;
    if (n >= 5 && !strcmp(args[2], "--from")) {
        base = open_draft(args[3], args[4], &p, err);
        if (!base)
            rc = -1;
        i = 5;
        if (!rc && n >= 7 && (!strcmp(args[i], "--undo") || !strcmp(args[i], "--redo"))) {
            redo = !strcmp(args[i], "--redo");
            if (cc_reader_decimal(args[i + 1], &steps) || !steps || steps > CC_MAX_EDITS)
                rc = cc_fail(err, "Choose a positive number of saved edits to reverse");
            i += 2;
        }
    } else {
        p.notes = strdup("");
        p.layout = strdup("");
    }
    if (!rc) {
        free(p.name);
        p.name = strdup(args[1]);
        if (!p.name || !p.notes || !p.layout || !pairs || !changes || !preferred ||
            cc_uuid(p.revision, err))
            rc = cc_fail(err, "Cannot prepare the draft");
    }
    while (!rc && i < n) {
        int width = option_width(args[i], base != NULL, active != NULL);
        if (!width || n - i < width) {
            rc = cc_fail(err, "Supply complete edits first, then catalog groups and path choices");
        } else if (!strcmp(args[i], "--catalog")) {
            rc = attach_catalog(&p, args[i + 1], args[i + 2], &active, NULL, err);
        } else if (!strcmp(args[i], "--prefer")) {
            if (cc_reader_path(args[i + 1], err) || cc_reader_path(args[i + 3], err)) {
                rc = -1;
                break;
            }
            preferred[picks++] = args[i + 1];
            preferred[picks++] = args[i + 2];
            preferred[picks++] = args[i + 3];
        } else if (active && !strcmp(args[i], "--place")) {
            if (cc_reader_path(args[i + 1], err) || cc_reader_path(args[i + 2], err)) {
                rc = -1;
                break;
            }
            pairs[count++] = active;
            pairs[count++] = args[i + 1];
            pairs[count++] = args[i + 2];
        } else {
            changes[edits++] = (struct draft_change){args + i, active, width};
        }
        i += width;
    }
    for (size_t j = 0; !rc && j < p.count; ++j)
        if (!p.sources[j].catalog)
            rc = cc_fail(err, "Confirm the catalog for source %s before saving", p.sources[j].uuid);
    for (uint64_t j = 0; !rc && j < steps; ++j) {
        if (preview)
            preview_step(&p, redo);
        rc = cc_plan_swap(&p, redo, err);
    }
    for (int j = 0; !rc && j < edits; ++j)
        rc = draft_edit(&p, changes + j, err);
    if (!rc && count)
        rc = cc_plan_mixed(&p, &batch, count, pairs, err);
    if (!rc && picks)
        rc = cc_prefer_many(&p, picks / 3, preferred, err);
    if (!rc && preview) {
        printf("draft\t%zu\t%zu\t%llu\t%zu\n", p.count, p.n,
               (unsigned long long)p.planned_bytes, p.duplicates);
        printf("decisions\t%zu\n", p.n_decisions);
        size_t empty = 0, directories = 0;
        for (size_t j = 0; j < p.n; ++j) {
            empty += p.items[j].kind == CC_FILE && !p.items[j].key.size;
            directories += p.items[j].kind == CC_DIR;
        }
        printf("result\t%zu\t%zu\t%zu\t%zu\t%llu\n", p.n - directories, directories,
               empty, batch.skipped, (unsigned long long)batch.logical);
        for (size_t j = 0; j < batch.shown; ++j) {
            struct cc_plan_notice *item = batch.notices + j;
            fputs(item->existing ? "covered\t" : "omitted\t", stdout);
            cc_reader_escape(item->requested);
            putchar('\t');
            cc_reader_escape(item->existing ? item->existing : item->reason);
            putchar('\n');
        }
    }
    if (!rc)
        rc = publish_project(&p, args[0], preview, err);
    if (base)
        fclose(base);
    cc_batch_clear(&batch);
    cc_project_release(&p);
    free(pairs);
    free(changes);
    free(preferred);
    return rc;
}

/* Tie the second step to the saved draft, the complete proposed image
 * including frozen facts and confirmed catalog locations, and both file
 * names. Assign a new revision only after matching the reviewed image. */
static int draft_token(struct cc_project *p, const char *base, const char *target,
                          char token[65], struct cc_error *err)
{
    uint8_t fields[4][32], digest[32];
    memcpy(fields[0], p->prior, 32);
    if (cc_project_digest(p, fields[1]) || cc_sha256(base, strlen(base), fields[2]) ||
        cc_sha256(target, strlen(target), fields[3]) || cc_sha256(fields, sizeof(fields), digest))
        return cc_fail(err, "Cannot identify the reviewed project");
    cc_hex(digest, sizeof(digest), token);
    return 0;
}

static int confirm_draft_links(struct cc_project *p, int n, char **args,
                               struct catalog_change *change, struct cc_error *err)
{
    size_t links = p->count;
    if (n % 3 || (size_t)n / 3 != links)
        return cc_fail(err, "Confirm every linked catalog for this draft");
    for (int i = 0; i < n; i += 3) {
        char *active;
        if (strcmp(args[i], "--catalog"))
            return cc_fail(err, "Supply the confirmed catalog groups only");
        if (attach_catalog(p, args[i + 1], args[i + 2], &active, change, err))
            return -1;
        if (p->count != links)
            return cc_fail(err, "A catalog does not belong to this draft");
    }
    return 0;
}

/* Seek directly into the contributing occurrence lists. A very common
 * file can have millions of aliases, even within just one catalog. */
int cc_reader_matches(struct cc_project *p, const struct cc_key *key, const struct cc_selection *a,
                      uint64_t offset, uint64_t limit, struct cc_error *err)
{
    uint64_t paths, sources;
    if (cc_matches(p, key, NULL, &paths, &sources, err))
        return -1;
    printf("page\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n", paths, offset, sources);
    for (size_t i = 0; i < p->count && limit; ++i) {
        struct cc_source *s = p->sources + i;
        if (!s->catalog)
            continue;
        struct cc_group group = {0};
        int rc = cc_find(s->catalog, key, &group, err);
        if (rc < 0)
            return -1;
        if (rc)
            continue;
        if (offset >= group.count) {
            offset -= group.count;
            continue;
        }
        for (uint64_t nth = offset; nth < group.count && limit; ++nth, --limit) {
            struct cc_entry e = {0};
            uint64_t index;
            if (cc_occurrence(s->catalog, &group, nth, &index, err) ||
                cc_row(s->catalog, index, &e, err) || !e.verified || cc_key_cmp(key, &e.key)) {
                cc_entry_clear(&e);
                return cc_fail(err, "Invalid occurrence in the selected content group");
            }
            const char *state = !a ? "location" :
                                cc_rejected(p, i, e.path) ? "rejected" :
                                e.meta_flags & CC_META_PARTIAL ? "incomplete" :
                                a->source == i && !strcmp(a->path, e.path) ? "chosen" : "eligible";
            printf("%s\t%s\t", state, s->uuid);
            cc_reader_escape(s->label);
            putchar('\t');
            cc_reader_escape(e.path);
            printf("\t%04o\t%u\t%u\t%" PRId64 "\t%zu\t%s\n", e.mode & 07777, e.uid,
                   e.gid, e.mtime_ns, e.metadata_size,
                   e.meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric");
            cc_entry_clear(&e);
        }
        offset = 0;
    }
    return 0;
}

int cc_draft_origins(int n, char **args, struct cc_error *err)
{
    uint64_t offset, limit;
    if (n < 5 || cc_reader_decimal(args[3], &offset) || cc_reader_decimal(args[4], &limit) ||
        !limit || limit > 10000)
        return cc_fail(err, "Supply the draft publication, destination, offset and page size");
    if (cc_reader_path(args[2], err))
        return -1;
    struct cc_project p = {0};
    FILE *base = open_draft(args[0], args[1], &p, err);
    int rc = -1;
    if (base && !confirm_draft_links(&p, n - 5, args + 5, NULL, err)) {
        const struct cc_selection *a = cc_destination(&p, args[2]);
        if (!a || a->kind != CC_FILE || !a->key.size)
            rc = cc_fail(err, "Choose a nonempty file in the saved plan");
        else
            rc = cc_reader_matches(&p, &a->key, a, offset, limit, err);
    }
    if (base)
        fclose(base);
    cc_project_release(&p);
    return rc;
}

/* A same-UUID catalog can refer to a different drive. Never transfer a
 * saved mount observation to the new publication. Preserve placement keys
 * and frozen metadata unless an explicit exclusion requires revocation. */
static int update_catalog(struct cc_project *p, const struct catalog_change *change, bool preview,
                          struct cc_error *err)
{
    if (!change->prior_path)
        return cc_fail(err, "Select a different publication of one saved source");
    struct cc_source *s = p->sources + change->source;
    size_t decisions = p->n_decisions, edits = p->history.count;
    if (cc_apply_catalog_exclusions(p, change->source, err) || cc_decision_prune(p, err))
        return -1;
    if (preview) {
        cc_reader_field("source", s->uuid);
        cc_reader_field("previous_label", s->label);
        cc_reader_field("previous_path", change->prior_path);
        cc_reader_field("previous_publication", s->token);
        cc_reader_field("new_label", s->info->label);
        cc_reader_field("new_path", s->file);
        cc_reader_field("new_publication", s->info->token);
        cc_reader_field("recorded_root", s->info->root);
        if (*s->binding)
            cc_reader_field("binding_to_clear", s->binding);
        printf("excluded_paths\t%zu\nremoved_decisions\t%zu\nremoved_history_steps\t%zu\n",
               s->info->n_exclude, decisions - p->n_decisions, edits - p->history.count);
        size_t selected = 0, changed = 0;
        for (size_t i = 0; i < p->n; ++i) {
            const struct cc_selection *a = p->items + i;
            if (a->source != change->source)
                continue;
            ++selected;
            struct cc_entry e = {0};
            int found = cc_lookup(s->catalog, a->path, &e, err);
            const char *reason = NULL;
            if (found || a->kind != (uint32_t)e.kind)
                reason = "unavailable";
            else if (a->kind == CC_FILE && !e.verified)
                reason = "unverified";
            else if (a->kind == CC_FILE && cc_key_cmp(&a->key, &e.key))
                reason = "different_bytes";
            else if (e.meta_flags & CC_META_PARTIAL)
                reason = "incomplete_metadata";
            cc_entry_clear(&e);
            if (found < 0)
                return -1;
            if (reason && ++changed <= 100)
                cc_reader_field(reason, a->dest);
        }
        printf("selected_paths\t%zu\npaths_needing_review\t%zu\n", selected, changed);
    }
    s->binding[0] = 0;
    memset(s->volume, 0, sizeof(s->volume));
    s->root_birth_ns = 0;
    memcpy(s->token, s->info->token, 37);
    free(s->label);
    s->label = strdup(s->info->label);
    return s->label ? 0 : cc_fail(err, "Cannot retain the new catalog label");
}

int cc_change_draft_catalog(bool preview, int n, char **args, struct cc_error *err)
{
    int first = preview ? 3 : 4;
    if (n < first)
        return cc_fail(err, "Supply the draft publication, output file and catalog groups");
    struct cc_project p = {0};
    struct catalog_change change = {0};
    FILE *base = open_draft(args[0], args[1], &p, err);
    int rc = -1;
    char token[65];
    if (!base || confirm_draft_links(&p, n - first, args + first, &change, err) ||
        update_catalog(&p, &change, preview, err) ||
        draft_token(&p, args[0], args[2], token, err))
        goto done;
    if (!preview) {
        if (strcmp(token, args[3])) {
            cc_fail(err, "Review the changed publication again");
            goto done;
        }
        if (cc_uuid(p.revision, err))
            goto done;
    }
    rc = publish_project(&p, args[2], preview, err);
    if (!rc && preview)
        cc_reader_field("review", token);
done:
    if (base)
        fclose(base);
    free(change.prior_path);
    cc_project_release(&p);
    return rc;
}

int cc_replace_draft(bool preview, int n, char **args, struct cc_error *err)
{
    int first = preview ? 4 : 5;
    if (n < first)
        return cc_fail(err, "Supply the draft publication, output file and planned path");
    if (cc_reader_path(args[3], err))
        return -1;
    struct cc_project p = {0};
    FILE *base = open_draft(args[0], args[1], &p, err);
    int rc = -1;
    struct cc_replacement proposal;
    if (!base || confirm_draft_links(&p, n - first, args + first, NULL, err) ||
        draft_token(&p, args[0], args[2], p.snapshot, err) ||
        cc_checked_replacement(&p, args[3], NULL, preview ? NULL : args[4], &proposal, NULL, err))
        goto done;
    if (!preview && cc_uuid(p.revision, err))
        goto done;
    rc = publish_project(&p, args[2], preview, err);
    if (!rc && preview) {
        const struct cc_selection *a = cc_destination(&p, args[3]);
        char prior[129];
        cc_hex(a->key.sha512, sizeof(a->key.sha512), prior);
        cc_reader_field("destination", args[3]);
        cc_reader_field("source", p.sources[a->source].uuid);
        cc_reader_field("original", a->path);
        cc_reader_field("old_sha512", prior);
        cc_reader_field("new_sha512", proposal.hash);
        printf("old_bytes\t%" PRIu64 "\nnew_bytes\t%" PRIu64 "\nbefore\t%" PRIu64
               "\nafter\t%" PRIu64 "\nmode\t%04o\nmodified_ns\t%" PRId64
               "\nattribute_bytes\t%" PRIu64 "\n", proposal.old_size, proposal.new_size,
               proposal.before, proposal.after, proposal.mode & 07777, proposal.mtime, proposal.attrs);
        if (proposal.duplicate)
            cc_reader_field("duplicate", proposal.duplicate);
        else
            cc_reader_field("review", proposal.token);
    }
done:
    if (base)
        fclose(base);
    cc_project_release(&p);
    return rc;
}

int cc_review_approval(bool preview, int n, char **args, struct cc_error *err)
{
    int first = preview ? 3 : 4;
    if (n < first || (n - first) % 3)
        return cc_fail(err, "Supply the draft publication, output file and complete catalog links");
    struct cc_project p = {0};
    FILE *base = open_draft(args[0], args[1], &p, err);
    int rc = -1;
    if (!base || confirm_draft_links(&p, n - first, args + first, NULL, err))
        goto done;
    char token[65];
    if (cc_check_selections(&p, cc_reader_escape, err) || cc_approve_selections(&p, err) ||
        draft_token(&p, args[0], args[2], token, err))
        goto done;
    if (!preview) {
        if (strcmp(token, args[3])) {
            cc_fail(err, "The approval review changed. Validate the saved draft again");
            goto done;
        }
        if (cc_uuid(p.revision, err))
            goto done;
    }
    rc = publish_project(&p, args[2], preview, err);
    if (!rc && preview) {
        printf("planned_bytes\t%llu\n", (unsigned long long)p.planned_bytes);
        cc_reader_field("review", token);
    }
done:
    if (base)
        fclose(base);
    cc_project_release(&p);
    return rc;
}
