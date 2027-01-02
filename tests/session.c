/* Exercise the desktop's in-process review fence across separate jobs. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ccurate/folders.h"
#include "ccurate/status.h"
#include "ccurate/review_reply.h"
#include "ccurate/links.h"
#include "ccurate/statistics_page.h"
#include "ccurate/source_order.h"
#include "ccurate/project.h"
#include "../engine/compare/sets.h"
#include "../engine/project/approval.h"
#include "ccurate/scratch.h"
#include <dirent.h>
#include <fcntl.h>
#include <ftw.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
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
    struct cc_review_reply panel = {0};
    job.review_reply = &panel;
    check(!run("compare", "project", "--sets", "0", "24", "--panel", "0", "0", "12"));
    check(!*output && panel.kind == CC_REVIEW_MATRIX && panel.matrix.count == 2);
    check(panel.matrix.links == 1 && panel.matrix.edges[0].bytes == 14);
    check(panel.matrix.length == 1 && panel.matrix.sets[0].members[0] == 3);
    check(panel.matrix.bins[1].groups == 1 && panel.matrix.bins[1].bytes == 14);
    cc_review_reply_clear(&panel);
    job.review_reply = NULL;
    for (int cached = 0; cached < 2; ++cached) {
        struct cc_overview reply = {0};
        job.comparisons = cached ? &summaries : NULL;
        job.overview = &reply;
        check(!run("compare", "project", "--explorer") && !*output);
        check(reply.count == 2 && reply.requested == 2 && reply.groups == 1);
        check(reply.bytes == 14 && reply.outside == 14 && !reply.single);
        check(reply.source_bins == 1 && reply.by_source[0].copies == 2);
        check(reply.by_source[0].bytes == 14 && reply.by_source[0].groups == 1);
        check(reply.path_bins == 1 && reply.by_path[0].copies == 2);
        check(reply.by_path[0].bytes == 14 && reply.by_path[0].groups == 1);
        for (size_t i = 0; i < reply.count; ++i) {
            check(reply.sources[i].groups == 1 && reply.sources[i].bytes == 14);
            check(!strcmp(reply.sources[i].uuid, i ? alternate : uuid));
        }
        free(reply.sources);
        reply = (struct cc_overview){0};
        check(!run("capacity", "project") && !*output);
        check(reply.bytes == 14 && !reply.unresolved && !reply.pending);
        free(reply.sources);
        job.comparisons = NULL;
        job.overview = NULL;
    }
    /* Missing indexes are distinct from unplugged drives. Never report
     * an exclusive contribution or a complete upper bound from a subset. */
    struct cc_overview partial = {0};
    job.overview = &partial;
    check(!rename("second.cci", "detached.cci"));
    check(!run("compare", "project", "--explorer") && !*output);
    check(partial.count == 1 && partial.requested == 2 && partial.bytes == 14);
    check(!partial.single && !strcmp(partial.sources[0].uuid, uuid));
    free(partial.sources);
    partial = (struct cc_overview){0};
    check(run("capacity", "project") < 0 && !partial.sources);
    check(!rename("index.cci", "missing.cci"));
    check(!run("compare", "project", "--explorer") && !*output);
    check(!partial.count && partial.requested == 2 && !partial.sources);
    check(!rename("missing.cci", "index.cci") && !rename("detached.cci", "second.cci"));
    job.overview = NULL;
    check_compare(alternate, false);
    check(!run("add", "project", uuid, "input", "same"));
    check_compare(alternate, true);
    check(strstr(output, "outside\t0\t0\n"));
    check_compare(NULL, true);
    check_compare(alternate, true);
    check_compare(NULL, true);
    /* Rotating three scopes retains the original one-source answer,
     * including the plan change since the first catalog was opened. */
    check_compare(uuid, true);
    check_compare(alternate, true);
    check_compare(NULL, true);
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

#include "usage_index.h"
#include "inspect_reply.h"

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

static void check_search(struct cc_directory_cache *cache, char *order, char *offset, bool hit)
{
    uint64_t builds = cache->builds, hits = cache->hits;
    job.directory = cache;
    check(!run("search", "p", "? kind:file", order, offset, "1"));
    check(cache->hits == hits + hit && cache->builds == builds + !hit && cache->results);
    char *result = strdup(output);
    check(result);
    job.directory = NULL;
    check(!run("search", "p", "? kind:file", order, offset, "1"));
    check(!strcmp(output, result));
    free(result);
}

static void check_folder_page(struct cc_directory_cache *cache, char *source, char *folder,
                              char *other, char *offset, bool hit)
{
    uint64_t builds = cache->builds, hits = cache->hits;
    char *result = NULL;
    for (int pass = 0; pass < 2; ++pass) {
        job.directory = pass ? NULL : cache;
        if (other)
            check(!run("folder-diff", "p", source, folder, other, "", offset, "1"));
        else
            check(!run("folder-rank", "p", source, folder, offset, "1"));
        if (!pass) {
            check(cache->hits == hits + hit && cache->builds == builds + !hit);
            result = strdup(output);
            check(result);
        } else
            check(!strcmp(output, result));
    }
    free(result);
}

static void check_overlap(struct cc_compare_cache *cache, char *a, char *b, uint64_t shared)
{
    struct cc_overview reply = {0};
    job.comparisons = cache;
    job.overview = &reply;
    check(!run("compare", "p", "--explorer") && !*output);
    check(reply.count == 2 && reply.requested == 2);
    check(reply.groups == 3 && reply.bytes == 8 && reply.outside == 8);
    check(reply.single == 8 - shared && !reply.pending && !reply.unresolved);
    for (size_t i = 0; i < reply.count; ++i) {
        check(!strcmp(reply.sources[i].uuid, i ? b : a));
        check(reply.sources[i].groups == 1 && reply.sources[i].bytes == shared);
    }
    free(reply.sources);
    job.comparisons = NULL;
    job.overview = NULL;
}

static void check_folder_rows(char *a, char *b)
{
    struct cc_folder_row items[1];
    struct cc_folder_page page = {.rows = items, .capacity = 1};
    job.folders = &page;
    check(!run("folder-rank", "p", a, "files", "0", "1") && !*output);
    check(page.ready && !page.detail && page.length == 1 && page.total == 1);
    check(page.left.groups == 2 && page.left.bytes == 5);
    check(!strcmp(items[0].candidate.uuid, b) && !*items[0].path[0]);
    check(items[0].candidate.shared.bytes == 3 && items[0].candidate.all.bytes == 6);
    check(!run("folder-diff", "p", a, "files", b, "", "0", "1") && !*output);
    check(page.ready && page.detail && page.length == 1 && page.total == 4);
    check(page.shared.groups == 1 && page.shared.bytes == 3 && page.matched == 0);
    check(items[0].pair.state == CC_FOLDER_RENAMED);
    check(!strcmp(items[0].path[0], "a") && !strcmp(items[0].path[1], "donor"));
    check(!run("folder-diff", "p", a, "files", b, "", "3", "1") && !*output);
    check(items[0].pair.state == CC_FOLDER_EXTRA && !strcmp(items[0].path[1], "other"));
    check(run("folder-diff", "p", a, "files", b, "", "0", "2") < 0);
    check(!page.ready && !page.length && page.rows == items && page.capacity == 1);
    cc_folder_page_clear(&page);
    job.folders = NULL;
}

