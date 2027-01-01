#include "ccurate/binding.h"
#include "mounts.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A filesystem UUID is optional and not unique to a physical device.
 * Discovery needs a second independent observation for the selected folder.
 * Never search an unbound catalog, an uncertain timestamp, or a stale scan. */
static bool eligible(const struct cc_source *s)
{
    return s->info && *s->binding && !s->saved_binding && !s->online && *s->volume &&
           s->root_birth_ns > 0 && s->root_birth_ns % 1000000000 &&
           !strcmp(s->token, s->info->token) && s->connection != CC_INACCESSIBLE &&
           s->connection != CC_AMBIGUOUS && cc_valid_path(s->binding + 1);
}

static bool overlaps(const struct cc_project *p, const char *path)
{
    if (!p->location || cc_under(path, p->location))
        return true;
    for (size_t i = 0; i < p->count; i++)
        if (cc_under(path, p->sources[i].file))
            return true;
    return false;
}

struct match {
    char *path;
    bool ambiguous;
};

/* A selected root can be several components below the former mount. Try
 * only complete suffixes of its recorded path. No directory enumeration,
 * file reads, external commands or device nodes are needed. */
static int consider(struct match *match, const struct cc_source *s, const char *mount,
                    const struct cc_root_hint *root, int (*observe)(int, struct cc_root_hint *))
{
    if (match->ambiguous || strcmp(s->volume, root->volume))
        return 0;
    const char *suffix = "";
    for (;;) {
        char *path = cc_join(mount, suffix);
        if (!path)
            return -1;
        struct cc_root_hint hint = *root;
        if (*suffix) {
            /* Reject symlinks, including those in intermediate components. */
            char *resolved = realpath(path, NULL);
            if (!resolved && errno == ENOMEM) {
                free(path);
                return -1;
            }
            int fd = resolved && !strcmp(path, resolved)
                         ? open(path, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC)
                         : -1;
            free(resolved);
            if (fd < 0 || observe(fd, &hint))
                hint.birth_ns = 0;
            if (fd >= 0)
                close(fd);
        }
        if (hint.birth_ns == s->root_birth_ns && !strcmp(s->volume, hint.volume) &&
            strcmp(path, s->binding)) {
            if (!match->path) {
                match->path = path;
                path = NULL;
            } else if (strcmp(match->path, path)) {
                match->ambiguous = true;
            }
        }
        free(path);
        if (match->ambiguous || cc_cancelled)
            return 0;
        suffix = strchr(*suffix ? suffix : s->binding + 1, '/');
        if (!suffix)
            return 0;
        ++suffix;
    }
}

/* /proc/self/mounts octal-escapes space, tab, newline and backslash. */
static int decode_mount(char *path)
{
    char *out = path;
    for (const char *in = path; *in; ++in) {
        if (*in != '\\') {
            *out++ = *in;
            continue;
        }
        if (!strncmp(in, "\\040", 4))
            *out++ = ' ';
        else if (!strncmp(in, "\\011", 4))
            *out++ = '\t';
        else if (!strncmp(in, "\\012", 4))
            *out++ = '\n';
        else if (!strncmp(in, "\\134", 4))
            *out++ = '\\';
        else
            return -1;
        in += 3;
    }
    *out = 0;
    return 0;
}

void cc_resolve_mounts(struct cc_project *p, FILE *mounts,
                       int (*observe)(int, struct cc_root_hint *))
{
    struct match *matches = calloc(p->count, sizeof(*matches));
    if (!matches)
        return;
    char *row = NULL;
    size_t capacity = 0;
    while (!cc_cancelled && getline(&row, &capacity, mounts) >= 0) {
        char *state = NULL;
        char *device = strtok_r(row, " ", &state);
        char *path = strtok_r(NULL, " ", &state);
        /* Skip virtual filesystems, unmounted devices, remote shares and
         * automounts. These still support an explicit Locate source. */
        if (!device || !path || strncmp(device, "/dev/", 5) || *path != '/' ||
            !strcmp(path, "/") || decode_mount(path))
            continue;
        int fd = open(path, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0)
            continue;
        struct cc_root_hint hint;
        int result = observe(fd, &hint);
        close(fd);
        if (result || !*hint.volume)
            continue;
        for (size_t i = 0; i < p->count; i++)
            if (eligible(&p->sources[i]) &&
                consider(&matches[i], &p->sources[i], path, &hint, observe))
                goto done;
    }
    if (!feof(mounts) || ferror(mounts) || cc_cancelled)
        goto done;
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        struct match *m = &matches[i];
        if (!m->path)
            continue;
        if (m->ambiguous || overlaps(p, m->path)) {
            s->connection = CC_AMBIGUOUS;
            s->volume_conflict = false;
            continue;
        }
        int fd = open(m->path, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0)
            continue;
        struct cc_root_hint live;
        if (!observe(fd, &live) && !strcmp(s->volume, live.volume) &&
            s->root_birth_ns == live.birth_ns) {
            s->saved_binding = s->binding;
            s->binding = m->path;
            m->path = NULL;
            s->online = true;
            s->volume_conflict = false;
            s->observed = live;
            s->connection = CC_RECONNECTED;
        }
        close(fd);
    }
done:
    for (size_t i = 0; i < p->count; i++)
        free(matches[i].path);
    free(matches);
    free(row);
}

void cc_discover_roots(struct cc_project *p)
{
#ifdef __linux__
    for (size_t i = 0; i < p->count; i++) {
        if (!eligible(&p->sources[i]))
            continue;
        FILE *mounts = fopen("/proc/self/mounts", "re");
        if (mounts) {
            cc_resolve_mounts(p, mounts, cc_root_observe);
            fclose(mounts);
        }
        break;
    }
#endif
    /* Two catalogs resolving to the same live directory need an explicit
     * choice. A conflicting, absent volume at the same slot is not live. */
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (!s->online)
            continue;
        for (size_t j = 0; j < i; j++) {
            struct cc_source *prior = &p->sources[j];
            if ((prior->online || prior->connection == CC_AMBIGUOUS) &&
                !strcmp(prior->binding, s->binding)) {
                prior->online = s->online = false;
                prior->connection = s->connection = CC_AMBIGUOUS;
            }
        }
    }
}
