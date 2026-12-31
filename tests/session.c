/* Exercise the desktop's in-process review fence across separate jobs. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ccurate/project.h"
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

/* Each cached answer must be byte-identical to an independent merge, even
 * after edits to the project or a different catalog at the same path. */
static struct cc_compare_cache summaries;
static void check_compare(const char *id, bool hit)
{
    uint64_t hits = summaries.hits;
    uint64_t merges = summaries.merges;
    job.comparisons = &summaries;
    check(!(id ? run("compare", "project", (char *)id) : run("compare", "project")));
    check(summaries.hits == hits + hit && summaries.merges == merges + !hit);
    char *result = strdup(output);
    check(result);
    job.comparisons = NULL;
    check(!(id ? run("compare", "project", (char *)id) : run("compare", "project")));
    check(!strcmp(output, result));
    free(result);
}

static void test_cache(char *uuid)
{
    job.expected = NULL;
    check_compare(NULL, false);
    check_compare(NULL, true);
    job.comparisons = &summaries;
    check(!run("capacity", "project") && summaries.hits == 2);
    check(strstr(output, "range\t14\t0\t0\n"));
    job.comparisons = NULL;
    check(strstr(output, "outside\t0\t0\n"));
    check(!run("remove", "project", "output"));
    check_compare(NULL, true);
    check(strstr(output, "outside\t1\t14\n"));
    check(!mkdir("second", 0700));
    FILE *f = fopen("second/copy", "wb");
    check(f && fputs("verified bytes", f) >= 0 && !fclose(f));
    check(!run("scan", "project", "second.cci", "second", "Second", ""));
    char alternate[37];
    memcpy(alternate, output, 36);
    alternate[36] = 0;
    check_compare(NULL, false);
    check_compare(alternate, false);
    check(!run("add", "project", uuid, "input", "same"));
    check_compare(alternate, true);
    check(strstr(output, "outside\t0\t0\n"));
    check_compare(NULL, false);
    f = fopen("second/copy", "wb");
    check(f && fputs("different data", f) >= 0 && !fclose(f));
    check(!run("refresh", "project", alternate));
    check_compare(NULL, false);
    check(strstr(output, "total\t2\t28\n"));
    check(strstr(output, "single-outside\t1\t14\n"));
    check_compare(NULL, true);
    cc_compare_clear(&summaries);
    check_compare(NULL, false);
    cc_compare_clear(&summaries);
}

static void put(const char *path, const char *content)
{
    FILE *f = fopen(path, "wb");
    check(f && fputs(content, f) >= 0 && !fclose(f));
}

static void scan(char id[37], char *file, char *root)
{
    check(!run("scan", "p", file, root, root, ""));
    check(strlen(output) == 37);
    memcpy(id, output, 36);
    id[36] = 0;
}

/* Reopen the project and source files between pages, as a GTK worker does.
 * The retained order must match a new query, including counts on visible rows. */
static void check_directory(struct cc_directory_cache *cache, char *source, char *folder,
                            char *column, char *filter, char *offset, bool hit)
{
    uint64_t builds = cache->builds, hits = cache->hits;
    job.directory = cache;
    check(!run("directory", "p", source, folder, column, filter, offset, "1"));
    check(cache->hits == hits + hit && cache->builds == builds + !hit);
    char *result = strdup(output);
    check(result);
    job.directory = NULL;
    check(!run("directory", "p", source, folder, column, filter, offset, "1"));
    check(!strcmp(output, result));
    free(result);
}