static void capture_sources(void *data, const struct cc_row_sources *row)
{
    *(struct cc_row_sources *)data = *row;
}

static void check_visible_sources(char *a, char *b)
{
    check(!run("directory", "p", a, "files", "name", "a", "0", "1"));
    char *plain = strdup(output);
    check(plain);
    struct cc_row_sources row = {0};
    job.visible_sources = capture_sources;
    job.context = &row;
    check(!run("directory", "p", a, "files", "name", "a", "0", "1"));
    check(!strcmp(output, plain));
    free(plain);
    check(row.count == 2 && row.index[0] == 0 && row.index[1] == 1);
    check(!run("groups", "p", "sources", "1", "0", "1", "--order", "natural", b));
    check(row.count == 1 && row.index[0] == 1);
    check(!run("directory", "p", a, "files", "name", "empty", "0", "1"));
    check(row.count == 1 && row.index[0] == 0);
    job.visible_sources = NULL;
    job.context = NULL;
}

static void check_statistics_page(char *source, char *other)
{
    struct cc_statistics_page page = {0};
    job.statistics = &page;
    check(!run("scope", "p", "--statistics", "summary", "0", "project"));
    check(!*output && page.ready && page.n_sources == 2 && page.n_metrics > 1 && !page.partial);
    check(!strcmp(page.metrics[0].key, "logical") && page.metrics[0].count == 5 &&
          page.metrics[0].bytes == 11);
    check(!run("scope", "p", "--statistics", "logical", "1", "source", source));
    check(!*output && page.ready && page.total == 3 && page.length == 2 && page.offset == 1);
    check(!strcmp(page.items[0].uuid, source) && !strcmp(page.items[0].path, "files/b") &&
          page.items[0].bytes == 2);
    check(!run("scope", "p", "--statistics", "summary", "1", "entry", source, "files/a"));
    check(!*output && page.ready && page.total == 2 && page.availability && page.observed_at);
    check(page.inspection.file.key.size == 3 && page.inspection.file.verified &&
          page.inspection.length == 1 && !strcmp(page.locations[0].path, "donor") &&
          !strcmp(page.locations[0].uuid, other));
    check(!run("scope", "p", "--statistics", "verify", source, "files/a"));
    check(!*output && page.ready && page.verified_at && !strcmp(page.inspection.owner, source) &&
          !strcmp(page.inspection.live_path, "files/a") && !page.n_sources);
    check(run("scope", "p", "--statistics", "summary", "0", "entry", source, "missing") < 0);
    check(!page.ready && !page.observed && !page.inspection.live_path && !page.length);
    cc_statistics_clear(&page);
    job.statistics = NULL;
}

static void check_listing_page(char *source)
{
    struct cc_listing_item rows[3];
    struct cc_listing page = {.capacity = 3, .items = rows};
    job.listing = &page;
    check(!run("directory", "p", source, "files", "name", "a", "10", "1"));
    check(!*output && page.ready && page.matches == 1 && page.offset == 0 && page.total == 3);
    check(page.length == 1 && !page.partial && page.proof == CC_LIST_ALL);
    check(!strcmp(rows->uuid, source) && !strcmp(rows->path, "files/a"));
    check(rows->kind == CC_FILE && rows->key.size == 3 && rows->verified && !rows->planned &&
          rows->paths == 2 && rows->sources == 2);

    check(!run("search", "p", "? kind:file", "-size", "0", "1"));
    check(!*output && page.ready && page.length == 1 && rows->paths == 2 && rows->sources == 2);
    check(!strcmp(rows->path, "files/a") && !strcmp(rows->uuid, source));
    job.focus = "files/b";
    job.focus_source = source;
    check(!run("search", "p", "? kind:file", "name", "0", "1"));
    check(page.offset > 0 && page.length == 1 && !strcmp(rows->path, "files/b"));
    check(!run("content", "p", "-size", "0", "1"));
    check(page.offset > 0 && page.length == 1 && !strcmp(rows->path, "files/b"));
    job.focus = "../bad";
    check(!run("directory", "p", source, "files", "name", "", "0", "1"));
    check(!page.offset && !strcmp(rows->path, "files/a"));
    job.focus = job.focus_source = NULL;
    cc_listing_clear(&page);
    check(!page.ready && !page.length && !rows->path && page.items == rows);
    page.capacity = 1;
    check(run("directory", "p", source, "files", "name", "", "0", "3") < 0);
    check(!page.ready && !page.length && !rows->path);
    cc_listing_clear(&page);
    job.listing = NULL;
}

/* A scroll operation is a read of an existing Files view. Explicit
 * refresh and selection still observe the destination independently. */
