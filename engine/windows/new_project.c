/* A draft only references catalogs explicitly supplied on the command
 * line. It neither follows recorded bindings nor opens source files. */
#include "reader.h"
#include "../project/portable.h"
#include <errno.h>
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

static int attach_catalog(struct cc_project *p, const char *file, const char *token,
                          struct cc_error *err)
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
    for (size_t i = 0; i + 1 < p->count; ++i)
        if (!strcmp(p->sources[i].uuid, s->info->uuid))
            return cc_fail(err, "Choose only one publication per source UUID");
    if (cc_catalog_verify(s->catalog, err))
        return -1;
#ifdef _WIN32
    s->file = cc_windows_link(s->catalog);
#else
    s->file = realpath(file, NULL);
#endif
    s->uuid = strdup(s->info->uuid);
    s->token = strdup(token);
    s->label = strdup(s->info->label);
    s->binding = strdup("");
    if (!s->file || !s->uuid || !s->token || !s->label || !s->binding)
        return cc_fail(err, "Cannot record the selected catalog");
    return 0;
}

int cc_new_draft(bool preview, int n, char **args, struct cc_error *err)
{
    if (n < 2 || !*args[1] || (n - 2) % 3)
        return cc_fail(err, "Supply the new project file, title and complete attachment groups");
    struct cc_project p = {.name = strdup(args[1]), .notes = strdup(""), .layout = strdup("")};
    struct cc_batch batch = {.preview = preview, .limit = 20};
    char **pairs = calloc((size_t)n, sizeof(*pairs));
    int count = 0, rc = 0;
    if (!p.name || !p.notes || !p.layout || !pairs || cc_uuid(p.revision, err))
        rc = cc_fail(err, "Cannot prepare the draft");
    for (int i = 2; !rc && i < n; i += 3) {
        if (!strcmp(args[i], "--catalog")) {
            rc = attach_catalog(&p, args[i + 1], args[i + 2], err);
        } else if (p.count && !strcmp(args[i], "--place")) {
            if (cc_reader_path(args[i + 1], err) || cc_reader_path(args[i + 2], err)) {
                rc = -1;
                break;
            }
            pairs[count++] = p.sources[p.count - 1].uuid;
            pairs[count++] = args[i + 1];
            pairs[count++] = args[i + 2];
        } else {
            rc = cc_fail(err, "Attach a catalog before selecting placements");
        }
    }
    if (!rc && count)
        rc = cc_plan_mixed(&p, &batch, count, pairs, err);
    if (!rc && preview) {
        printf("draft\t%zu\t%zu\t%llu\t%zu\n", p.count, p.n,
               (unsigned long long)p.planned_bytes, p.duplicates);
        for (size_t i = 0; i < batch.shown; ++i) {
            struct cc_plan_notice *item = batch.notices + i;
            fputs("covered\t", stdout);
            cc_reader_escape(item->requested);
            putchar('\t');
            cc_reader_escape(item->existing);
            putchar('\n');
        }
    }
    if (!rc) {
#ifdef _WIN32
        rc = cc_windows_save_draft(&p, args[0], preview, err);
#else
        rc = save_draft(&p, args[0], preview, err);
#endif
    }
    cc_batch_clear(&batch);
    cc_project_release(&p);
    free(pairs);
    return rc;
}