static void test_directory_cache(void)
{
    struct cc_directory_cache cache = {0};
    char a[37], b[37];
    check(!mkdir("pages", 0700) && !chdir("pages"));
    check(!mkdir("a", 0700) && !mkdir("a/files", 0700) && !mkdir("b", 0700));
    put("a/files/a", "one");
    put("a/files/b", "bb");
    put("a/files/empty", "");
    put("b/donor", "one");
    put("b/other", "two");
    check(!run("init", "p", "Directory pages"));
    scan(a, "a.cci", "a");
    scan(b, "b.cci", "b");

    check_directory(&cache, a, "files", "name", "", "0", false);
    check_directory(&cache, a, "files", "-name", "", "0", true);
    check(strstr(output, "row\tfile\tfiles/empty\t"));
    check_directory(&cache, a, "files", "-name", "", "1", true);
    check_directory(&cache, a, "files", "-name", "a", "1", false);
    check(strstr(output, "page\t1\t3\t0\n"));
    check_directory(&cache, a, "", "name", "", "0", false);
    check_directory(&cache, b, "", "name", "", "0", false);
    check_directory(&cache, a, "files", "-size", "", "0", false);
    check(strstr(output, "files/a\t3\t1\t2\t2\t0\t"));

    /* A foreign publication and a plan edit affect the printed facts but
     * need no re-sort for a source-local key like size. */
    put("b/donor", "bb");
    check(!run("refresh", "p", b));
    check_directory(&cache, a, "files", "-size", "", "0", true);
    check(strstr(output, "files/a\t3\t1\t1\t1\t0\t"));
    check(!run("add", "p", a, "files/a", "output"));
    check_directory(&cache, a, "files", "-size", "", "0", true);
    check(strstr(output, "files/a\t3\t1\t1\t1\t1\t"));
    put("a/files/b", "longer");
    check(!run("refresh", "p", a));
    check_directory(&cache, a, "files", "-size", "", "0", false);
    check(strstr(output, "files/b\t6\t"));

    /* Counts and coverage depend on the complete scope. */
    check_directory(&cache, a, "files", "-sources", "", "0", false);
    check_directory(&cache, a, "files", "-sources", "", "1", true);
    put("b/donor", "longer");
    check(!run("refresh", "p", b));
    check_directory(&cache, a, "files", "-sources", "", "0", false);
    check(strstr(output, "files/b\t6\t1\t2\t2\t"));
    check_directory(&cache, a, "files", "paths", "", "0", false);
    check(!run("exclude", "p", b, "donor"));
    check_directory(&cache, a, "files", "paths", "", "0", false);
    check_directory(&cache, a, "files", "-plan", "", "0", false);
    check(strstr(output, "files/a\t"));
    check(!run("remove", "p", "output"));
    check(!run("add", "p", a, "files/empty", "zero"));
    check_directory(&cache, a, "files", "-plan", "", "0", false);
    check(strstr(output, "files/empty\t"));
    check(!run("layout-save", "p", "layout-only"));
    check_directory(&cache, a, "files", "-plan", "", "0", true);

    atomic_int stop = 1;
    job.directory = &cache;
    job.cancel = &stop;
    check(run("directory", "p", a, "files", "name", "", "0", "1") < 0);
    job.cancel = NULL;
    check_directory(&cache, a, "files", "-plan", "", "0", true);
    cc_directory_clear(&cache);
    check(!cache.last);
    check(!chdir(".."));
}

/* Corrupt the stamp reference preceding this unique length-prefixed alias
 * and recompute the project checksum. Structural verification must fail. */
static void bad_reference(const char *alias)
{
    struct stat st;
    check(!stat("p", &st) && st.st_size > 32);
    size_t n = st.st_size - 32;
    uint8_t *raw = malloc(n + 32);
    FILE *f = fopen("p", "rb");
    check(raw && f && fread(raw, 1, n, f) == n && !fclose(f));
    size_t pos = 8;
    while (pos + strlen(alias) <= n && memcmp(raw + pos, alias, strlen(alias)))
        pos++;
    check(pos + strlen(alias) <= n);
    memset(raw + pos - 8, 0, 4);
    check(!cc_sha256(raw, n, raw + n));
    f = fopen("invalid", "wb");
    check(f && fwrite(raw, 1, n + 32, f) == n + 32 && !fclose(f));
    free(raw);
    check(run("verify", "invalid") < 0);
}

static void test_metadata_flags(void)
{
    struct cc_project p = {0};
    char *file = cc_canonical("metadata");
    check(file && !cc_project_read("p", &p, &error));
    check(p.approved && p.n == 2 && p.items[0].n_facts == 2);
    struct cc_fact *facts = p.items[0].facts;
    facts[0].meta_flags = CC_META_PARTIAL;
    check(cc_project_store(file, &p, true, &error) < 0 && access(file, F_OK));
    facts[0].meta_flags = CC_META_LOCAL_OWNER;
    facts[1].meta_flags = 4;
    check(cc_project_store(file, &p, true, &error) < 0 && access(file, F_OK));
    facts[1].meta_flags = CC_META_PARTIAL;
    check(!cc_project_store(file, &p, true, &error));
    cc_project_close(&p);
    check(!cc_project_read(file, &p, &error));
    check(p.items[0].facts[0].meta_flags == CC_META_LOCAL_OWNER &&
          p.items[0].facts[1].meta_flags == CC_META_PARTIAL);
    cc_project_close(&p);
    free(file);
}