static void test_checked_directory(char *uuid)
{
    struct cc_directory_cache cache = {0};
    struct cc_listing_item row;
    struct cc_listing page = {.capacity = 1, .items = &row};
    struct cc_directory_mask *mask = NULL;
    job.expected = NULL;
    job.listing = &page;
    job.save_mask = &mask;
    job.directory = &cache;
    check(!run("directory", "project", uuid, "", "name", "", "0", "1", "--unsecured", "target"));
    check(cache.builds == 1 && page.proof == CC_LIST_CHECKED && !page.matches &&
          page.hidden == 1 && *page.token && mask);
    char token[65];
    memcpy(token, page.token, sizeof(token));
    free(mask);
    job.save_mask = NULL;
    job.directory = NULL;
    check(!rename("target/output", "aside"));
    job.checked_directory = &cache;
    check(!run("directory", "project", uuid, "", "name", "", "1", "1", "--unsecured", "target"));
    check(page.proof == CC_LIST_CHECKED && !page.matches && page.hidden == 1 &&
          !strcmp(page.token, token));
    check(run("directory", "project", uuid, "", "name", "i", "0", "1", "--unsecured", "target") < 0);
    check(!page.ready && strstr(error.message, "Checked folder changed"));
    check(run("directory", "project", uuid, "", "name", "", "0", "1", "--unsecured", "reviewed") < 0);
    check(run("directory", "project", uuid, "", "size", "", "0", "1", "--unsecured", "target") < 0);
    check(run("directory", "project", uuid, "", "-name", "", "0", "1", "--unsecured", "target") < 0);
    check(run("directory", "project", uuid, "", "name", "", "0", "1", "--unsecured") < 0);
    job.checked_directory = NULL;
    job.listing = NULL;
    check(run("scope", "project", "--mark", "directory", uuid, "", "", "unsecured", "target", token) < 0);
    check(strstr(error.message, "Destination evidence changed"));
    job.listing = &page;
    job.directory = &cache;
    check(!run("directory", "project", uuid, "", "name", "", "0", "1", "--unsecured", "target"));
    check(cache.builds == 2 && page.matches == 1 && !page.hidden && page.uncertain == 1 &&
          strcmp(token, page.token) && !strcmp(row.path, "input"));
    check(!rename("aside", "target/output"));
    check(!run("directory", "project", uuid, "", "name", "", "0", "1", "--unsecured", "target"));
    check(cache.builds == 3 && !page.matches && !strcmp(page.token, token));
    job.listing = NULL;
    job.directory = NULL;
    check(!run("review", "project", uuid, "input", "on"));
    job.listing = &page;
    job.checked_directory = &cache;
    check(run("directory", "project", uuid, "", "name", "", "0", "1", "--unsecured", "target") < 0);
    check(strstr(error.message, "Checked folder changed"));
    job.checked_directory = NULL;
    job.directory = &cache;
    check(!run("directory", "project", uuid, "", "name", "", "0", "1", "--unsecured"));
    check(page.proof == CC_LIST_UNCHECKED && page.matches == 1 && !*page.token);
    cc_directory_clear(&cache);
    cc_listing_clear(&page);
    job.directory = NULL;
    job.listing = NULL;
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
    struct cc_compare_cache overlaps = {0};
    check_overlap(&overlaps, a, b, 3);
    check_overlap(&overlaps, a, b, 3);
    check(overlaps.hits == 1);
    check_visible_sources(a, b);
    check_folder_rows(a, b);
    check_listing_page(a);
    check_statistics_page(a, b);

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

    struct cc_directory_cache folders = {0};
    check_folder_page(&folders, a, "files", NULL, "0", false);
    check_folder_page(&folders, a, "files", b, "0", false);
    check_folder_page(&folders, a, "files", b, "1", true);
    check_folder_page(&folders, a, "files", NULL, "0", true);
    check_folder_page(&folders, a, "", b, "1", false);
    check_folder_page(&folders, a, "", b, "2", true);

    struct cc_directory_cache results = {0};
    check_search(&results, "-size", "0", false);
    check_search(&results, "-size", "2", true);
    check_search(&results, "-sources", "0", false);
    check(strstr(output, "files/a\t3\t2\t2\t0\t"));

    /* A foreign publication and a plan edit affect the printed facts but
     * need no re-sort for a source-local key like size. */
    put("b/donor", "bb");
    check(!run("refresh", "p", b));
    check_overlap(&overlaps, a, b, 2);
    check(overlaps.hits == 1 && overlaps.merges == 2);
    cc_compare_clear(&overlaps);
    check_folder_page(&folders, a, "", b, "2", false);
    check_folder_page(&folders, a, "files", NULL, "0", false);
    cc_directory_clear(&folders);
    check(!folders.ranking && !folders.comparison);
    check_search(&results, "-sources", "0", false);
    check(strstr(output, "files/b\t2\t2\t2\t0\t"));
    check_search(&results, "-plan", "2", false);
    check_directory(&cache, a, "files", "-size", "", "0", true);
    check(strstr(output, "files/a\t3\t1\t1\t1\t0\t"));
    check(!run("add", "p", a, "files/a", "output"));
    check_search(&results, "-plan", "0", false);
    check(strstr(output, "files/a\t3\t1\t1\t1\t"));
    job.directory = &results;
    check(!run("content", "p", "-plan", "0", "1"));
    check(!run("content", "p", "-plan", "1", "2"));
    check(!run("groups", "p", "sources", "1", "0", "1", "--order", "natural", a));
    check(!run("groups", "p", "sources", "1", "1", "1", "--order", "natural", a));
    check(!run("groups", "p", "sources", "1", "1", "1", "--order", "natural", b));
    check(results.builds == 8 && results.hits == 3);
    job.directory = NULL;
    cc_directory_clear(&results);
    check(!results.results);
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
    check(run("status", "invalid") < 0);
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
    struct cc_removal_impact impact = {0};
    job.removal = &impact;
    check(!run("impact-detach", "p", a) && !*output && impact.blocked == 2 &&
          !strcmp(impact.first, "first"));
    check(!run("impact-detach", "p", b) && !*output && !impact.first && !impact.blocked &&
          impact.affected == 1 && *impact.snapshot);
    char proof[65];
    memcpy(proof, impact.snapshot, sizeof(proof));
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("impact-detach", "p", a) < 0 && !*impact.snapshot && !impact.first);
    job.cancel = NULL;
    job.removal = NULL;
    cc_removal_clear(&impact);
    check(!run("impact-detach", "p", a) && !strcmp(output, "removal\t2\t0\t0\t0\tfirst\n"));
    check(!run("detach", "p", spare));
    job.expected = proof;
    check(run("detach", "p", b) < 0 && strstr(error.message, "changed"));
    job.expected = NULL;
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

