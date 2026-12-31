#include "ccurate/volume.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif

#define check(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr);                             \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

static void invalid(const char *root)
{
    char out[64] = "stale";
    check(cc_volume_uuid(root, out) == -1);
    check(!*out);
}

static int probe(const char *root, char out[64])
{
    strcpy(out, "stale");
    int rc = cc_volume_uuid(root, out);
    if (rc == 1) {
        check(!*out);
    } else {
        check(rc == 0 && strlen(out) == 36);
        check(strcmp(out, "00000000-0000-0000-0000-000000000000"));
        for (int i = 0; i < 36; ++i) {
            if (i == 8 || i == 13 || i == 18 || i == 23)
                check(out[i] == '-');
            else
                check(strchr("0123456789abcdef", out[i]));
        }
    }
    int fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    check(fd >= 0);
    char by_fd[64] = "stale";
    check(cc_volume_uuid_fd(fd, NULL) == -1);
    check(cc_volume_uuid_fd(fd, by_fd) == rc && !strcmp(out, by_fd));
#if defined(__linux__) && defined(FS_IOC_GETFSUUID)
    /* Compare against the actual bytes when the host exposes them. */
    struct fsuuid2 value = {0};
    if (!ioctl(fd, FS_IOC_GETFSUUID, &value)) {
        if (value.len != 16 || !memcmp(value.uuid, (const unsigned char[16]){0}, 16)) {
            check(rc == 1);
        } else {
            check(rc == 0);
            const char *p = out;
            for (int i = 0; i < 16; ++i) {
                if (*p == '-')
                    ++p;
                unsigned int byte;
                check(sscanf(p, "%2x", &byte) == 1 && byte == value.uuid[i]);
                p += 2;
            }
        }
    }
#endif
    check(!close(fd));
    strcpy(by_fd, "stale");
    check(cc_volume_uuid_fd(fd, by_fd) == -1 && !*by_fd);
    return rc;
}

int main(void)
{
    char path[] = "/tmp/ccurate-volume-XXXXXX";
    check(mkdtemp(path) && !chdir(path));
    check(!mkdir("nested", 0700));
    FILE *f = fopen("file", "w");
    char invalid_fd[64] = "stale";
    check(f && cc_volume_uuid_fd(fileno(f), invalid_fd) == -1 && !*invalid_fd);
    check(!fclose(f));
    invalid(NULL);
    invalid("");
    invalid("file");
    invalid("missing");
    check(cc_volume_uuid(".", NULL) == -1);
#if defined(__linux__) || defined(__APPLE__)
    check(!symlink("nested", "link"));
    invalid("link");
    check(!unlink("link"));
#endif
    char root[64], nested[64];
    int rc = probe(".", root);
    check(probe("nested", nested) == rc && !strcmp(root, nested));
    int held = open("nested", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    check(held >= 0 && !rename("nested", "renamed"));
    check(cc_volume_uuid_fd(held, nested) == rc && !strcmp(root, nested));
    check(!close(held));
    check(probe("renamed", nested) == rc && !strcmp(root, nested));
    check(!rmdir("renamed") && !unlink("file"));
    check(!chdir("/") && !rmdir(path));
    puts("Volume probe tests passed");
    return 0;
}