static void test_mixed_approval(void)
{
    char a[37], b[37], spare[37];
    job.target = NULL;
    check(!mkdir("mixed", 0700) && !chdir("mixed"));
    check(!mkdir("a", 0700) && !mkdir("b", 0700) && !mkdir("spare", 0700));
    check(!mkdir("out", 0700));
    put("a/original", "alpha");
    put("a/lost", "omega");
    put("b/second-origin", "alpha");
    check(!run("init", "p", "Mixed approval"));
    scan(spare, "spare.cci", "spare");
    scan(a, "a.cci", "a");
    scan(b, "b.cci", "b");
    check(!run("add", "p", a, "original", "first", "lost", "second"));
    check(!run("approve", "p"));
    check(!run("detach", "p", spare));
    check(!run("verify", "p"));
    bad_reference("second-origin");
    test_metadata_flags();

    /* Neither the replacement at the chosen path nor a new equivalent
     * discovered later is an authorized byte supplier. */
    put("a/original", "gamma");
    put("a/lost", "delta");
    put("b/new-equivalent", "omega");
    check(!run("refresh", "p", a));
    check(!run("refresh", "p", b));
    check(!run("donors", "p"));
    check(strstr(output, "available\t1\t5\n") && strstr(output, "unavailable\t1\t5\n"));
    check(run("execute", "p", "out") == 2);
    check(strstr(error.message, "Review changed input") && strstr(error.message, "second"));
    check(!access("out/first", F_OK) && access("out/second", F_OK));
    check(!run("audit", "out"));
    check(run("approve", "p") < 0);
    check(!run("remove", "p", "second"));
    check(!run("approve", "p"));
    check(!run("execute", "p", "out"));
    check(!run("export", "out"));
    check(strstr(output, "second-origin") && !strstr(output, "new-equivalent"));

    /* A completed output can lose its final live donor. A later offline
     * placement must still ask for its mount, not for review of the copy. */
    check(!run("add", "p", b, "new-equivalent", "third"));
    check(!run("approve", "p"));
    put("b/second-origin", "other");
    check(!run("refresh", "p", b));
    check(!run("unbind", "p", b));
    check(run("execute", "p", "out") == 2);
    check(strstr(error.message, "Waiting") && strstr(error.message, "third"));
    check(!chdir(".."));
}

static void test_shared_exclusion(void)
{
    char a[37], b[37];
    check(!mkdir("shared", 0700) && !chdir("shared"));
    check(!mkdir("a", 0700) && !mkdir("b", 0700) && !mkdir("out", 0700));
    check(!mkdir("b/hide", 0700) && !mkdir("b/hide2", 0700));
    put("a/x", "one");
    put("a/y", "two");
    put("b/hide/copy", "one");
    put("b/hide2/copy", "two");
    check(!run("init", "p", "Exclusions"));
    scan(a, "a.cci", "a");
    scan(b, "b.cci", "b");
    check(!run("init", "other", "Other project"));
    check(!run("attach", "other", "b.cci"));
    check(!run("add", "p", a, "x", "x", "y", "y"));
    check(!run("approve", "p"));
    check(!run("remove", "p", "x"));
    check(!run("exclude", "other", b, "hide"));
    check(!run("undo", "p"));
    struct cc_project p = {0};
    check(!cc_project_read("p", &p, &error));
    check(p.n == 2 && !p.approved && !p.items[0].n_facts && p.items[1].n_facts == 2);
    cc_project_close(&p);

    /* A purged alias also invalidates a live decision. Its sibling with a
     * similar path prefix was still eligible until the second exclusion. */
    check(!run("approve", "p"));
    check(!run("donors", "p") && strstr(output, "replaceable\t1\t3\n"));
    check(!run("exclude", "other", b, "hide2"));
    check(run("preflight", "p", "out") < 0);
    check_empty("out");
    check(!run("approve", "p"));
    check(!run("verify", "p"));
    check(!cc_project_read("p", &p, &error));
    check(p.n_stamps == 1 && p.items[0].n_facts == 1 && p.items[1].n_facts == 1);
    cc_project_close(&p);
    check(!run("execute", "p", "out"));
    check(!run("export", "out"));
    check(!strstr(output, "hide/") && !strstr(output, "hide2/"));
    check(!chdir(".."));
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
    test_cache(uuid);
    test_directory_cache();
    test_mixed_approval();
    test_shared_exclusion();
    free(output);
    check(!chdir("/") && !nftw(temp, cleanup, 16, FTW_DEPTH | FTW_PHYS));
    puts("Snapshot, target, cache, approval, mixed donor and shared exclusion checks passed");
    return 0;
}