static void test_exclusion_review(void)
{
    char id[37], proof[65], token[37];
#ifdef __linux__
#define CLIP_PATH "clip\t%\n\xff"
#define CLIP_ESCAPED "clip%09%25%0A%FF"
#else
#define CLIP_PATH "clip\t%\n"
#define CLIP_ESCAPED "clip%09%25%0A"
#endif
    char path[] = CLIP_PATH;
    check(!mkdir("review", 0700) && !chdir("review") && !mkdir("disk", 0700));
    put("disk/" CLIP_PATH, "data");
    put("disk/clip\\x09%\\x0A\\xFF", "literal");
    check(!run("init", "p", "Primary"));
    scan(id, "disk.cci", "disk");
    check(!run("init", "other", "Other\t%", "--catalog", "disk.cci"));
    check(!run("init", "third", "Unlinked"));
    check(!run("add", "other", id, path, "archive"));
    check(!run("add", "p", id, path, "out"));
    check(!run("exclusion-impact", "p", id, path, "--projects", "other", "third", "missing"));
    check(!strcmp(output, "impact\t1\t1\t4\t1\t1\t" CLIP_ESCAPED "\n"
                          "project\tother\tlinked\t1\tOther%09%25\n"
                          "project\tthird\tunlinked\nproject\tmissing\tunknown\n"));
    struct cc_exclusion_review reply = {0};
    job.exclusion = &reply;
    check(!run("exclusions", "p", id) && !*output && !reply.count && !reply.path &&
          !strcmp(reply.uuid, id) && *reply.token && *reply.snapshot);
    memcpy(proof, reply.snapshot, sizeof(proof));
    memcpy(token, reply.token, sizeof(token));
    job.expected = proof;
    check(!run("exclusion-impact", "p", id, path, "--projects", "other", "third", "missing"));
    check(!*output && !strcmp(reply.path, path) && !strcmp(reply.token, token) &&
          !strcmp(reply.snapshot, proof) && reply.paths == 1 && reply.files == 1 &&
          reply.bytes == 4 && reply.groups == 1 && reply.placements == 1);
    check(reply.n_projects == 3 && !strcmp(reply.projects[0].file, "other") &&
          reply.projects[0].state == CC_LINKED && reply.projects[0].effect.placements == 1 &&
          !strcmp(reply.projects[0].effect.project, "Other\t%") &&
          reply.projects[1].state == CC_UNLINKED && reply.projects[2].state == CC_LINK_UNKNOWN);
    check(run("exclusion-impact", "p", id, "../invalid") < 0 && !*output &&
          !reply.path && !reply.projects && !reply.n_projects && !*reply.snapshot);
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("exclusion-impact", "p", id, path) < 0 && !reply.path && !*reply.snapshot);
    job.cancel = NULL;
    job.expected = NULL;
    check(!run("exclude", "other", id, path));
    job.expected = proof;
    check(run("exclusions", "p", id) < 0 && !reply.count && !*reply.snapshot);
    check(run("exclusion-impact", "p", id, path) < 0 && !reply.path && !*reply.snapshot);
    check(run("exclude", "p", id, "clip\\x09%\\x0A\\xFF") < 0 &&
          strstr(error.message, "changed"));
    job.expected = NULL;
    check(!run("exclusions", "p", id) && !*output && reply.count == 1 &&
          !strcmp(reply.rules[0], path) && strcmp(reply.token, token));
    job.cancel = &cancelled;
    check(run("exclusions", "p", id) < 0 && !reply.count && !reply.rules && !*reply.snapshot);
    job.cancel = NULL;
    check(!run("exclusion-impact", "p", id, "clip\\x09%\\x0A\\xFF") &&
          !*output && reply.bytes == 7 && !reply.placements && !reply.projects);
    cc_exclusion_clear(&reply);
    job.exclusion = NULL;
    check(!run("exclusions", "p", id) && !strcmp(output, "exclude\t" CLIP_ESCAPED "\n"));
    check(!run("include", "p", id, path));
    check(!run("exclusions", "p", id) && !*output);
    check(!run("verify", "disk.cci") && !chdir(".."));
#undef CLIP_PATH
#undef CLIP_ESCAPED
}

static void test_source_order(void)
{
    char a[37], b[37], c[37];
    check(!mkdir("order", 0700) && !chdir("order"));
    check(!mkdir("a", 0700) && !mkdir("b", 0700) && !mkdir("c", 0700));
    put("a/x", "one");
    put("b/dup", "one");
    put("b/y", "four");
    put("c/z", "zz");
    check(!run("init", "p", "Order"));
    scan(a, "a.cci", "a");
    scan(b, "b.cci", "b");
    scan(c, "c.cci", "c");
    check(!run("add", "p", a, "x", "a%\t"));
    check(!run("add", "p", b, "y", "b"));
    check(!run("add", "p", c, "z", "c"));
    check(!run("source-order", "p", "2") && strstr(output, "order\t2\t1\t3\n") &&
          strstr(output, "dependency\ta%25%09\t3\t"));

    struct cc_order_reply reply = {0};
    job.source_order = &reply;
    check(!run("source-order", "p", "2") && !*output);
    check(reply.slots == 2 && reply.rounds == 1 && reply.total == 3 && reply.length == 3);
    check(!*reply.archive && !*reply.source && reply.planned.bytes == 9 &&
          reply.available.count == 3 && reply.sole.count == 2 && reply.replaceable.count == 1);
    check(reply.donor_count == 3 && !strcmp(reply.donors[0].uuid, b) &&
          !strcmp(reply.donors[1].uuid, c) && !strcmp(reply.donors[2].uuid, a));
    check(reply.donors[0].rank == 1 && reply.donors[0].marginal.bytes == 7 &&
          reply.donors[1].round == 1 && reply.donors[1].slot == 2 && !reply.donors[2].rank);
    check(!strcmp(reply.items[0].destination, "a%\t") && !strcmp(reply.items[0].owner, a));
    check(reply.items[0].count == 2 && !strcmp(reply.items[0].suppliers[0], a) &&
          !strcmp(reply.items[0].suppliers[1], b));
    check(!run("source-order", "p", "1", "-", "1", "1", b) && !*output);
    check(!strcmp(reply.source, b) && reply.total == 2 && reply.length == 1 && reply.offset == 1);
    check(!strcmp(reply.items[0].destination, "b") && reply.items[0].count == 1 &&
          reply.rounds == 2 && reply.donors[1].round == 2 && reply.donors[1].slot == 1);
    check(!run("source-order", "p", "1", "-", "0", "0") && !*output);
    check(reply.total == 3 && !reply.items && !reply.length && reply.donor_count == 3);
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("source-order", "p", "1") < 0);
    check(!reply.items && !reply.donors && !reply.total && !reply.slots);
    job.cancel = NULL;
    cc_source_order_clear(&reply);
    job.source_order = NULL;
    check(!chdir(".."));
}

