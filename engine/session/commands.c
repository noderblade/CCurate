#include "ccurate/plan_check.h"
#include "ccurate/maintenance_reply.h"
#include "ccurate/statistics_page.h"
#include "ccurate/inspection.h"
#include "ccurate/decision_reply.h"
#include "ccurate/pending.h"
#include "ccurate/source_order.h"
#include "ccurate/queue.h"
#include "ccurate/folders.h"
#include "ccurate/originals.h"
#include "ccurate/review_reply.h"
#include "ccurate/binding.h"
#include "internal.h"
#include "../project/job.h"
#include "search.h"
#include "selection.h"
#include "scan_batch.h"
#include "catalog_move.h"
#include "ccurate/links.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Each worker owns a complete read snapshot and a bounded lifetime for
 * all its advisory locks, including early exits and cancelled scans. */
struct lock_set {
    int *fds;
    size_t len, capacity;
};
static _Thread_local struct lock_set locks;

static int hold(const char *key, bool exclusive, struct cc_error *err)
{
    if (locks.len == locks.capacity) {
        size_t n = locks.capacity ? 2 * locks.capacity : 8;
        int *fds = realloc(locks.fds, n * sizeof(*fds));
        if (!fds)
            return cc_fail(err, "Unable to allocate lock records");
        locks.fds = fds;
        locks.capacity = n;
    }
    int fd = cc_guard(key, exclusive, err);
    if (fd >= 0)
        locks.fds[locks.len++] = fd;
    return fd;
}

static int replace(char **field, const char *value, struct cc_error *err)
{
    char *copy = strdup(value);
    if (!copy)
        return cc_fail(err, "Out of memory");
    free(*field);
    *field = copy;
    return 0;
}

/* A removable mount path can be reused by many catalogs over time. Within
 * the project only its last explicit owner can present it as a live root.
 * The original path in each independent catalog remains untouched. */
static void claim_binding(struct cc_project *p, const struct cc_source *owner)
{
    if (!*owner->binding)
        return;
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        if (s != owner && !strcmp(owner->binding, s->binding)) {
            /* Distinct known volumes can take turns in one slot. */
            if (*owner->volume && *s->volume && strcmp(owner->volume, s->volume))
                continue;
            free(s->saved_binding);
            s->saved_binding = NULL;
            s->binding[0] = 0;
            s->online = false;
        }
    }
}

static int attach(struct cc_project *p, const char *path, const struct cc_root_hint *scanned,
                  struct cc_error *err)
{
    struct cc_catalog *catalog = NULL;
    if (cc_catalog_open(path, &catalog, err))
        return -1;
    const struct cc_info *info = cc_catalog_info(catalog);
    int id = cc_source_id(p, info->uuid);
    if (id >= 0) {
        cc_catalog_close(catalog);
        return cc_fail(err, "Source already linked. Use locate to move its catalog");
    }
    struct cc_source *all = realloc(p->sources, (p->count + 1) * sizeof(*all));
    if (!all) {
        cc_catalog_close(catalog);
        return cc_fail(err, "Out of memory");
    }
    p->sources = all;
    struct cc_source *s = all + p->count++;
    *s = (struct cc_source){.file = strdup(path),
                            .uuid = strdup(info->uuid),
                            .token = strdup(info->token),
                            .binding = strdup(scanned ? info->root : ""),
                            .label = strdup(info->label),
                            .catalog = catalog,
                            .info = info};
    if (!s->file || !s->uuid || !s->token || !s->binding || !s->label)
        return cc_fail(err, "Out of memory");
    if (scanned)
        cc_remember_root(s, scanned);
    claim_binding(p, s);
    if (cc_active_job->status)
        memcpy(cc_active_job->status->registered, info->uuid, 37);
    else
        fprintf(cc_output(), "%s\n", info->uuid);
    return 0;
}

static int detach(struct cc_project *p, size_t id, struct cc_error *err)
{
    for (size_t i = 0; i < p->n; i++)
        if (p->items[i].source == id)
            return cc_fail(err, "Remove dependent placement first: %s", p->items[i].dest);
    cc_approval_exclude(p, id, NULL);
    cc_decision_detach(p, id);
    for (size_t i = 0; i < p->n; i++)
        if (p->items[i].source != CC_NO_SOURCE && p->items[i].source > id)
            --p->items[i].source;
    struct cc_source *s = p->sources + id;
    free(s->label);
    free(s->token);
    free(s->file);
    free(s->uuid);
    free(s->saved_binding);
    free(s->binding);
    if (s->catalog)
        cc_catalog_close(s->catalog);
    cc_forget(p);
    p->count--;
    memmove(s, s + 1, (p->count - id) * sizeof(*s));
    /* Only the remaining catalogs can still supply a content label. */
    p->missing = false;
    for (size_t i = 0; i < p->count; ++i)
        if (!p->sources[i].catalog)
            p->missing = true;
    return cc_decision_prune(p, err);
}

void cc_removal_clear(struct cc_removal_impact *impact)
{
    if (impact) {
        free(impact->first);
        *impact = (struct cc_removal_impact){0};
    }
}

/* The project is private to this read-only request. Simulate the edit to include
 * orphaned content labels and approvals that depend on alternative suppliers. */
static int removal_impact(struct cc_project *p, const char *uuid, struct cc_error *err)
{
    int id = cc_source_id(p, uuid);
    if (id < 0)
        return cc_fail(err, "Unknown source UUID");
    struct cc_removal_impact result = {0};
    memcpy(result.snapshot, p->snapshot, sizeof(result.snapshot));
    const char *first = NULL;
    size_t before = 0;
    for (size_t i = 0; i < p->n; ++i) {
        if (cc_cancelled)
            return cc_fail(err, "Source removal review cancelled");
        if (p->items[i].source == (size_t)id) {
            if (!first)
                first = p->items[i].dest;
            ++result.blocked;
        }
        before += p->items[i].n_facts != 0;
    }
    if (first) {
        result.first = strdup(first);
        if (!result.first)
            return cc_fail(err, "Cannot retain the dependent placement");
    } else {
        result.decisions = p->n_decisions;
        result.history = p->history.count;
        if (detach(p, id, err))
            return -1;
        result.decisions -= p->n_decisions;
        for (size_t i = 0; i < p->n; ++i)
            before -= p->items[i].n_facts != 0;
        result.affected = before;
    }
    if (cc_active_job->removal) {
        *cc_active_job->removal = result;
        return 0;
    }
    fprintf(cc_output(), "removal\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t",
            result.blocked, result.affected, result.decisions, result.history);
    if (result.first)
        escaped(result.first);
    fputc('\n', cc_output());
    cc_removal_clear(&result);
    return 0;
}

