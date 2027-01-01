/* Exercise the same unprivileged kernel policy used by the Linux helper.
 * Every potentially writable name belongs to this test's temporary tree. */
#include "../engine/media/sandbox.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define check(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "media_sandbox.c:%d: %s (%d)\n", __LINE__, #expr, errno);             \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

static void exercise(bool manual)
{
    struct cc_error err = {0};
    struct cc_source source = {.online = true, .binding = "source", .file = "catalog"};
    struct cc_project project = {.count = 1, .sources = &source};
    int extra = open("outside", O_RDWR);
    check(extra >= 3 && !cc_media_descriptors(false));
    check(fcntl(extra, F_GETFD) < 0 && errno == EBADF);
    int level = cc_media_sandbox(manual ? NULL : "source/image", manual ? &project : NULL, &err);
    if (level < 0)
        fprintf(stderr, "%s\n", err.message);
    check(level >= 0);
    int fd = open("source/image", O_RDONLY);
    char byte;
    check(fd >= 0 && read(fd, &byte, 1) == 1 && byte == 'x' && !close(fd));
    check(open("source/image", O_RDONLY | O_TRUNC) < 0 && errno == EPERM);
    check(open("source/image", O_WRONLY) < 0 && errno == EPERM);
    check(openat(AT_FDCWD, "new", O_CREAT | O_RDWR, 0600) < 0 && errno == EPERM);
    check(unlink("source/image") < 0 && errno == EPERM);
    check(rename("source/image", "moved") < 0 && errno == EPERM);
    check(socket(AF_UNIX, SOCK_STREAM, 0) < 0 && errno == EPERM);
    check(socket(AF_INET, SOCK_DGRAM, 0) < 0 && errno == EPERM);
    if (level)
        check(open("outside", O_RDONLY) < 0 && errno == EACCES);
    if (manual) {
        fd = cc_guard("catalog", false, &err);
        check(fd >= 0 && !close(fd));
        FILE *scratch = cc_scratch_file();
        struct stat st;
        check(scratch && !fstat(fileno(scratch), &st) && !st.st_nlink);
        check(fputs("data", scratch) >= 0 && !fclose(scratch));
    }
    printf("Linux %s restrictions passed (%s)\n", manual ? "review" : "preview",
           level ? "seccomp + Landlock" : "seccomp");
}

int main(void)
{
    char work[] = "/tmp/ccurate-media-XXXXXX";
    check(mkdtemp(work) && !chdir(work) && !mkdir("source", 0700));
    int fd = open("source/image", O_CREAT | O_WRONLY, 0600);
    check(fd >= 0 && write(fd, "x", 1) == 1 && !close(fd));
    fd = open("outside", O_CREAT | O_WRONLY, 0600);
    check(fd >= 0 && !close(fd));
    for (int i = 0; i < 2; ++i) {
        pid_t child = fork();
        check(child >= 0);
        if (!child) {
            exercise(i != 0);
            return 0;
        }
        int status;
        check(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    check(!unlink("source/image") && !unlink("outside") && !rmdir("source") && !rmdir(work));
    return 0;
}