#include "maintenance_reply.h"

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
    struct cc_project_cache cache = {0};
    job.project_cache = &cache;
    check(!run("donors", "p") && strstr(output, "replaceable\t1\t3\n"));
    check(!run("exclude", "other", b, "hide2"));
    check(!run("status", "p") && strstr(output, "Exclusions\t0\t2\t6\t"));
    check(!run("plan-details", "p") && strstr(output, "\tdraft\n"));
    check(cache.loads == 1 && cache.hits == 2);
    cc_active_job = &job;
    check(!cc_project_view("p", &p, &error));
    check(!cc_open_sources(&p, &error));
    check(cc_destination(&p, "y") == p.items + 1 && !p.items[1].n_facts);
    cc_project_close(&p);
    cc_active_job = NULL;
    cc_project_cache_clear(&cache);
    job.project_cache = NULL;
    check(run("preflight", "p", "out") < 0);
    check_empty("out");
    check(!run("approve", "p"));
    check(!run("verify", "p"));
    check(!cc_project_read("p", &p, &error));
    check(p.n_stamps == 1 && p.items[0].n_facts == 1 && p.items[1].n_facts == 1);
    cc_project_close(&p);
    check(!run("execute", "p", "out"));
    struct cc_statistics_page stats = {0};
    job.statistics = &stats;
    check(!run("scope", "p", "--statistics", "archive", "out", "1"));
    check(!*output && stats.ready && stats.length == 1 && stats.offset == 1 && stats.total == 2);
    check(stats.ledger.connected && stats.ledger.bytes == 6 && !stats.ledger.verified);
    struct cc_stat_ledger ledger = stats.ledger;
    struct cc_order_reply order = {0};
    job.source_order = &order;
    check(!run("source-order", "p", "1", "out") && !*output);
    check(!strcmp(order.archive, ledger.uuid) &&
          !memcmp(order.ledger_digest, ledger.digest, sizeof(ledger.digest)));
    check(order.recorded.count == 2 && order.recorded.bytes == 6 && !order.remaining.count);
    check(!order.total && !order.length && !order.rounds);
    cc_source_order_clear(&order);
    job.source_order = NULL;
    check(!run("scope", "p", "--statistics", "ledger", a, "x", "out"));
    check(!*output && stats.length == 1 && stats.total == 1 && !stats.ledger.verified &&
          !memcmp(stats.ledger.digest, ledger.digest, sizeof(ledger.digest)));
    check(!strcmp(stats.copies[0].path, "x") && !strcmp(stats.copies[0].supplier, a) &&
          !strcmp(stats.copies[0].supplier_path, "x") && stats.copies[0].bytes == 3);
    check(!run("scope", "p", "--statistics", "audit-file", a, "x", "out"));
    check(!*output && stats.ready && stats.ledger.verified && stats.ledger.count == 1);
    cc_statistics_clear(&stats);
    check(!stats.ready && !stats.length && !stats.copies[0].path);
    job.statistics = NULL;
    test_maintenance_reply(a, ledger.uuid);
    check(!run("archive-file", "out", ledger.uuid, "x") && strstr(output, "/out/x\n"));
    struct cc_location location = {0};
    struct cc_inspection file = {.items = &location, .capacity = 1};
    job.inspection = &file;
    check(!run("locations", "p", a, "x", "0", "1", "--inspect"));
    check(file.file.verified && file.file.key.size == 3);
    struct cc_key expected = file.file.key;
    check(!run("archive-file", "out", ledger.uuid, "x"));
    check(!*output && file.live_path && file.file.kind == CC_FILE && file.file.verified &&
          !cc_key_cmp(&file.file.key, &expected));
    check(run("archive-file", "out", ledger.uuid, "missing") < 0);
    check(!file.live_path && !file.file.verified && !file.file.key.size);
    cc_inspection_clear(&file);
    job.inspection = NULL;
    check(!run("export", "out"));
    check(!strstr(output, "hide/") && !strstr(output, "hide2/"));
    check(!chdir(".."));
}

static void test_inverse_view(void)
{
    char id[37];
    check(!mkdir("inverse", 0700) && !chdir("inverse") && !mkdir("a", 0700));
    put("a/first", "shared");
    put("a/undo-only-alias", "shared");
    check(!run("init", "p", "Removed placements"));
    scan(id, "a.cci", "a");
    check(!run("add", "p", id, "first", "copy"));
    check(!run("approve", "p"));
    check(!run("remove", "p", "copy"));
    struct cc_project p = {0};
    check(!cc_project_view("p", &p, &error));
    check(!p.n && !p.history.count && p.image);
    cc_project_close(&p);
    /* Even an alias present only in an inverse must be validated. */
    bad_reference("undo-only-alias");
    check(!cc_project_read("p", &p, &error));
    check(!p.n && p.history.count == 2);
    struct cc_delta *restore = &p.history.edits[1];
    struct cc_selection *saved = restore->saved;
    check(saved && saved->n_facts == 2 && restore->saved_rows.data == saved);
    struct cc_fact *facts = saved->facts;
    check(p.fact_blocks && facts == p.fact_blocks->rows.data);
    check(!cc_plan_swap(&p, false, &error));
    check(p.items == saved && p.placements.data == saved && !restore->saved_rows.data);
    check(p.items->facts == facts && !strcmp(facts[1].alias, "undo-only-alias"));
    check(!cc_plan_swap(&p, true, &error));
    check(!p.items && !p.placements.data && restore->saved_rows.data == saved);
    check(restore->saved->facts == facts);
    cc_project_close(&p);
    check(!chdir(".."));
}

#include "placements_reply.h"
#include "origin_reply.h"
#include "review_reply.h"

