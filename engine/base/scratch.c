#include "ccurate/scratch.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef __linux__
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

static _Thread_local int private_scratch;

void cc_scratch_private(void)
{
    private_scratch = 1;
}
#endif

FILE *cc_scratch_file(void)
{
#ifdef __linux__
    if (private_scratch) {
        char path[96];
        snprintf(path, sizeof(path), CC_PRIVATE_DIRECTORY, (unsigned long)geteuid());
        int fd = open(path, O_TMPFILE | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_EXCL, 0600);
        if (fd < 0 && (errno == EOPNOTSUPP || errno == EACCES || errno == EINVAL))
            fd = memfd_create("ccurate-review", MFD_CLOEXEC);
        if (fd < 0)
            return NULL;
        FILE *file = fdopen(fd, "w+b");
        if (!file)
            close(fd);
        return file;
    }
#endif
    return tmpfile();
}

#ifdef __linux__
#ifndef CC_SCRATCH_THRESHOLD
#define CC_SCRATCH_THRESHOLD (16u * 1024u * 1024u)
#endif

/* Temporary files have no public name. Reserve the extension before mapping
 * so a full scratch filesystem produces a normal failure, not a SIGBUS.
 * Growing an existing mapping reuses the same pages without copying. */
static void *spill(struct cc_scratch *s, size_t bytes)
{
    if (bytes > INT64_MAX)
        return NULL;
    FILE *f = s->file ? s->file : cc_scratch_file();
    if (!f)
        return NULL;
    int fd = fileno(f);
    size_t start = s->file ? s->bytes : 0;
    void *base = MAP_FAILED;
    int failure = posix_fallocate(fd, (off_t)start, (off_t)(bytes - start));
    if (!failure)
        base = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (base == MAP_FAILED) {
        if (!failure)
            failure = errno;
        if (!s->file)
            fclose(f);
        errno = failure;
        return NULL;
    }
    if (s->file)
        munmap(s->data, s->bytes);
    else if (s->data) {
        memcpy(base, s->data, s->bytes);
        free(s->data);
    }
    *s = (struct cc_scratch){base, bytes, f};
    return base;
}
#endif

void *cc_scratch_grow(struct cc_scratch *s, size_t count, size_t unit)
{
    if (!unit || !count || count > SIZE_MAX / unit) {
        errno = EINVAL;
        return NULL;
    }
    size_t bytes = count * unit;
    if (bytes <= s->bytes)
        return s->data;
#ifdef __linux__
    if (bytes >= CC_SCRATCH_THRESHOLD)
        return spill(s, bytes);
#endif
    void *base = realloc(s->data, bytes);
    if (base)
        *s = (struct cc_scratch){base, bytes, NULL};
    return base;
}

void *cc_scratch_table(struct cc_scratch *s, size_t count, size_t unit)
{
    if (s->data)
        return NULL;
    void *base = cc_scratch_grow(s, count, unit);
    /* Fresh file extents read as zero without dirtying every page. */
    if (base && !s->file)
        memset(base, 0, s->bytes);
    return base;
}

void cc_scratch_clear(struct cc_scratch *s)
{
#ifdef __linux__
    if (s->file) {
        munmap(s->data, s->bytes);
        fclose(s->file);
    } else
#endif
        free(s->data);
    *s = (struct cc_scratch){0};
}
