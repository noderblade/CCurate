#include "ccurate/binding.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <unistd.h>

static struct cc_root_hint saved_root(const struct cc_source *s)
{
    struct cc_root_hint hint = {.birth_ns = s->root_birth_ns};
    memcpy(hint.volume, s->volume, sizeof(hint.volume));
    return hint;
}

const char *cc_connection_name(enum cc_connection state)
{
    static const char *const names[] = {
        [CC_DISCONNECTED] = "disconnected", [CC_AVAILABLE] = "available",
        [CC_UNCERTAIN] = "uncertain",       [CC_MISSING_ROOT] = "missing",
        [CC_INACCESSIBLE] = "inaccessible", [CC_OFFLINE] = "offline",
        [CC_CONFLICT] = "conflict",         [CC_AMBIGUOUS] = "ambiguous",
        [CC_RECONNECTED] = "reconnected"
    };
    return names[state];
}

void cc_check_binding(struct cc_source *s)
{
    s->online = false;
    s->binding_error = 0;
    s->volume_conflict = false;
    memset(&s->observed, 0, sizeof(s->observed));
    s->connection = CC_DISCONNECTED;
    if (!*s->binding)
        return;
    int fd = open(s->binding, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        s->binding_error = errno;
        switch (errno) {
        case ENOENT:
        case ENOTDIR:
            s->connection = CC_MISSING_ROOT;
            break;
        case EIO:
        case ENODEV:
        case ENXIO:
        case ESTALE:
        case ENOTCONN:
        case ETIMEDOUT:
            s->connection = CC_OFFLINE;
            break;
        default:
            s->connection = CC_INACCESSIBLE;
        }
        return;
    }
    struct cc_root_hint saved = saved_root(s);
    s->connection = CC_INACCESSIBLE;
    if (!cc_root_observe(fd, &s->observed)) {
        enum cc_root_state evidence = cc_root_compare(&saved, &s->observed);
        s->volume_conflict = evidence == CC_ROOT_CONFLICT;
        /* Unknown roots remain eligible for explicitly bound shares. The
         * catalog and copy guards require independent content evidence. */
        s->online = !s->volume_conflict;
        s->connection = s->volume_conflict        ? CC_CONFLICT
                        : evidence == CC_ROOT_MATCH ? CC_AVAILABLE
                                                    : CC_UNCERTAIN;
    } else {
        s->binding_error = errno;
    }
    close(fd);
}

/* Review never establishes trust. The token links the original selection to
 * the same observed directory even if the mount changes between UI actions. */
int cc_binding_review(const struct cc_source *s, const char *path, const char *token,
                      struct cc_error *err)
{
    struct cc_root_hint saved = saved_root(s), live;
    struct stat st;
    int fd = open(path, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return cc_fail(err, "Cannot open the selected folder. Check the mount and permissions");
    int bad = cc_root_observe(fd, &live) || fstat(fd, &st);
    close(fd);
    if (bad)
        return cc_fail(err, "Cannot read the selected root");
    struct {
        char uuid[37], publication[37];
        uint8_t path[32];
        struct cc_root_hint saved, live;
        uint64_t device, file;
    } review;
    memset(&review, 0, sizeof(review));
    memcpy(review.uuid, s->uuid, 37);
    memcpy(review.publication, s->token, 37);
    review.saved = saved;
    review.live = live;
    review.device = st.st_dev;
    review.file = st.st_ino;
    uint8_t bytes[32];
    char digest[65];
    if (cc_sha256(path, strlen(path), review.path) || cc_sha256(&review, sizeof(review), bytes))
        return cc_fail(err, "Cannot check the selected folder");
    cc_hex(bytes, sizeof(bytes), digest);
    if (token) {
        if (strcmp(digest, token))
            return cc_fail(err, "The selected root changed. Locate the source again");
        return 0;
    }
    enum cc_root_state evidence = cc_root_compare(&saved, &live);
    if (cc_active_job && cc_active_job->binding_report) {
        struct cc_binding_report *out = cc_active_job->binding_report;
        *out = (struct cc_binding_report){.saved = saved, .live = live, .evidence = evidence};
        memcpy(out->token, digest, sizeof(out->token));
        return 0;
    }
    fprintf(cc_output(), "binding\t%s\t%s\t%s\t%s\t%" PRId64 "\t%" PRId64 "\n", digest,
            evidence == CC_ROOT_CONFLICT ? "conflict"
            : evidence == CC_ROOT_MATCH  ? "matched"
                                         : "uncertain",
            saved.volume, live.volume, saved.birth_ns, live.birth_ns);
    return 0;
}

void cc_remember_root(struct cc_source *s, const struct cc_root_hint *hint)
{
    memcpy(s->volume, hint->volume, sizeof(s->volume));
    s->root_birth_ns = hint->birth_ns;
}

int cc_check_bound_folder(const struct cc_source *s, const char *folder,
                          struct cc_folder_check *result, struct cc_error *err)
{
    if (!s->catalog || !s->online)
        return cc_fail(err, "Locate the catalog and reconnect the original source");
    struct cc_root_hint expected = saved_root(s);
    int rc = cc_check_folder(s->catalog, s->binding, folder, &expected, result, err);
    if (!rc && strcmp(s->token, s->info->token))
        result->trusted = false;
    return rc;
}

int cc_refresh_bound(struct cc_source *s, const char *folder, bool force, bool confirmed,
                     struct cc_error *err)
{
    if (folder && confirmed)
        return cc_fail(err, "Only a full refresh can confirm a changed source");
    if (s->volume_conflict && !confirmed)
        return cc_fail(
            err, "Different volume or root at %s. Verify the source before confirming replacement",
            s->binding);
    if (!s->online && !s->volume_conflict)
        return cc_fail(err, "Mount the source and confirm its binding");
    /* A shared catalog can have been rescanned on another physical source
     * at the very same path. The mount hints belong to our saved token. */
    bool stale = strcmp(s->token, s->info->token) != 0;
    if (folder && stale)
        return cc_fail(err,
                       "Catalog changed. Refresh the entire source before updating one folder");
    struct cc_root_hint expected = confirmed ? s->observed : saved_root(s);
    struct cc_root_hint actual;
    if (folder)
        return cc_scan_folder(s->file, s->catalog, s->binding, folder, force, &expected, &actual,
                              err);
    if (cc_scan_guarded(s->file, s->binding, NULL, NULL, NULL, 0, force || stale, confirmed,
                        &expected, &actual, err))
        return -1;
    if (!confirmed && !*actual.volume)
        memcpy(actual.volume, s->volume, sizeof(s->volume));
    if (!confirmed && !actual.birth_ns)
        actual.birth_ns = s->root_birth_ns;
    free(s->saved_binding);
    s->saved_binding = NULL;
    cc_remember_root(s, &actual);
    return 0;
}

int cc_correct_bound(const struct cc_source *s, const char *const *paths, size_t n,
                     char published[37], struct cc_error *err)
{
    if (published) {
        *published = 0;
    }
    if (strcmp(s->token, s->info->token)) {
        cc_progress("Catalog changed. Refresh the entire source before correcting donor paths "
                    "for %s\n",
                    s->binding);
        return 0;
    }
    struct cc_root_hint expected = saved_root(s);
    return cc_correct_open(s->file, s->catalog, s->binding, paths, n, &expected,
                           s->pinned_root_plus_one - 1, published, err);
}