static void test_plan_history(void)
{
    char id[37];
    check(!mkdir("history", 0700) && !chdir("history") && !mkdir("a", 0700));
    put("a/x", "x");
    put("a/y", "yy");
    put("a/z", "zzz");
    put("a/w", "wwww");
    check(!run("init", "p", "Edits"));
    scan(id, "a.cci", "a");
    check(!run("add", "p", id, "x", "group/x", "y", "other/y", "z", "group/z",
               "w", "other/w"));
    struct cc_listing_item row;
    struct cc_listing page = {.capacity = 1, .items = &row};
    job.listing = &page;
    check(!run("plan-tree", "p", "", "0", "1"));
    check(!*output && page.ready && page.total == 2 && page.length == 1 && !page.offset);
    check(row.kind == CC_DIR && !strcmp(row.path, "group") && !row.original_path && !*row.uuid &&
          row.paths == 2 && row.key.size == 4);
    check(!run("plan-tree", "p", "group", "0", "1", "group/z"));
    check(!*output && page.ready && page.total == 2 && page.length == 1 && page.offset == 1);
    check(row.kind == CC_FILE && !strcmp(row.path, "group/z") && !strcmp(row.uuid, id) &&
          !strcmp(row.original_path, "z") && row.paths == 1 && row.key.size == 3);
    check(run("plan-tree", "p", "group", "0", "2") < 0);
    check(!page.ready && !page.length && !row.path && !row.original_path);
    cc_listing_clear(&page);
    job.listing = NULL;
    check(!run("approve", "p"));
    check(!run("plan", "p"));
    char *original = strdup(output);
    check(original);
    /* Rename into an existing prefix. Undo must leave its other rows
     * alone. Every command opens the project from disk again. */
    check(!run("move", "p", "group", "other"));
    check(!run("move", "p", "other/x", "group/x"));
    check(!run("remove", "p", "other"));
    check(!run("plan", "p") && strstr(output, "group/x") && !strstr(output, "other/"));
    for (int i = 0; i < 3; i++)
        check(!run("undo", "p"));
    check(!run("plan", "p") && !strcmp(output, original));
    check(!run("undo", "p"));
    check(!run("plan", "p") && !*output);
    check(run("undo", "p") < 0);
    for (int i = 0; i < 4; i++)
        check(!run("redo", "p"));
    check(!run("plan", "p") && strstr(output, "group/x") && !strstr(output, "other/"));
    check(run("redo", "p") < 0);
    for (int i = 0; i < 3; i++)
        check(!run("undo", "p"));
    check(!run("remove", "p", "group"));
    check(!run("plan", "p") && !strstr(output, "group/") && strstr(output, "other/w"));
    check(run("redo", "p") < 0);
    check(!run("undo", "p"));
    check(!run("plan", "p") && !strcmp(output, original));
    free(original);

    char before[32] = "group", after[32];
    for (unsigned i = 0; i < CC_MAX_EDITS + 2; i++) {
        snprintf(after, sizeof(after), "name-%u", i);
        check(!run("move", "p", before, after));
        strcpy(before, after);
    }
    for (unsigned i = 0; i < CC_MAX_EDITS; i++)
        check(!run("undo", "p"));
    check(run("undo", "p") < 0);
    check(!run("plan", "p") && strstr(output, "name-1/x") && strstr(output, "name-1/z"));
    check(!run("remove", "p", "name-1"));
    check(!run("exclude", "p", id, "x"));
    check(run("undo", "p") < 0);
    check(!run("verify", "p"));

    /* A foreign catalog exclusion also revokes a draft-only redo. */
    check(!run("init", "other", "Other"));
    struct cc_status registration = {0};
    job.status = &registration;
    check(!run("attach", "other", "a.cci") && !*output);
    check(!strcmp(registration.registered, id));
    check(run("attach", "other", "a.cci") < 0 && !*registration.registered);
    cc_status_clear(&registration);
    job.status = NULL;
    check(!run("add", "other", id, "y", "y"));
    check(!run("undo", "other"));
    check(!run("exclude", "p", id, "y"));
    check(run("redo", "other") < 0);
    check(!run("plan", "other") && !*output);
    check(!chdir(".."));
}

struct read_request {
    struct cc_project_cache *cache;
    const char *expected;
};

static void *read_status(void *context)
{
    struct read_request *request = context;
    struct cc_error problem = {0};
    char *text = NULL;
    size_t size = 0;
    struct cc_job worker = {.project_cache = request->cache,
                            .output = open_memstream(&text, &size)};
    char *args[] = {"ccurate", "status", "p"};
    check(worker.output && !cc_run(&worker, 3, args, &problem));
    check(!fclose(worker.output) && !strcmp(text, request->expected));
    free(text);
    return NULL;
}

static void test_project_cache(void)
{
    char id[37];
    check(!mkdir("views", 0700) && !chdir("views") && !mkdir("a", 0700));
    put("a/source", "shared");
    check(!run("init", "p", "View"));
    scan(id, "a.cci", "a");
    check(!run("add", "p", id, "source", "original"));
    check(!run("approve", "p"));
    check(!run("status", "p"));
    check(strstr(output, "View\t1\t1\t6\t"));
    struct cc_project_cache cache = {0};
    struct read_request request = {&cache, output};
    pthread_t threads[8];
    for (size_t i = 0; i < 8; i++)
        check(!pthread_create(&threads[i], NULL, read_status, &request));
    for (size_t i = 0; i < 8; i++)
        check(!pthread_join(threads[i], NULL));
    check(cache.loads == 1 && cache.hits == 7);
    job.project_cache = &cache;
    check(!rename("a", "offline"));
    check(!run("plan-details", "p") && strstr(output, "\toffline\t"));
    check(!rename("offline", "a"));
    check(!run("plan-details", "p") && strstr(output, "\tselected\t"));
    check(!run("impact", "p", id, "source", "other") && strstr(output, "impact\t0\t0\t1\t6"));
    check(cache.loads == 1 && cache.hits == 9);

    /* A reader holds the old revision while a concurrent writer publishes
     * a layout-only edit, then another revision changes the plan. */
    struct cc_project previous = {0};
    cc_active_job = &job;
    check(!cc_project_view("p", &previous, &error));
    cc_active_job = NULL;
    check(!run("layout-save", "p", "changed"));
    check(!run("layout-load", "p") && !strcmp(output, "changed\n"));
    struct cc_status workspace = {0};
    job.status = &workspace;
    check(!run("layout-load", "p") && !*output && !strcmp(workspace.layout, "changed"));
    check(*workspace.revision && !workspace.notes && !workspace.name);
    cc_status_clear(&workspace);
    job.status = NULL;
    check(!run("move", "p", "original", "renamed"));
    check(!run("plan", "p") && strstr(output, "item\trenamed\t"));
    check(cache.loads == 3 && !*previous.layout && previous.approved);
    check(!strcmp(previous.items[0].dest, "original"));
    cc_project_close(&previous);

    /* Reuse must check the actual file, even when the trailer is unchanged.
     * Set a specific earlier mtime so this also works on coarse clocks. */
    int fd = open("p", O_RDWR);
    struct timespec times[2] = {{1, 0}, {1, 0}};
    check(fd >= 0 && pwrite(fd, "X", 1, 0) == 1 && !futimens(fd, times) && !close(fd));
    check(run("status", "p") < 0 && !cache.last);
    check(run("verify", "p") < 0);
    cc_project_cache_clear(&cache);
    job.project_cache = NULL;
    check(!chdir(".."));
}

static double now(void)
{
    struct timespec t;
    check(!clock_gettime(CLOCK_MONOTONIC, &t));
    return t.tv_sec + 1e-9 * t.tv_nsec;
}

static int by_time(const void *x, const void *y)
{
    double a = *(const double *)x, b = *(const double *)y;
    return (a > b) - (a < b);
}

/* Same in-process directory command in both modes. Keep the directory
 * order cache disabled to isolate project handling. Timings are advisory. */
static void measure_plan(const char *state, char *id)
{
    struct cc_project_cache cache = {0};
    char *expected = NULL;
    double elapsed[7], median[2];
    for (int use = 0; use < 2; use++) {
        job.project_cache = use ? &cache : NULL;
        for (int i = -1; i < 7; i++) {
            double start = now();
            check(!run("directory", "p", id, "", "name", "", "0", "100"));
            if (i >= 0)
                elapsed[i] = (now() - start) * 1000;
            if (!expected)
                expected = strdup(output);
            check(expected && !strcmp(expected, output) && strstr(output, "row\tdir\tPhotos\t"));
        }
        qsort(elapsed, 7, sizeof(*elapsed), by_time);
        median[use] = elapsed[3];
    }
    struct stat st;
    check(!stat("p", &st) && cache.loads == 1 && cache.hits == 7);
    printf("%s project, %lld bytes, median of 7 requests, reload %.3f ms, shared %.3f ms\n",
           state, (long long)st.st_size, median[0], median[1]);
    cc_project_cache_clear(&cache);
    job.project_cache = NULL;
    free(expected);
}

