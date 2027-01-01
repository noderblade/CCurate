#include "approval.h"
#include "portable.h"
#include "job.h"
#include "ccurate/binding.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __linux__
#include <fcntl.h>
#include <sys/mman.h>
#endif

static int open_sources(struct cc_project *p, bool browse, struct cc_error *err)
{
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        if (access(s->file, F_OK)) {
            p->missing = true;
            continue;
        }
        if (browse ? cc_catalog_browse(s->file, &s->catalog, err)
                   : cc_catalog_open(s->file, &s->catalog, err))
            return -1;
        s->info = cc_catalog_info(s->catalog);
        if (strcmp(s->uuid, s->info->uuid))
            return cc_fail(err, "Unexpected source at %s", s->file);
        if (strcmp(s->token, s->info->token))
            p->stale = true;
        cc_check_binding(s);
    }
    cc_discover_roots(p);
    if (p->missing)
        p->approved = false;
    if (cc_reconcile_approval(p, err))
        return -1;
    return cc_project_snapshot(p, p->revision, p->count, p->snapshot, err);
}

int cc_open_sources(struct cc_project *p, struct cc_error *err)
{
    return open_sources(p, false, err);
}

int cc_browse_sources(struct cc_project *p, struct cc_error *err)
{
    return open_sources(p, true, err);
}

int cc_project_snapshot(const struct cc_project *p, const char revision[37], size_t count,
                        char snapshot[65], struct cc_error *err)
{
    /* Bind review to this revision, publication set and observed mounts.
     * Layout edits alone keep the revision. Hints stay local to this job. */
    const size_t stride = 38 + sizeof(struct cc_root_hint);
    if (count > p->count || count > (SIZE_MAX - 37) / stride)
        return cc_fail(err, "Too many sources");
    size_t length = 37 + count * stride;
    char *tokens = calloc(1, length);
    if (!tokens)
        return cc_fail(err, "Cannot verify project snapshot");
    memcpy(tokens, revision, 37);
    for (size_t i = 0; i < count; i++) {
        const struct cc_source *s = &p->sources[i];
        if (!s->info)
            continue;
        char *slot = tokens + 37 + i * stride;
        memcpy(slot, s->info->token, 37);
        memcpy(slot + 37, &s->observed, sizeof(s->observed));
        slot[stride - 1] = (char)s->connection;
    }
    uint8_t digest[32];
    int rc = cc_sha256(tokens, length, digest);
    free(tokens);
    if (rc)
        return cc_fail(err, "Cannot verify project snapshot");
    cc_hex(digest, 32, snapshot);
    return 0;
}

int cc_plan_replace(struct cc_project *p, const char *dest, const char *target, const char *token,
                    struct cc_replacement *review, struct cc_error *err)
{
    return cc_checked_replacement(p, dest, target, token, review, cc_unrecorded, err);
}

struct publication {
    struct cc_project *project;
    const char *file;
    struct cc_local_job local;
    bool correction_failed;
};

static void save_checkpoint(const struct cc_checkpoint *counts, void *ctx)
{
    struct publication *pub = ctx;
    cc_save_checkpoint(&pub->local, counts);
}

static int bind_target(const char *uuid, void *context, struct cc_error *err)
{
    struct publication *pub = context;
    struct cc_project *p = pub->project;
    if (*p->archive)
        return strcmp(uuid, p->archive) ? cc_fail(err, "Unexpected archive identity") : 0;
    memcpy(p->archive, uuid, 37);
    if (cc_uuid(p->revision, err))
        return -1;
    return cc_project_store(pub->file, p, false, err);
}

/* Update the binding only for the exact publication produced by this job.
 * Frozen donor facts keep their original tokens and metadata. */
