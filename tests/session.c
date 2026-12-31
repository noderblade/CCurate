/* Exercise the desktop's in-process review fence across separate jobs. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ccurate/base.h"
#include <dirent.h>
#include <ftw.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static struct cc_error error;
static struct cc_review review = {.fd = -1};
static struct cc_job job = {.target = &review};
static char *output;

#define check(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "Session test line %d failed (%s) %s\n", __LINE__, #expr,              \
                    error.message);                                                                \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static int invoke(int argc, char **argv)
{
    size_t size = 0;
    free(output);
    output = NULL;
    error.message[0] = 0;
    job.output = open_memstream(&output, &size);
    check(job.output);
    int rc = cc_run(&job, argc, argv, &error);
    check(!fclose(job.output));
    job.output = NULL;
    return rc;
}

#define run(...)                                                                                   \
    invoke((int)(sizeof((char *[]){"ccurate", __VA_ARGS__}) / sizeof(char *)),                     \
           (char *[]){"ccurate", __VA_ARGS__})

static void get_snapshot(char out[65])
{
    check(!run("status", "project"));
    char *end = strchr(output, '\n');
    check(end && end - output > 65 && end[-65] == '\t');
    memcpy(out, end - 64, 64);
    out[64] = 0;
    check(strspn(out, "0123456789abcdef") == 64);
}

static void check_empty(const char *path)
{
    DIR *dir = opendir(path);
    check(dir);
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        check(!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."));
    }
    check(!closedir(dir));
}

static int cleanup(const char *path, const struct stat *st, int type, struct FTW *info)
{
    (void)st;
    (void)type;
    (void)info;
    return remove(path);
}

int main(void)
{
    char temp[] = "/tmp/ccurate-session-XXXXXX";
    check(mkdtemp(temp) && !chdir(temp));
    check(!mkdir("source", 0700) && !mkdir("target", 0700));
    FILE *source = fopen("source/input", "wb");
    check(source && fputs("verified bytes", source) >= 0 && !fclose(source));

    check(!run("init", "project", "Session"));
    check(!run("scan", "project", "index.cci", "source", "Source", ""));
    check(strlen(output) == 37 && output[36] == '\n');
    char uuid[37];
    memcpy(uuid, output, 36);
    uuid[36] = 0;
    check(!run("add", "project", uuid, "input", "output"));

    char draft[65], approved[65];
    get_snapshot(draft);
    check(!run("approve", "project"));
    get_snapshot(approved);
    check(strcmp(draft, approved));
    job.expected = draft;
    check(run("preflight", "project", "target") < 0);
    check(strstr(error.message, "changed") && review.fd < 0);
    check_empty("target");

    job.expected = approved;
    check(!run("preflight", "project", "target"));
    check(review.fd >= 0 && !review.uuid[0]);
    check_empty("target");

    /* Both directories have the same path and an empty archive identity.
     * Only the descriptor pinned during review distinguishes the two. */
    check(!rename("target", "reviewed") && !mkdir("target", 0700));
    check(run("execute", "project", "target") < 0);
    check(strstr(error.message, "destination changed"));
    check_empty("target");
    check_empty("reviewed");
    check(!close(review.fd));
    review.fd = -1;

    /* Fresh review is safe, and the rejected run did not mutate the project. */
    check(!run("preflight", "project", "target"));
    check(review.fd >= 0 && !review.uuid[0]);
    check_empty("target");
    check(!run("execute", "project", "target"));
    check(!close(review.fd));
    review.fd = -1;
    check_empty("reviewed");
    check(!run("archive-verify", "target"));
    check(!run("audit", "target"));
    FILE *result = fopen("target/output", "rb");
    char bytes[32] = {0};
    check(result && fread(bytes, 1, sizeof(bytes), result) == 14 && !fclose(result));
    check(!strcmp(bytes, "verified bytes"));
    free(output);
    check(!chdir("/") && !nftw(temp, cleanup, 16, FTW_DEPTH | FTW_PHYS));
    puts("Session snapshot, target replacement rejection and fresh review passed");
    return 0;
}