static void benchmark_plan(const char *files)
{
    char *end;
    unsigned long count = strtoul(files, &end, 10);
    check(!*end && count && count < UINT32_MAX);
    check(!mkdir("bench", 0700) && !chdir("bench"));
    check(!mkdir("a", 0700) && !mkdir("a/Photos", 0700));
    for (uint32_t i = 0; i < count; i++) {
        char name[64];
        snprintf(name, sizeof(name), "a/Photos/%05u", i);
        FILE *f = fopen(name, "wb");
        check(f && fwrite(&i, 1, sizeof(i), f) == sizeof(i) && !fclose(f));
    }
    char id[37];
    check(!run("init", "p", "Timing"));
    scan(id, "a.cci", "a");
    check(!rename("a", "offline"));
    printf("Offline query with %lu files and one folder\n", count);
    measure_plan("Empty", id);
    check(!run("add", "p", id, "Photos", "Photos"));
    measure_plan("Draft", id);
    check(!run("approve", "p"));
    measure_plan("Approved", id);
    check(!chdir(".."));
}

struct scan_sync {
    pthread_mutex_t gate;
    pthread_cond_t ready;
    unsigned arrived;
    bool release;
    struct cc_scan_batch *batch;
};

struct simultaneous {
    struct scan_sync *sync;
    char *file, *root;
    bool reached;
};

static void pause_inventory(void *context, const char *line)
{
    (void)line;
    struct simultaneous *task = context;
    if (task->reached)
        return;
    task->reached = true;
    struct scan_sync *sync = task->sync;
    pthread_mutex_lock(&sync->gate);
    ++sync->arrived;
    pthread_cond_broadcast(&sync->ready);
    while (!sync->release)
        pthread_cond_wait(&sync->ready, &sync->gate);
    pthread_mutex_unlock(&sync->gate);
}

static void *parallel_scan(void *data)
{
    struct simultaneous *task = data;
    struct cc_error problem = {0};
    struct cc_job worker = {.scan_batch = task->sync->batch, .progress = pause_inventory,
                            .context = task, .output = tmpfile()};
    char *args[] = {"ccurate", "scan", "project", task->file, task->root, task->root, "", NULL};
    check(worker.output && !cc_run(&worker, 7, args, &problem));
    check(!fclose(worker.output));
    return NULL;
}

static void test_simultaneous_scans(void)
{
    check(!mkdir("simultaneous", 0700) && !chdir("simultaneous"));
    check(!mkdir("left", 0700) && !mkdir("right", 0700) && !mkdir("other", 0700));
    check(!run("init", "project", "Simultaneous scans"));
    check(!mkdir("linked", 0700) && !mkdir("linked/folder", 0700));
    put("linked/folder/original", "one");
    check(!run("scan", "project", "linked.cci", "linked", "Linked", ""));
    char linked[37];
    memcpy(linked, output, 36);
    linked[36] = 0;
    char initial[65];
    get_snapshot(initial);
    struct scan_sync sync = {.gate = PTHREAD_MUTEX_INITIALIZER, .ready = PTHREAD_COND_INITIALIZER,
                             .batch = cc_scan_batch_new()};
    check(sync.batch);
    struct simultaneous a = {.sync = &sync, .file = "left.cci", .root = "left"};
    struct simultaneous b = {.sync = &sync, .file = "right.cci", .root = "right"};
    pthread_t left, right;
    check(!pthread_create(&left, NULL, parallel_scan, &a));
    check(!pthread_create(&right, NULL, parallel_scan, &b));
    struct timespec until;
    check(!clock_gettime(CLOCK_REALTIME, &until));
    until.tv_sec += 10;
    pthread_mutex_lock(&sync.gate);
    while (sync.arrived < 2)
        check(!pthread_cond_timedwait(&sync.ready, &sync.gate, &until));
    check(run("scan", "project", "third.cci", "other", "Third", "") < 0);
    check(strstr(error.message, "busy"));
    check(cc_guard("scan/manual admission", true, &error) < 0);
    check(!run("status", "project"));
    /* Read current publications while two new inventories are on hold.
     * An independent process still cannot change the linked catalog. */
    put("linked/folder/extra", "two");
    struct cc_folder_check children = {0};
    job.folder_check = &children;
    check(!run("check-folder", "project", linked, "folder") && !*output);
    check(children.added == 1 && children.same == 1 && !children.missing &&
          !children.changed && !children.unresolved);
    check(run("check-folder", "project", linked, "absent") < 0);
    check(!children.added && !children.same && !children.trusted);
    job.expected = "stale";
    check(run("check-folder", "project", linked, "folder") < 0 && !children.added);
    job.expected = initial;
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("check-folder", "project", linked, "folder") < 0 && !children.added);
    job.cancel = NULL;
    job.folder_check = NULL;
    check(!run("check-folder", "project", linked, "folder"));
    check(strstr(output, "children\t") == output && strstr(output, "\t1\t0\t0\t1\t0\n"));
    check(run("incremental", "project", linked, "folder") < 0 && strstr(error.message, "busy"));
    job.scan_batch = sync.batch;
    check(run("detach", "project", linked) < 0 && strstr(error.message, "busy"));
    check(!run("incremental", "project", linked, "folder"));
    check(run("refresh", "project", linked) < 0 && strstr(error.message, "changed"));
    job.expected = NULL;
    get_snapshot(initial);
    check(!run("directory", "project", linked, "folder", "name", "", "0", "10"));
    check(strstr(output, "folder/extra"));
    check(run("scan", "project", "left/unsafe.cci", "other", "Third", "") < 0);
    check(strstr(error.message, "outside") && access("left/unsafe.cci", F_OK));
    sync.release = true;
    pthread_cond_broadcast(&sync.ready);
    pthread_mutex_unlock(&sync.gate);
    check(!pthread_join(left, NULL) && !pthread_join(right, NULL));
    /* A third Add may have been submitted from the pre-publication view. */
    job.expected = "unknown";
    check(run("scan", "project", "third.cci", "other", "Third", "") < 0);
    job.expected = initial;
    check(!run("scan", "project", "third.cci", "other", "Third", ""));
    job.expected = NULL;
    job.scan_batch = NULL;
    cc_scan_batch_free(sync.batch);
    check(!pthread_cond_destroy(&sync.ready));
    check(!pthread_mutex_destroy(&sync.gate));
    check(!run("status", "project"));
    check(strstr(output, "left.cci") && strstr(output, "right.cci") && strstr(output, "third.cci"));
    check(!run("directory", "project", linked, "folder", "name", "", "0", "10"));
    check(strstr(output, "folder/extra"));
    check(!chdir(".."));
}

