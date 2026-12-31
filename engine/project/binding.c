#include "ccurate/binding.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static struct cc_root_hint saved_root(const struct cc_source *s)
{
    struct cc_root_hint hint = {.birth_ns = s->root_birth_ns};
    memcpy(hint.volume, s->volume, sizeof(hint.volume));
    return hint;
}

void cc_check_binding(struct cc_source *s)
{
    s->online = false;
    s->volume_conflict = false;
    memset(&s->observed, 0, sizeof(s->observed));
    if (!*s->binding)
        return;
    int fd = open(s->binding, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return;
    struct cc_root_hint saved = saved_root(s);
    if (!cc_root_observe(fd, &s->observed)) {
        s->volume_conflict = cc_root_compare(&saved, &s->observed) == CC_ROOT_CONFLICT;
        s->online = !s->volume_conflict;
    }
    close(fd);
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