static void verified_database(const char *revision, bool project)
{
    if (cc_active_job && cc_active_job->verification) {
        struct cc_verification *out = cc_active_job->verification;
        out->project = project;
        memcpy(out->revision, revision, sizeof(out->revision));
    } else {
        fprintf(cc_output(), "Database verified    /    Full %s    /    Revision %s\n",
                project ? "project" : "catalog", revision);
    }
}

static int check_file(const char *file, struct cc_error *err)
{
    struct cc_catalog *c = NULL;
    struct cc_project p = {0};
    struct stat st;
    if (!stat(file, &st) && S_ISDIR(st.st_mode))
        return cc_archive_verify(file, false, err);
    int rc;
    if (!cc_catalog_open(file, &c, NULL)) {
        rc = cc_catalog_verify(c, err);
        if (!rc)
            verified_database(cc_catalog_info(c)->token, false);
        cc_catalog_close(c);
    } else {
        rc = cc_project_read(file, &p, err);
        if (!rc)
            verified_database(p.revision, true);
        cc_project_close(&p);
    }
    return rc;
}
static bool intersects(const char *root, const char *path)
{
    return cc_under(root, path) || cc_under(path, root);
}

static int check_root(struct cc_project *p, const char *file, const char *root,
                      struct cc_error *err)
{
    struct stat st;
    if (!root || lstat(root, &st) || !S_ISDIR(st.st_mode))
        return cc_fail(err, "Select a mounted directory");
    if (cc_under(root, file))
        return cc_fail(err, "Keep the project outside the scanned or target root");
    for (size_t i = 0; i < p->count; i++)
        if (cc_under(root, p->sources[i].file))
            return cc_fail(err, "Keep source catalogs outside scanned or target roots");
    return 0;
}

/* Only a whole-source scan can reconcile a changed external publication.
 * Offline edits preserve the previous binding's trust state. */
enum publication_step { before_edit, after_edit, after_scan };

static int publication(struct cc_source *s, enum publication_step step, struct cc_error *err)
{
    struct cc_catalog *current = NULL;
    if (cc_catalog_open(s->file, &current, err))
        return -1;
    const struct cc_info *info = cc_catalog_info(current);
    int rc = 0;
    if (strcmp(info->uuid, s->uuid) || (step == before_edit && strcmp(info->token, s->info->token)))
        rc = cc_fail(err, "Source changed. Review the current catalog first");
    else if (step != before_edit) {
        if (step == after_scan || !strcmp(s->token, s->info->token))
            memcpy(s->token, info->token, 37);
        cc_catalog_close(s->catalog);
        s->catalog = current;
        s->info = info;
        return 0;
    }
    cc_catalog_close(current);
    return rc;
}

/* The mount may change after the job starts. Keep one handle per live
 * source so read_donor can reject a replacement cheaply for every file. */
static void pin_sources(struct cc_project *p)
{
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (!s->online)
            continue;
        int fd = open(s->binding, O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        struct cc_root_hint hint;
        bool failed = fd < 0 || cc_root_observe(fd, &hint);
        if (failed || memcmp(&hint, &s->observed, sizeof(hint))) {
            /* A replacement is not an I/O failure. Ignore errno after success. */
            s->binding_error = failed ? errno : 0;
            if (fd >= 0)
                close(fd);
            s->online = false;
            cc_progress("Source unavailable or replaced before copy: %s\n", s->binding);
        } else
            s->pinned_root_plus_one = fd + 1;
    }
}

static void unpin_sources(struct cc_project *p)
{
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (s->pinned_root_plus_one)
            close(s->pinned_root_plus_one - 1);
        s->pinned_root_plus_one = 0;
    }
}

/* A token only detects a changed selection between CLI processes. It grants
 * no authority to skip preflight. Use descriptor review for weak roots. */
static int target_token(const struct cc_project *p, const char *path, const char *identity, int fd,
                        char token[65], struct cc_error *err)
{
    struct cc_root_hint hint;
    struct stat st;
    if (cc_root_observe(fd, &hint) || fstat(fd, &st))
        return cc_fail(err, "Cannot observe the selected destination");
    if (!*identity && cc_root_compare(&hint, &hint) != CC_ROOT_MATCH)
        return 1;
    char *text = NULL;
    const char *scope = cc_active_job->portable_names ? "portable" : "native";
    int n = asprintf(&text, "review2\n%s\n%s\n%s\n%s\n%" PRId64 "\n%ju\n%s", scope,
                     p->snapshot, identity,
                     hint.volume, hint.birth_ns, (uintmax_t)st.st_ino, path);
    uint8_t digest[32];
    if (n < 0)
        return cc_fail(err, "Cannot allocate review token");
    int rc = cc_sha256(text, (size_t)n, digest);
    free(text);
    if (rc)
        return cc_fail(err, "Cannot create review token");
    cc_hex(digest, sizeof(digest), token);
    return 0;
}