/* The deliberately tiny budget forces many merge levels. Every key
 * reappears after a spill and has a bit beyond the first machine word. */
static void test_wide_sets(void)
{
    struct cc_sets *sets = cc_sets_new(70, 1024);
    check(sets);
    for (size_t pass = 0; pass < 3; ++pass) {
        for (size_t i = 0; i < 300; ++i) {
            size_t members[10] = {69};
            size_t n = 1;
            for (size_t j = 0; j < 9; ++j)
                if (i & (1u << j))
                    members[n++] = j;
            check(!cc_sets_add(sets, members, n, pass + 1, &error));
        }
    }
    check(!cc_sets_finish(sets, &error));
    char *result = NULL;
    size_t size = 0;
    job.output = open_memstream(&result, &size);
    check(job.output);
    cc_active_job = &job;
    check(!cc_sets_page(sets, 299, 2, &error));
    check(!cc_sets_page(sets, 0, 1, &error));
    cc_cancelled = 1;
    check(cc_sets_page(sets, 1, 2, &error) < 0);
    cc_cancelled = 0;
    cc_active_job = NULL;
    check(!fclose(job.output));
    job.output = NULL;
    check(!strcmp(result, "combination\t590295810358705652011\t3\t6\ncombinations\t300\n"
                          "combination\t590295810358705651712\t3\t6\ncombinations\t300\n"));
    free(result);
    cc_sets_free(sets);
}

#include "job_history.h"
#include "decision_reply.h"
#include "plan_check.h"

static void check_scratch(void)
{
    struct cc_scratch store = {0};
    unsigned char *p = cc_scratch_table(&store, 64, 1);
    check(p && !p[0] && !p[63]);
    p[63] = 77;
    size_t size = 17u * 1024u * 1024u;
    p = cc_scratch_grow(&store, size, 1);
    check(p && p[63] == 77);
#ifdef __linux__
    check(store.file);
#endif
    p[size - 1] = 91;
    p = cc_scratch_grow(&store, size + 4096, 1);
    check(p && p[63] == 77 && p[size - 1] == 91);
    check(!cc_scratch_grow(&store, SIZE_MAX, 2));
    check(store.data == p && p[size - 1] == 91);
    cc_scratch_clear(&store);
    check(!store.file && !store.data && !store.bytes);
}

static void check_fact_blocks(void)
{
    struct cc_project p = {0};
    struct cc_fact *first = cc_fact_rows(&p, 2);
    check(first && !first[1].metadata && !first->meta_flags);
    first->uid = 123;
    for (unsigned i = 0; i < 100000; ++i) {
        struct cc_fact *row = cc_fact_rows(&p, 1);
        check(row && !row->uid && !row->metadata);
        row->uid = i;
    }
    struct cc_fact_block *block = p.fact_blocks;
    check(block && block->next && block->used);
#ifdef __linux__
    check(block->rows.file);
#endif
    /* A large alias group cannot straddle two independently mapped areas. */
    uint32_t count = (uint32_t)(block->rows.bytes / sizeof(*first)) + 1;
    struct cc_fact *group = cc_fact_rows(&p, count);
    check(group && !group[count - 1].uid && p.fact_blocks != block);
    group[count - 1].uid = 456;
    check(first->uid == 123 && ((struct cc_fact *)block->rows.data)[block->used - 1].uid == 99999);
    cc_project_close(&p);
    check(!p.fact_blocks);
}

int main(void)
{
    char temp[] = "/tmp/ccurate-session-XXXXXX";
    check(mkdtemp(temp) && !chdir(temp));
    /* macOS routes /tmp through a symlink. The private journal opens
     * each directory component with O_NOFOLLOW. Use the actual directory. */
    char *state_home = realpath(".", NULL);
    check(state_home && !setenv("XDG_STATE_HOME", state_home, 1));
    free(state_home);
    test_decision_reply();
    check_scratch();
    check_fact_blocks();
    test_job_history();
    test_wide_sets();
    test_simultaneous_scans();
    test_inspection();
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
    test_plan_validation(uuid, draft);
    char *catalog_file = cc_canonical("index.cci");
    check(catalog_file);
    int publishing = cc_guard(catalog_file, true, &error);
    check(publishing >= 0);
    check(run("approve", "project") < 0 && strstr(error.message, "busy"));
    check(run("replace-current", "project", "output", "token") < 0);
    check(strstr(error.message, "busy"));
    check(!close(publishing));
    free(catalog_file);
    get_snapshot(approved);
    check(!strcmp(draft, approved));
    check(!run("approve", "project"));
    get_snapshot(approved);
    check(strcmp(draft, approved));
    job.expected = draft;
    check(run("preflight", "project", "target") < 0);
    check(strstr(error.message, "changed") && review.fd < 0);
    check_empty("target");

    job.expected = approved;
    struct cc_review_reply checked_target = {0};
    job.review_reply = &checked_target;
    check(!run("preflight", "project", "target"));
    check(checked_target.kind == CC_REVIEW_PREFLIGHT && !*output);
    check(!strcmp(checked_target.snapshot, approved) && checked_target.preflight.files == 1);
    check(checked_target.preflight.payload == 14 && checked_target.preflight.growth > 0);
    check(checked_target.preflight.rounded >= 14 && !checked_target.preflight.reuse);
    cc_review_reply_clear(&checked_target);
    job.review_reply = NULL;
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
    test_migration_totals();
    test_checked_directory(uuid);
    test_cache(uuid);
    test_directory_cache();
    test_usage_index();
    test_mixed_approval();
    test_exclusion_review();
    test_source_order();
    test_shared_exclusion();
    test_inverse_view();
    test_placements_reply();
    test_origin_reply();
    test_review_reply();
    test_plan_history();
    test_project_cache();
    if (getenv("CC_BENCH_PLAN"))
        benchmark_plan(getenv("CC_BENCH_PLAN"));
    free(output);
    check(!chdir("/") && !nftw(temp, cleanup, 16, FTW_DEPTH | FTW_PHYS));
    puts("Snapshot, target, cache, approval, mixed donor and shared exclusion checks passed");
    return 0;
}
