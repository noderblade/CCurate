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

int cc_refresh_bound(struct cc_source *s, bool force, bool confirmed, struct cc_error *err)
{
    if (s->volume_conflict && !confirmed)
        return cc_fail(
            err, "Different volume or root at %s. Verify the source before confirming replacement",
            s->binding);
    if (!s->online && !s->volume_conflict)
        return cc_fail(err, "Mount the source and confirm its binding");
    struct cc_root_hint expected = confirmed ? s->observed : saved_root(s);
    struct cc_root_hint actual;
    if (cc_scan_guarded(s->file, s->binding, NULL, NULL, NULL, 0, force, confirmed, &expected,
                        &actual, err))
        return -1;
    if (!confirmed && !*actual.volume)
        memcpy(actual.volume, s->volume, sizeof(s->volume));
    if (!confirmed && !actual.birth_ns)
        actual.birth_ns = s->root_birth_ns;
    cc_remember_root(s, &actual);
    return 0;
}

int cc_correct_bound(const struct cc_source *s, const char *const *paths, size_t n,
                     struct cc_error *err)
{
    struct cc_root_hint expected = saved_root(s);
    return cc_correct_guarded(s->file, s->binding, paths, n, &expected, s->pinned_root_plus_one - 1,
                              err);
}