static int migration(struct cc_project *p, bool status, int n, char **args, struct cc_error *err)
{
    uint64_t offset = 0, limit = 100;
    if (n == 3 && (cc_decimal(args[1], &offset) || cc_decimal(args[2], &limit)))
        return cc_fail(err, "Invalid job page");
    char *target = realpath(args[0], NULL);
    if (!target || !*p->archive || !p->approved || !p->n) {
        free(target);
        return cc_fail(err, "Select a bound archive and a saved, approved plan");
    }
    int fd = hold(target, false, err) < 0
                 ? -1
                 : open(target, O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC);
    struct cc_migration report = {0};
    int rc = fd < 0   ? cc_fail(err, "Archive unavailable or busy")
             : status ? cc_plan_status(p, target, fd, offset, limit, err)
                      : cc_plan_verify(p, target, fd, &report, err);
    if (fd >= 0)
        close(fd);
    free(target);
    if (status || (rc != 0 && rc != 2))
        return rc;
    struct cc_plan_check *check = cc_active_job->plan_check;
    if (check) {
        check->totals = report;
        memcpy(check->snapshot, p->snapshot, sizeof(check->snapshot));
        check->migration = true;
    } else {
#define total(field)                                                                               \
    fprintf(cc_output(), #field "\t%" PRIu64 "\t%" PRIu64 "\n", report.field, report.field##_bytes)
        total(expected);
        total(verified);
        total(missing);
        total(pending);
        total(unexpected);
        total(mismatch);
#undef total
    }
    if (rc == 2 && !*err->message)
        cc_fail(err, "Migration incomplete. Review the counts and the approved plan");
    return rc;
}

static int mixed_batch(struct cc_project *p, const char *op, int n, char **args,
                       struct cc_error *err)
{
    bool paged = !strncmp(op, "preview-", 8);
    struct cc_batch batch = {.preview = strncmp(op, "add-", 4) != 0,
                             .eligible = strstr(op, "-eligible") != NULL,
                             .limit = 100};
    if (paged) {
        if (n < 5 || cc_decimal(args[0], &batch.offset) || cc_decimal(args[1], &batch.limit)) {
            return cc_fail(err, "Use OFFSET LIMIT followed by UUID, path and destination triples");
        }
        n -= 2;
        args += 2;
    }
    uint64_t before = p->planned_bytes, offset = batch.offset;
    int rc;
    if (strstr(op, "-results")) {
        bool scope = n >= 3 && !strcmp(args[0], "--from");
        if ((!scope && n != 2) ||
            (*args[1] && (!cc_valid_path(args[1]) || cc_under(".ccurate", args[1]))))
            return cc_fail(err, "Choose a search and a relative output folder");
        batch.folder = args[1];
        batch.eligible = true;
        char *search[] = {"search", args[0]};
        rc = cc_result_selection(p, scope ? n - 2 : 2, scope ? args + 2 : search, &batch, err);
    } else {
        rc = cc_plan_mixed(p, &batch, n, args, err);
    }
    if (batch.preview && cc_active_job->review_reply) {
        if (!cc_cancelled && (!rc || batch.collisions) &&
            cc_batch_reply(cc_active_job->review_reply, p, &batch, before, offset, err))
            rc = -1;
        cc_batch_clear(&batch);
        return rc;
    }
    for (size_t i = 0; i < batch.collisions; ++i) {
        const struct cc_conflict *c = batch.conflicts + i;
        fputs("conflict", cc_output());
        for (int j = 0; j < 2; j++) {
            const struct cc_selection *a = j ? c->right : c->left;
            fprintf(cc_output(), "\t%s\t%s\t", a < p->items + batch.before ? "planned" : "batch",
                    a->source == CC_NO_SOURCE ? "" : p->sources[a->source].uuid);
            escaped(a->path);
            fputc('\t', cc_output());
            escaped(a->dest);
        }
        fputc('\n', cc_output());
    }
    for (size_t i = 0; !rc && i < batch.shown; ++i) {
        const struct cc_plan_notice *row = &batch.notices[i];
        fprintf(cc_output(), "%s\t%s\t", row->existing ? "repeat" : "omitted",
                p->sources[row->source].uuid);
        escaped(row->path);
        fputc('\t', cc_output());
        escaped(row->requested);
        fputc('\t', cc_output());
        escaped(row->existing ? row->existing : row->reason);
        if (row->existing) {
            fprintf(cc_output(), "\t%s", row->reason);
        }
        fputc('\n', cc_output());
    }
    cc_batch_clear(&batch);
    return rc;
}

static int command(const char *op, const char *file, struct cc_project *p, int n, char **v,
                   bool view, struct cc_error *err)
{
#define is(name) (!strcmp(op, name))
    if (is("init") && (n == 1 || n == 3) && *v[0]) {
        if (cc_uuid(p->revision, err) || replace(&p->name, v[0], err) ||
            replace(&p->layout, "", err) || replace(&p->notes, "", err))
            return -1;
        if (n == 3) {
            /* The Home shortcuts choose a new project file explicitly.
             * Reject a bad catalog or unsafe location before creating it. */
            char *path = realpath(v[2], NULL);
            if (!path) {
                return cc_fail(err, "Choose an existing folder or catalog file");
            }
            int result;
            if (!strcmp(v[1], "--catalog")) {
                result = attach(p, path, NULL, err);
                if (!result && cc_under(p->sources[0].info->root, file)) {
                    result = cc_fail(err, "Choose a project file outside the source root");
                }
            } else if (!strcmp(v[1], "--source")) {
                result = check_root(p, file, path, err);
            } else {
                result = cc_fail(err, "Choose --catalog FILE or --source ROOT");
            }
            free(path);
            if (result) {
                return -1;
            }
        }
        return cc_project_store(file, p, true, err);
    }
    if (is("init"))
        return cc_fail(err, "Choose a project name");
    if (view ? cc_project_view(file, p, err) : cc_project_read(file, p, err))
        return -1;
    if (is("job-progress")) {
        uint64_t offset = 0, limit = 0;
        unsigned options = 0;
        while (n) {
            unsigned flag = !strcmp(v[n - 1], "--states") ? CC_JOB_TOTALS
                            : !strcmp(v[n - 1], "--if-present") ? CC_JOB_IF_PRESENT : 0;
            if (!flag || (options & flag))
                break;
            options |= flag;
            --n;
        }
        if (n && (n != 2 || cc_decimal(v[0], &offset) || cc_decimal(v[1], &limit))) {
            return cc_fail(err, "Use job-progress PROJECT [OFFSET LIMIT] [--states] [--if-present]");
        }
        return cc_job_details(file, p, offset, limit, options, err);
    }
    /* Verify the frozen revision independently of any now-missing catalogs. */
    if ((is("verify-migration") && n == 1) || (is("job-status") && (n == 1 || n == 3))) {
        const char *expected = cc_active_job->expected;
        if (expected && *expected) {
            if (cc_open_sources(p, err))
                return -1;
            if (strcmp(p->snapshot, expected))
                return cc_fail(err, "Plan changed. Refresh the project before verification");
        }
        int result = migration(p, is("job-status"), n, v, err);
        if (!result && cc_active_job->queue && is("job-status"))
            memcpy(cc_active_job->queue->revision, p->revision, 37);
        return result;
    }
    if (is("notes") && !n) {
        /* Notes remain readable even without access to linked catalogs.
         * The project revision is available before opening any sources. */
        struct cc_status *reply = cc_active_job->status;
        if (reply) {
            reply->notes = strdup(p->notes);
            if (!reply->notes)
                return cc_fail(err, "Cannot allocate project notes");
            memcpy(reply->revision, p->revision, sizeof(reply->revision));
            return 0;
        }
        fputs("notes\t", cc_output());
        escaped(p->notes);
        fputc('\n', cc_output());
        return 0;
    }
    if (is("set-notes") && (n == 1 || n == 2)) {
        if (n == 2 && strcmp(v[1], p->notes)) {
            return cc_fail(err,
                           "Notes changed in another session. Copy your edits before reloading");
        }
        if (replace(&p->notes, v[0], err)) {
            return -1;
        }
        return cc_project_store(file, p, false, err);
    }
    if (is("layout-load") && !n) {
        struct cc_status *reply = cc_active_job->status;
        if (reply) {
            reply->layout = strdup(p->layout);
            if (!reply->layout)
                return cc_fail(err, "Cannot allocate the saved workspace");
            memcpy(reply->revision, p->revision, sizeof(reply->revision));
        } else
            fprintf(cc_output(), "%s\n", p->layout);
        return 0;
    }
    if (is("layout-save") && n == 1) {
        if (replace(&p->layout, v[0], err))
            return -1;
        return cc_project_store(file, p, false, err);
    }
    if (is("locate") && n == 2) {
        int id = cc_source_id(p, v[0]);
        char *path = realpath(v[1], NULL);
        if (id < 0 || !path) {
            free(path);
            return cc_fail(err, "Unknown source or catalog");
        }
        if (hold(path, false, err) < 0) {
            free(path);
            return -1;
        }
        free(p->sources[id].file);
        p->sources[id].file = path;
    }
    /* Hold publications from the initial read through review and storage.
     * Execution can correct donor paths and therefore needs exclusive access. */
    if (is("approve") || is("replace-current") || is("preflight") || is("execute")) {
        for (size_t i = 0; i < p->count; ++i) {
            if (hold(p->sources[i].file, is("execute"), err) < 0) {
                return -1;
            }
        }
    }
    /* Navigation and inspectors need a few pages even when the project
     * has millions of siblings. Bulk reads promote each index separately.
     * Writers and explicit validation keep their eager checks. */
    bool browse = view && (is("status") || is("check-binding") || is("check-folder") ||
                           is("exclusions") || is("directory") ||
                           is("locations") || is("plan-tree") || is("folder-nodes") ||
                           is("list") || is("live-path") || is("hex") || is("unverified") ||
                           is("originals") || is("review-originals") || is("plan") ||
                           is("plan-details") ||
                           is("usage") || is("usage-groups") || is("decisions") || is("labels"));
    if (browse ? cc_browse_sources(p, err) : cc_open_sources(p, err))
        return -1;
    bool initial = is("scan") || is("scan-resume");
    if (cc_active_job->expected && *cc_active_job->expected &&
        strcmp(p->snapshot, cc_active_job->expected) &&
        !(initial && cc_scan_matches(cc_active_job->scan_batch, p, cc_active_job->expected)))
        return cc_fail(err, "Project or catalog changed. Refresh and review the current selection");
    if (is("impact-detach") && n == 1)
        return removal_impact(p, v[0], err);
    if (is("check-binding") && n == 2) {
        int id = cc_source_id(p, v[0]);
        if (id < 0 || !p->sources[id].catalog)
            return cc_fail(err, "Locate the catalog before checking a source");
        char *root = realpath(v[1], NULL);
        int rc = check_root(p, file, root, err);
        if (!rc)
            rc = cc_binding_review(p->sources + id, root, NULL, err);
        free(root);
        return rc;
    }
    if ((is("archive-manage") && n >= 2) || (is("archive-folder") && (n == 2 || n == 3))) {
        char *target = realpath(v[0], NULL);
        int rc = check_root(p, file, target, err);
        for (size_t i = 0; !rc && i < p->count; ++i) {
            const struct cc_source *s = p->sources + i;
            if (intersects(s->binding, target) || (s->info && intersects(s->info->root, target))) {
                rc = cc_fail(err, "Keep archive management outside all source folders");
            }
        }
        if (!rc) {
            if (cc_active_job->maintenance)
                memcpy(cc_active_job->maintenance->snapshot, p->snapshot, sizeof(p->snapshot));
            rc = is("archive-folder")
                     ? cc_archive_folder(p, target, v[1], n == 3 ? v[2] : NULL, err)
                     : cc_manage_archive(p, target, n - 1, v + 1, err);
        }
        free(target);
        return rc;
    }
    if (is("goal") || is("coverage") || is("decisions") || is("members") || is("labels"))
        return cc_decide(p, op, n, v, err);
    if (is("exclusion-impact") && n >= 4 && !strcmp(v[2], "--projects")) {
        int id = cc_source_id(p, v[0]);
        if (id < 0 || !p->sources[id].catalog)
            return cc_fail(err, "Locate the source catalog before reviewing exclusions");
        if (cc_exclusion_impact(p, (size_t)id, v[1], err))
            return -1;
        struct cc_exclusion_review *reply = cc_active_job->exclusion;
        if (reply && !(reply->projects = calloc(n - 3, sizeof(*reply->projects))))
            return cc_fail(err, "Cannot reserve linked project results");
        for (int i = 3; i < n; ++i) {
            if (cc_cancelled)
                return cc_fail(err, "Linked project review cancelled");
            struct cc_link_effect effect;
            struct cc_error problem = {0};
            int linked = cc_link_effect(v[i], v[0], p->sources[id].file, v[1], &effect, &problem);
            if (reply) {
                struct cc_exclusion_project *row = reply->projects + reply->n_projects++;
                row->state = linked < 0 ? CC_LINK_UNKNOWN : linked ? CC_UNLINKED : CC_LINKED;
                row->effect = effect;
                if (!(row->file = strdup(v[i])))
                    return cc_fail(err, "Cannot save linked project path");
                continue;
            }
            fprintf(cc_output(), "project\t");
            escaped(v[i]);
            if (linked)
                fprintf(cc_output(), "\t%s\n", linked < 0 ? "unknown" : "unlinked");
            else {
                fprintf(cc_output(), "\tlinked\t%" PRIu64 "\t", effect.placements);
                escaped(effect.project);
                fputc('\n', cc_output());
                free(effect.project);
            }
        }
        return cc_cancelled ? cc_fail(err, "Linked project review cancelled") : 0;
    }
    if (is("check-folder")) {
        int id = n == 1 || n == 2 ? cc_source_id(p, v[0]) : -1;
        if (id < 0)
            return cc_fail(err, "Use check-folder PROJECT SOURCE_UUID [FOLDER]");
        struct cc_folder_check check;
        if (cc_check_bound_folder(p->sources + id, n == 2 ? v[1] : "", &check, err))
            return -1;
        if (cc_active_job->folder_check) {
            *cc_active_job->folder_check = check;
            return 0;
        }
        fprintf(cc_output(),
                "children\t%s\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
                check.trusted ? "matched" : "uncertain", check.added, check.missing, check.changed,
                check.same, check.unresolved);
        return 0;
    }
    if (!view && p->stale && cc_decision_prune(p, err))
        return -1;
    if (is("move-catalog") && n == 2) {
        int id = cc_source_id(p, v[0]);
        if (id < 0 || !p->sources[id].catalog)
            return cc_fail(err, "Locate the catalog before moving it");
        struct cc_source *s = p->sources + id;
        if (hold(s->file, true, err) < 0 || publication(s, before_edit, err))
            return -1;
        return cc_move_catalog(p, file, s, v[1], err);
    }
    bool scan = initial || is("refresh") || is("refresh-confirmed") || is("incremental") ||
                is("execute") || is("retry");
    /* Descriptors intentionally live until the job ends, covering the
     * final atomic publication and all cleanup paths. */
    if (scan) {
        if (hold("scan priority", false, err) < 0)
            return -1;
        int guard = -1;
        for (int i = 0; i < 100 && !cc_cancelled; i++) {
            guard = hold("scan/manual admission", false, err);
            if (guard >= 0)
                break;
            usleep(50000);
        }
        if (guard < 0)
            return -1;
        err->message[0] = 0;
    }
    int rc = 0;
    bool unresolved_retry = false;
    if (is("prefer") && n == 3)
        rc = cc_prefer(p, v[0], v[1], v[2], err);
    else if (is("prefer-many") && n >= 3 && n % 3 == 0)
        rc = cc_prefer_many(p, n / 3, v, err);
    else if (is("review") && n && !strcmp(v[0], "--matches"))
        rc = cc_review_selected(p, n - 1, v + 1, err);
    else if (is("set-goal") || is("review") || is("reject") || is("tag") || is("collection"))
        rc = cc_decide(p, op, n, v, err);
    else if ((initial && n >= 4) || (is("attach") && n == 1)) {
        char *path = cc_canonical(v[0]);
        if (!path)
            return cc_fail(err, "Unknown catalog directory");
        struct cc_root_hint observed = {0};
        if (scan) {
            char *root = realpath(v[1], NULL);
            if (check_root(p, file, root, err))
                rc = -1;
            else if (!access(path, F_OK) || cc_under(root, path))
                rc = cc_fail(err, "Choose a new catalog outside the source");
            for (size_t i = 0; i < p->count && !rc; i++) {
                const char *leaf = strrchr(path, '/') + 1;
                if (cc_under(p->sources[i].binding, path))
                    rc = cc_fail(err, "Cannot write inside a source");
                if (strlen(leaf) == 40 && !strcmp(leaf + 36, ".cci") &&
                    !strncmp(leaf, p->sources[i].uuid, 36))
                    rc = cc_fail(err, "That UUID already belongs to a source");
            }
            if (!rc && hold(path, true, err) < 0)
                rc = -1;
            if (!rc && !access(path, F_OK))
                rc = cc_fail(err, "Catalog already exists. Attach it first");
            if (!rc)
                rc = cc_new_source(p, path, root, n, v, is("scan-resume"), &observed, err);
            free(root);
        }
        if (!rc)
            rc = attach(p, path, scan ? &observed : NULL, err);
        free(path);
    } else if (is("impact-results") || is("impact-mixed") || is("impact-eligible") || is("preview-mixed") ||
               is("preview-eligible")) {
        return mixed_batch(p, op, n, v, err);
    } else if (is("add-results") || is("add-mixed") || is("add-eligible")) {
        size_t before = p->n;
        rc = mixed_batch(p, op, n, v, err);
        if (!rc && before == p->n) {
            return 0;
        }
    } else if (is("mkdir") && n == 1) {
        rc = cc_plan_mkdir(p, v[0], err);
    } else if ((is("undo") || is("redo")) && !n) {
        rc = cc_plan_swap(p, is("redo"), err);
    } else if (is("validate") && !n) {
        /* Validation owns a private project. Discard captured facts on return. */
        return cc_validate_plan(p, err);
    } else if (is("approve") && (!n || (n == 1 && !strcmp(v[0], "--local-owner")))) {
        cc_active_job->local_owner = n != 0;
        rc = cc_plan_run(p, NULL, err);
    } else if ((is("preflight") || is("execute")) && n == 1) {
        if (!p->approved)
            return cc_fail(err, "Review and approve the current plan first");
        char *target = realpath(v[0], NULL);
        rc = check_root(p, file, target, err);
        for (size_t i = 0; i < p->count && !rc; i++) {
            struct cc_source *s = p->sources + i;
            if (intersects(s->binding, target) || (s->info && intersects(s->info->root, target)))
                rc = cc_fail(err, "Source and destination overlap");
        }
        if (!rc && hold(target, true, err) < 0)
            rc = -1;
        struct cc_review *review = cc_active_job->target;
        int target_fd = rc ? -1 : open(target, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (!rc && target_fd < 0)
            rc = cc_fail(err, "Cannot pin target directory");
        char identity[37] = {0};
        if (!rc) {
            int known = cc_archive_identity(target, identity, err);
            if (known < 0)
                rc = -1;
            else if (*p->archive && strcmp(p->archive, identity))
                rc = cc_fail(err,
                             "Unexpected archive. Mount the original destination before resuming");
        }
        if (!rc && is("execute") && review) {
            struct stat a, b;
            if (review->fd < 0 || review->portable_names != cc_active_job->portable_names ||
                strcmp(review->uuid, identity) ||
                strcmp(p->snapshot, review->snapshot) || fstat(review->fd, &a) ||
                fstat(target_fd, &b) || a.st_dev != b.st_dev || a.st_ino != b.st_ino)
                rc = cc_fail(err, "The checked destination changed. Review the target again");
        }
        const char *token = cc_active_job->review_token;
        char actual[65] = {0};
        if (!rc && token && (!*p->archive || *token)) {
            int weak = target_token(p, target, identity, target_fd, actual, err);
            if (weak < 0)
                rc = -1;
            else if (is("execute") && (weak || !*token || strcmp(actual, token)))
                rc = cc_fail(err, "First destination or plan not confirmed. Run preflight and "
                                  "supply --review TOKEN or use execute --interactive");
        }
        if (!rc) {
            struct cc_target scope = {target, file, identity, target_fd, is("execute")};
            if (scope.execute)
                pin_sources(p);
            if (!scope.execute && cc_active_job->review_reply) {
                struct cc_review_reply *r = cc_active_job->review_reply;
                r->kind = CC_REVIEW_PREFLIGHT;
                memcpy(r->snapshot, p->snapshot, sizeof(r->snapshot));
            }
            rc = cc_plan_run(p, &scope, err);
            if (scope.execute)
                unpin_sources(p);
            if (!rc && review && !scope.execute) {
                review->portable_names = cc_active_job->portable_names;
                review->fd = target_fd;
                target_fd = -1;
                memcpy(review->uuid, identity, 37);
                memcpy(review->snapshot, p->snapshot, sizeof(review->snapshot));
            }
            if (!rc && token && !scope.execute && !*p->archive)
                fprintf(cc_output(), "review\t%s\n", *actual ? actual : "interactive");
        }
        if (target_fd >= 0)
            close(target_fd);
        free(target);
        return rc;
    } else if ((is("impact-move") && n == 2) || (is("impact-remove") && n == 1)) {
        return cc_edit_impact(p, v[0], n == 2 ? v[1] : NULL, err);
    } else if (is("replacement") && (n == 1 || n == 2)) {
        struct cc_replacement proposal;
        if (cc_plan_replace(p, v[0], n == 2 ? v[1] : NULL, NULL, &proposal, err)) {
            return -1;
        }
        struct cc_review_reply *reply = cc_active_job->review_reply;
        if (reply) {
            reply->kind = CC_REVIEW_REPLACEMENT;
            memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
            reply->replacement = proposal;
            if (proposal.duplicate && !(reply->replacement.duplicate = strdup(proposal.duplicate)))
                return cc_fail(err, "Cannot retain duplicate output name");
            return 0;
        }
        fprintf(cc_output(),
                "replacement\t%s\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64
                "\t%04o\t%" PRId64 "\t%" PRIu64 "\t%s\t",
                proposal.token, proposal.old_size, proposal.new_size, proposal.before,
                proposal.after, proposal.mode & 07777u, proposal.mtime, proposal.attrs,
                proposal.hash);
        if (proposal.duplicate) {
            escaped(proposal.duplicate);
        }
        fputc('\n', cc_output());
        return ferror(cc_output()) ? cc_fail(err, "Cannot write replacement review") : 0;
    } else if (is("replace-current") && (n == 2 || n == 3)) {
        struct cc_replacement proposal;
        rc = cc_plan_replace(p, v[0], n == 3 ? v[2] : NULL, v[1], &proposal, err);
    } else if ((is("move") && n == 2) || (is("remove") && n == 1)) {
        rc = cc_plan_edit(p, v[0], n == 2 ? v[1] : NULL, err);
    } else if (is("locate") && n == 2) {
        /* Keep the previous approval and publication stamp. A successor
         * can change a label, lose a donor or carry different metadata.
         * Verify its entire body before saving the replacement path. */
        int id = cc_source_id(p, v[0]);
        if (id < 0 || !p->sources[id].catalog)
            return cc_fail(err, "The selected source catalog disappeared");
        struct cc_source *s = p->sources + id;
        if (cc_catalog_verify(s->catalog, err) || publication(s, before_edit, err) ||
            replace(&s->label, s->info->label, err))
            return -1;
    } else if ((is("detach") && n == 1) || (is("unbind") && n == 1) ||
               (is("bind") && (n == 2 || n == 3)) ||
               (is("describe") && n == 3) || (is("exclude") && n == 2) ||
               (is("refresh-confirmed") && n == 1) || (is("retry") && n >= 2) ||
               (is("include") && n == 2) ||
               ((is("refresh") || is("incremental")) && (n == 1 || n == 2)) ||
               ((is("add") || is("impact")) && n >= 3 && (n % 2))) {
        int id = cc_source_id(p, v[0]);
        if (id < 0)
            return cc_fail(err, "Unknown source UUID");
        struct cc_source *s = p->sources + id;
        if (is("detach"))
            rc = detach(p, id, err);
        else if (is("unbind") || is("bind")) {
            bool bind = is("bind");
            char *root = bind ? realpath(v[1], NULL) : NULL;
            rc = bind ? check_root(p, file, root, err) : 0;
            if (!rc && n == 3)
                rc = cc_binding_review(s, root, v[2], err);
            if (!rc)
                rc = replace(&s->binding, bind ? root : "", err);
            if (!rc) {
                free(s->saved_binding);
                s->saved_binding = NULL;
                claim_binding(p, s);
            }
            free(root);
        } else if (!s->catalog)
            return cc_fail(err, "Locate missing catalog first");
        else if (is("impact"))
            return cc_plan_batch(p, id, n - 1, v + 1, true, err);
        else if (is("add"))
            rc = cc_plan_batch(p, id, n - 1, v + 1, false, err);
        else {
            if (hold(s->file, true, err) < 0 || publication(s, before_edit, err))
                return -1;
            uint64_t pending = s->info->unverified;
            uint64_t issues = s->info->issues;
            char token[37];
            memcpy(token, s->info->token, sizeof(token));
            if (is("retry")) {
                rc = cc_retry_pending(s, (const char *const *)(v + 1), n - 1, err);
            } else if (is("include")) {
                rc = cc_include(s->file, v[1], err);
            } else if (is("describe")) {
                rc = cc_catalog_describe(s->file, v[1], v[2], err);
                if (!rc)
                    rc = replace(&s->label, v[1], err);
            } else if (is("exclude")) {
                rc = cc_exclude(s->file, v[1], err);
                if (!rc)
                    cc_approval_exclude(p, id, v[1]);
            } else
                rc = cc_refresh_bound(s, n == 2 ? v[1] : NULL, !is("incremental"),
                                      is("refresh-confirmed"), err);
            if (!rc)
                rc = publication(s, scan && n == 1 ? after_scan : after_edit, err);
            if (!rc && is("retry")) {
                if (!strcmp(token, s->info->token)) {
                    return cc_fail(err, "Still unresolved. Check the mount and review the file reasons");
                }
                if (s->info->unverified < pending) {
                    fprintf(cc_output(), "verified\t%" PRIu64 "\t%" PRIu64 "\n",
                            pending - s->info->unverified, s->info->unverified);
                } else if (s->info->issues < issues) {
                    fprintf(cc_output(), "resolved\t%" PRIu64 "\t%" PRIu64 "\n",
                            issues - s->info->issues, s->info->issues);
                } else {
                    /* The file may now be locked or missing. Persist this
                     * publication even though no requested issue cleared. */
                    unresolved_retry = true;
                }
                cc_progress("Unverified files: %" PRIu64 ". Incomplete metadata: %" PRIu64 "\n",
                            s->info->unverified, s->info->metadata_partial);
            }
            if (!rc && !is("describe"))
                rc = cc_decision_prune(p, err);
        }
    } else
        return query(p, op, n, v, err);
    if (!rc && cc_uuid(p->revision, err))
        return -1;
    if (!rc) {
        rc = cc_project_store(file, p, false, err);
    }
    if (!rc && unresolved_retry) {
        return cc_fail(err, "File observations changed. Review the remaining issues in Scan");
    }
    return rc;
#undef is
}

static int schedule(const char *file, const char *op, int n, char **v, struct cc_error *err)
{
    struct cc_check_request query = {.file = file, .limit = 100};
    bool status = !strcmp(op, "audit-status");
    if (status) {
        if (n && ((n != 2 && n != 3) || cc_decimal(v[0], &query.offset) ||
                  cc_decimal(v[1], &query.limit))) {
            return cc_fail(err, "Use audit-status STATE [OFFSET LIMIT [FILTER]]");
        }
        query.filter = n == 3 ? v[2] : NULL;
    } else if (!strcmp(op, "audit-plan")) {
        if ((n != 2 && n != 3) || cc_decimal(v[1], &query.days) || !query.days ||
            query.days > 36500) {
            return cc_fail(err, "Use audit-plan STATE TARGET DAYS [SUBTREE] with 1 to 36500 days");
        }
        query.target = v[0];
        query.scope = n == 3 ? v[2] : NULL;
    } else {
        if (n == 3 && !strcmp(v[1], "path")) {
            query.path = v[2];
        } else if ((n != 1 && n != 2) ||
                   (n == 2 && strcmp(v[1], "all") && strcmp(v[1], "due"))) {
            return cc_fail(err, "Use audit-run STATE TARGET [due|all|path RELATIVE_PATH]");
        }
        query.target = v[0];
        query.all = n == 2 && !strcmp(v[1], "all");
    }
    if (hold(file, !status, err) < 0) {
        return -1;
    }
    return cc_schedule(&query, err);
}

static int dispatch(int argc, char **argv, struct cc_error *err)
{
    if (argc < 3)
        return cc_fail(err, "Missing path. Run ccurate --help");
    const char *op = argv[1], *path = argv[2];
    if (!strcmp(op, "verify") && argc == 3)
        return check_file(path, err);
    if (!strcmp(op, "archive-file") && argc == 5) {
        return cc_archive_file(path, argv[3], argv[4], err);
    }
    if (!strcmp(op, "archive-names")) {
        uint64_t offset = 0, limit = 100;
        bool live = argc == 9 && !strcmp(argv[7], "--verify");
        if (argc != 3 && ((!live && argc != 7) || cc_decimal(argv[5], &offset) ||
                          cc_decimal(argv[6], &limit))) {
            return cc_fail(err, "Use archive-names TARGET [UUID FOLDER OFFSET LIMIT "
                           "[--verify ARCHIVE_UUID]]");
        }
        return cc_archive_names(path, argc == 3 ? "" : argv[3], argc == 3 ? "" : argv[4],
                                offset, limit, live ? argv[8] : NULL, err);
    }
    if (!strcmp(op, "archive-activate") && argc == 3) {
        return cc_archive_activate(path, err);
    }
    if ((!strcmp(op, "archive-import") || !strcmp(op, "archive-index")) && argc == 4) {
        return cc_archive_exchange(path, argv[3], !strcmp(op, "archive-import"), err);
    }
    if (!strcmp(op, "archive-inspect")) {
        uint64_t offset = 0, limit = 100;
        if (argc != 3 && (argc != 5 || cc_decimal(argv[3], &offset) || cc_decimal(argv[4], &limit)))
            return cc_fail(err, "Use archive-inspect TARGET [OFFSET LIMIT]");
        return cc_archive_inspect(path, offset, limit, err);
    }
    if (!strcmp(op, "audit") && argc == 4)
        return cc_audit_scope(path, argv[3], err);
    if ((!strcmp(op, "restore") || !strcmp(op, "restore-check")) && argc == 6)
        return cc_restore_scope(path, argv[3], argv[5], argv[4], !strcmp(op, "restore"), err);
    if (!strcmp(op, "archive-verify") && argc == 3)
        return cc_archive_verify(path, false, err);
    if (!strcmp(op, "audit") && argc == 3)
        return cc_archive_verify(path, true, err);
    if (!strcmp(op, "export") && argc == 4)
        return cc_archive_report(path, cc_output(), argv[3], err);
    if (!strcmp(op, "export") && argc == 3)
        return cc_archive_export(path, cc_output(), err);
    if (!strcmp(op, "restore") && argc == 5)
        return cc_restore(path, argv[3], argv[4], err);
    if (!strcmp(op, "restore-check") && argc == 5)
        return cc_restore_check(path, argv[3], argv[4], err);
    char *file = cc_canonical(path);
    if (!file)
        return cc_fail(err, "Invalid project location");
    if (!strcmp(op, "audit-plan") || !strcmp(op, "audit-status") || !strcmp(op, "audit-run")) {
        struct stat st;
        int rc = !lstat(path, &st) && S_ISLNK(st.st_mode)
                     ? cc_fail(err, "Choose an audit state file directly")
                     : schedule(file, op, argc - 3, argv + 3, err);
        free(file);
        return rc;
    }
    struct cc_project p = {0};
    const char *reads[] = {
        "goal",         "coverage",        "decisions",    "members",      "labels",
        "check-binding", "status",       "capacity",        "list",         "directory",    "compare",
        "plan",         "compare-archive", "plan-tree",    "plan-details", "usage",
        "usage-groups", "search",          "locations",    "scope",        "impact",
        "donors",       "exposure",        "layout-load",  "exclusions",   "content",
        "pair",         "single",          "quality",      "similarity",   "groups",
        "folder-rank",  "folder-diff",     "originals",    "live-path",    "validate",
        "report",       "source-order",    "check-folder", "hex", "review-originals",
        "notes",        "folder-nodes",    "unverified", "exclusion-impact", "job-progress", NULL};
    bool preview = !strcmp(op, "replacement") || !strcmp(op, "impact-results") ||
                   !strcmp(op, "impact-detach") ||
                   !strcmp(op, "impact-move") ||
                   !strcmp(op, "impact-remove") ||
                   !strcmp(op, "impact-mixed") || !strcmp(op, "impact-eligible") ||
                   !strcmp(op, "preview-mixed") || !strcmp(op, "preview-eligible");
    bool writer = !preview;
    for (size_t i = 0; reads[i]; i++)
        if (!strcmp(op, reads[i]))
            writer = false;
    bool view = !writer && !preview && strcmp(op, "impact") && strcmp(op, "validate");
    bool verify = !strcmp(op, "verify-migration") || !strcmp(op, "job-status");
    bool initial = !strcmp(op, "scan") || !strcmp(op, "scan-resume");
    /* The batch already owns the exclusive project guard. Only new inventories
     * release its gate during traversal. A refresh holds it through catalog
     * and project publication, so a finishing inventory reloads both changes. */
    bool refresh = !strcmp(op, "refresh") || !strcmp(op, "incremental");
    struct cc_scan_batch *batch = initial || refresh ? cc_active_job->scan_batch : NULL;
    int rc = batch ? cc_scan_enter(batch, file, err)
                   : writer && hold(file, !verify, err) < 0 ? -1 : 0;
    if (!rc) {
        rc = command(op, file, &p, argc - 3, argv + 3, view, err);
        if (batch)
            cc_scan_leave(batch, &p, !rc, initial);
    }
    cc_project_close(&p);
    free(file);
    return rc;
}

int cc_run(struct cc_job *job, int argc, char **argv, struct cc_error *err)
{
    if (!job || cc_active_job)
        return cc_fail(err, "Invalid nested job");
    if (job->folder_check) {
        *job->folder_check = (struct cc_folder_check){0};
    }
    cc_plan_check_clear(job->plan_check);
    cc_status_clear(job->status);
    cc_maintenance_clear(job->maintenance);
    cc_listing_clear(job->listing);
    cc_statistics_clear(job->statistics);
    cc_inspection_clear(job->inspection);
    cc_decision_reply_clear(job->decisions);
    cc_pending_clear(job->pending_list);
    cc_source_order_clear(job->source_order);
    cc_queue_clear(job->queue);
    cc_folder_page_clear(job->folders);
    cc_origin_page_clear(job->origins);
    cc_review_reply_clear(job->review_reply);
    cc_removal_clear(job->removal);
    cc_exclusion_clear(job->exclusion);
    cc_active_job = job;
    cc_stop_token = job->cancel;
    int rc = dispatch(argc, argv, err);
    if (job->maintenance) {
        enum cc_maintenance_kind kind = job->maintenance->kind;
        /* Discrepancies and blocked restores still have complete review
         * evidence. Never expose a partial page or cancelled review. */
        bool report = kind == CC_MAINT_RESTORE ||
                      (rc == 2 && (kind == CC_MAINT_NAMES || kind == CC_MAINT_INSPECT ||
                                   kind == CC_MAINT_SAVED));
        if (cc_cancelled && !cc_maintenance_published(kind)) {
            if (kind == CC_MAINT_COMPARE) {
                cc_usage_index_free(job->usage_index);
                job->usage_index = NULL;
            }
            cc_maintenance_clear(job->maintenance);
            rc = cc_fail(err, "Archive review cancelled");
        } else if (rc && !report)
            cc_maintenance_clear(job->maintenance);
    }
    if (job->status && job->status->layout && cc_cancelled)
        rc = cc_fail(err, "Reading workspace cancelled");
    if (job->status && job->status->notes && cc_cancelled)
        rc = cc_fail(err, "Reading project notes cancelled");
    if (job->review_reply && cc_cancelled)
        rc = cc_fail(err, "Review cancelled");
    if (job->queue && cc_cancelled)
        rc = cc_fail(err, "Queue inspection cancelled");
    if (rc)
        cc_queue_clear(job->queue);
    if (job->plan_check && cc_cancelled) {
        cc_plan_check_clear(job->plan_check);
        rc = cc_fail(err, "Plan check cancelled");
    }
    if (rc) {
        cc_status_clear(job->status);
        cc_listing_clear(job->listing);
        cc_statistics_clear(job->statistics);
        cc_inspection_clear(job->inspection);
        cc_decision_reply_clear(job->decisions);
        cc_pending_clear(job->pending_list);
        cc_source_order_clear(job->source_order);
        cc_folder_page_clear(job->folders);
        cc_origin_page_clear(job->origins);
        if (job->review_reply &&
            (cc_cancelled || (job->review_reply->kind != CC_REVIEW_CONFLICTS &&
              !(job->review_reply->kind == CC_REVIEW_PREFLIGHT && job->review_reply->preflight.conflicts))))
            cc_review_reply_clear(job->review_reply);
        cc_removal_clear(job->removal);
        cc_exclusion_clear(job->exclusion);
    }
    for (size_t i = 0; i < locks.len; ++i)
        close(locks.fds[i]);
    free(locks.fds);
    locks = (struct lock_set){0};
    cc_active_job = NULL;
    cc_stop_token = NULL;
    return rc;
}
