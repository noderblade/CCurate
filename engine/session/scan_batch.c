#include "scan_batch.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The process owns the project writer lock throughout the batch. Each
 * worker holds its catalog lock separately. Only the expensive independent
 * inventory runs outside the mutex. No waiting thread owns a GTK widget. */
struct scan_path {
    const char *path, *root;
    struct scan_path *next;
};

struct previous {
    char revision[37], snapshot[65];
    size_t count;
    struct previous *next;
};

struct cc_scan_batch {
    pthread_mutex_t gate;
    int fd;
    char *file;
    char latest[37];
    struct scan_path *active;
    struct previous *prior;
};

struct cc_scan_batch *cc_scan_batch_new(void)
{
    struct cc_scan_batch *batch = calloc(1, sizeof(*batch));
    if (!batch || pthread_mutex_init(&batch->gate, NULL)) {
        free(batch);
        return NULL;
    }
    batch->fd = -1;
    return batch;
}

static void forget_prefixes(struct cc_scan_batch *batch)
{
    while (batch->prior) {
        struct previous *old = batch->prior;
        batch->prior = old->next;
        free(old);
    }
}

void cc_scan_batch_free(struct cc_scan_batch *batch)
{
    if (!batch) {
        return;
    }
    if (batch->fd >= 0) {
        close(batch->fd);
    }
    free(batch->file);
    forget_prefixes(batch);
    pthread_mutex_destroy(&batch->gate);
    free(batch);
}

int cc_scan_enter(struct cc_scan_batch *batch, const char *file, struct cc_error *err)
{
    pthread_mutex_lock(&batch->gate);
    if (!batch->file)
        batch->file = strdup(file);
    if (!batch->file || strcmp(batch->file, file)) {
        pthread_mutex_unlock(&batch->gate);
        return cc_fail(err, "The active scans belong to another project");
    }
    if (batch->fd < 0 && (batch->fd = cc_guard(file, true, err)) < 0) {
        pthread_mutex_unlock(&batch->gate);
        return -1;
    }
    return 0;
}

void cc_scan_leave(struct cc_scan_batch *batch, const struct cc_project *p, bool published,
                   bool append)
{
    if (published) {
        /* Only append-only registrations can extend an earlier review. */
        if (!append) {
            forget_prefixes(batch);
        }
        memcpy(batch->latest, p->revision, sizeof(batch->latest));
    }
    pthread_mutex_unlock(&batch->gate);
}

/* A sibling may have already appended a source before the UI received
 * its new revision. Replay the old snapshot over the original prefix to
 * ensure that every catalog and observed mount in that review still fits. */
bool cc_scan_matches(struct cc_scan_batch *batch, const struct cc_project *p, const char *expected)
{
    if (!batch || strcmp(batch->latest, p->revision))
        return false;
    for (struct previous *old = batch->prior; old; old = old->next) {
        if (!strcmp(old->snapshot, expected)) {
            char check[65];
            return !cc_project_snapshot(p, old->revision, old->count, check, NULL) &&
                   !strcmp(check, expected);
        }
    }
    return false;
}

static int remember(struct cc_scan_batch *batch, const struct cc_project *p, struct cc_error *err)
{
    if (batch->prior && !strcmp(batch->prior->snapshot, p->snapshot))
        return 0;
    struct previous *before = malloc(sizeof(*before));
    if (!before)
        return cc_fail(err, "Cannot reserve another source scan");
    before->next = batch->prior;
    before->count = p->count;
    memcpy(before->revision, p->revision, sizeof(before->revision));
    memcpy(before->snapshot, p->snapshot, sizeof(before->snapshot));
    batch->prior = before;
    return 0;
}

static bool same_id(const char *a, const char *b)
{
    const char *leaf = strrchr(a, '/') + 1;
    return strlen(leaf) == 40 && !strcmp(leaf + 36, ".cci") &&
           !strcmp(leaf, strrchr(b, '/') + 1);
}

int cc_new_source(struct cc_project *p, const char *path, const char *root, int n, char **args,
                  bool resume, struct cc_root_hint *observed, struct cc_error *err)
{
    struct cc_scan_batch *batch = cc_active_job->scan_batch;
    struct scan_path own = {.path = path, .root = root};
    if (batch) {
        for (const struct scan_path *s = batch->active; s; s = s->next) {
            if (cc_under(root, s->path) || cc_under(s->root, path))
                return cc_fail(err, "Keep catalogs outside all running source scans");
            if (!strcmp(root, s->root) || !strcmp(path, s->path) || same_id(path, s->path))
                return cc_fail(err, "The folder or catalog is already being scanned");
        }
        own.next = batch->active;
        batch->active = &own;
        cc_project_close(p);
        pthread_mutex_unlock(&batch->gate);
    }
    int rc = cc_scan_initial(path, root, args[2], args[3], (const char *const *)(args + 4),
                             n - 4, resume, observed, err);
    if (!batch)
        return rc;
    pthread_mutex_lock(&batch->gate);
    struct scan_path **link = &batch->active;
    while (*link != &own)
        link = &(*link)->next;
    *link = own.next;
    if (rc)
        return rc;
    /* Reload under the same exclusive writer lock. The old project could
     * lose another scan's successful registration if it were stored now. */
    if (cc_project_read(batch->file, p, err) || cc_open_sources(p, err) ||
        (p->stale && cc_decision_prune(p, err)) || remember(batch, p, err))
        return -1;
    return 0;
}