static int corrected_source(struct cc_source *s, const char *published, struct cc_error *err)
{
    struct cc_catalog *catalog;
    if (cc_catalog_open(s->file, &catalog, err)) {
        return -1;
    }
    const struct cc_info *info = cc_catalog_info(catalog);
    if (strcmp(info->uuid, s->uuid) || strcmp(info->token, published)) {
        cc_catalog_close(catalog);
        return cc_fail(err, "Catalog replaced during donor correction. Review the source");
    }
    cc_catalog_close(s->catalog);
    s->catalog = catalog;
    s->info = info;
    memcpy(s->token, published, 37);
    return 0;
}

/* The execution borrows its paths and metadata from the approved project
 * facts, never from a live catalog mapping. Updating that mapping therefore
 * leaves later placements and the original archive evidence intact. */
static int correct_donor(const struct cc_origin *o, void *context, struct cc_error *err)
{
    struct publication *pub = context;
    struct cc_project *p = pub->project;
    int id = cc_source_id(p, o->uuid);
    struct cc_error problem = {0};
    const char *path = o->entry.path;
    char published[37];
    if (id < 0 || !p->sources[id].online) {
        pub->correction_failed = true;
        return cc_fail(err, "Cannot identify changed source %s", o->uuid);
    }
    struct cc_source *s = &p->sources[id];
    if (cc_correct_bound(s, &path, 1, published, &problem) ||
        (*published && corrected_source(s, published, &problem))) {
        pub->correction_failed = true;
        return cc_fail(err, "Review source %s before resuming: %s", s->uuid, problem.message);
    }
    /* A disconnected or uncertain root is not a new inventory. A verified
     * publication invalidates pending reviews via its token alone. */
    if (*published &&
        (cc_decision_prune(p, &problem) || cc_project_store(pub->file, p, false, &problem))) {
        pub->correction_failed = true;
        return cc_fail(err, "Review corrected catalogs before resuming. %s", problem.message);
    }
    return 0;
}

/* One origin span for the complete batch. A plan with millions of placements
 * should not need millions of individual allocations just to stage inputs. */
/* Origins are a temporary expanded view of compact approved facts. Keep
 * very large views reclaimable through an unlinked file, without changing
 * the addresses borrowed by ledger operations. Reserve disk space before
 * mapping it. Sparse mappings could SIGBUS on a full scratch volume. */
struct origin_store {
    struct cc_origin *data;
    size_t mapped;
};

static void release_origins(struct origin_store *store)
{
#ifdef __linux__
    if (store->mapped) {
        munmap(store->data, store->mapped);
        return;
    }
#endif
    free(store->data);
}

static struct cc_origin *reserve_origins(struct origin_store *store, size_t count)
{
    if (count > SIZE_MAX / sizeof(*store->data))
        return NULL;
#ifdef __linux__
    size_t bytes = count * sizeof(*store->data);
    if (bytes >= 128u * 1024u * 1024u && bytes <= INT64_MAX) {
        FILE *scratch = tmpfile();
        if (scratch) {
            int fd = fileno(scratch);
            if (!posix_fallocate(fd, 0, (off_t)bytes)) {
                void *p = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
                if (p != MAP_FAILED) {
                    store->mapped = bytes;
                    store->data = p;
                }
            }
            fclose(scratch);
            if (store->mapped)
                return store->data;
        }
    }
#endif
    store->data = calloc(count, sizeof(*store->data));
    return store->data;
}

static struct cc_placement *placements(struct cc_project *p, bool live, struct origin_store *store,
                                       struct cc_error *err)
{
    size_t count = 0;
    for (size_t i = 0; i < p->n; i++) {
        size_t slots = p->items[i].source == CC_NO_SOURCE ? 1 : p->items[i].n_facts;
        if (!slots || slots > SIZE_MAX - count) {
            cc_fail(err, "Invalid approved origin count");
            return NULL;
        }
        count += slots;
    }
    struct cc_placement *items = calloc(p->n, sizeof(*items));
    struct cc_origin *origins = reserve_origins(store, count);
    if (!items || !origins) {
        free(items);
        release_origins(store);
        cc_fail(err, "Cannot allocate approved placements");
        return NULL;
    }
    size_t first = 0;
    for (size_t i = 0; i < p->n; i++) {
        items[i].origins = origins + first;
        if (cc_materialize(p, &p->items[i], items + i, live, err)) {
            release_origins(store);
            free(items);
            return NULL;
        }
        first += items[i].count ? items[i].count : 1;
    }
    return items;
}

int cc_plan_status(struct cc_project *p, const char *target, int fd, uint64_t offset,
                   uint64_t limit, struct cc_error *err)
{
    if (!p->n || !p->approved || !*p->archive)
        return cc_fail(err, "Select a bound archive and a saved, approved plan");
    struct origin_store store = {0};
    struct cc_placement *items = placements(p, false, &store, err);
    if (!items)
        return -1;
    int rc = cc_migration_status(target, items, p->n, p->archive, fd, offset, limit,
                                 cc_output(), err);
    release_origins(&store);
    free(items);
    return rc;
}

int cc_plan_verify(struct cc_project *p, const char *target, int fd, struct cc_migration *report,
                   struct cc_error *err)
{
    if (!p->n || !p->approved || !*p->archive)
        return cc_fail(err, "Select a bound archive and a saved, approved plan");
    /* Compare the exact frozen decision. Source catalogs and donor mounts
     * may have moved or changed since the copy. Neither is required here. */
    struct origin_store store = {0};
    struct cc_placement *items = placements(p, false, &store, err);
    if (!items)
        return -1;
    int rc = cc_verify_migration(target, items, p->n, p->archive, fd, report, err);
    release_origins(&store);
    free(items);
    return rc;
}

/* Both offline review and approval capture facts on a private project.
 * Review discards its image and can therefore list several failing rows. */
int cc_plan_run(struct cc_project *p, const struct cc_target *target, struct cc_error *err)
{
    if (p->image)
        return cc_fail(err, "Cannot execute a shared query view");
    if (!p->n || p->missing)
        return cc_fail(err, "No placements or a linked catalog is missing");
    if (target && !p->approved)
        return cc_fail(err, "Review and approve the current plan first");
    if (!target)
        return cc_approve_selections(p, err);
    struct origin_store store = {0};
    struct cc_placement *items = placements(p, true, &store, err);
    if (!items)
        return -1;
    int rc = 0;
    if (target->execute) {
        struct publication pub = {.project = p, .file = target->file,
                                  .local = {.project = p, .target = target, .directory = -1}};
        rc = cc_execute_tracked(target->root, items, p->n, target->expected, target->fd, bind_target,
                                save_checkpoint, correct_donor, &pub, err);
        if (pub.local.directory >= 0) {
            close(pub.local.directory);
        }
        if (pub.correction_failed) {
            /* The new archive binding may already have published a revision.
             * Reuse its checksum when revoking approval after a failed correction. */
            struct cc_project stale = {0};
            struct cc_error problem = {0};
            rc = -1;
            int bad = cc_project_read(target->file, &stale, &problem);
            if (!bad && strcmp(stale.revision, p->revision))
                bad = cc_fail(&problem, "Project changed");
            stale.approved = false;
            if (bad || cc_uuid(stale.revision, &problem) ||
                cc_project_store(target->file, &stale, false, &problem))
                cc_fail(
                    err,
                    "Review sources and the project before retrying. Failed to revoke approval: %s",
                    *problem.message ? problem.message : "Project changed");
            cc_project_close(&stale);
        } else if (rc == 2) {
            for (size_t i = 0; i < p->n; i++) {
                if (!items[i].origins->waiting)
                    continue;
                int available = cc_any_donor(p, p->items + i, items + i, err);
                if (available < 0) {
                    rc = -1;
                    break;
                }
                if (!available) {
                    cc_fail(err, "Review changed input for %s. No approved donor remains",
                            items[i].dest);
                    break;
                }
            }
        }
    } else
        rc = cc_preflight_bound(target->root, items, p->n, target->expected, target->fd, err);
    release_origins(&store);
    free(items);
    return rc;
}
