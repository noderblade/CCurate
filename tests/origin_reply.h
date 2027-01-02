#include "ccurate/originals.h"
#include <inttypes.h>

static void test_origin_reply(void)
{
    char a[37], b[37];
    check(!mkdir("origins", 0700) && !chdir("origins"));
    check(!mkdir("a", 0700) && !mkdir("b", 0700));
#ifdef __linux__
    char raw[] = "source-%\t\xff";
    const char *encoded = "source-%25%09%FF";
#else
    char raw[] = "source-%\t";
    const char *encoded = "source-%25%09";
#endif
    char dest[] = "result-%\n";
    put("a/selected", "data");
    put("a/empty", "");
    put("a/lost", "other");
    put("a/tied", "data");
    check(!chdir("b"));
    put(raw, "data");
    check(!chmod(raw, 0640) && !chdir(".."));
    check(!run("init", "p", "Origins"));
    scan(a, "a.cci", "a");
    scan(b, "b.cci", "b");
    check(!run("add", "p", a, "empty", "empty", "selected", dest, "lost", "z"));
    check(!run("mkdir", "p", "folder"));

    struct cc_origin_row items[4];
    struct cc_origin_page page = {.capacity = 4, .rows = items};
    job.origins = &page;
    check(!run("originals", "p", dest, b, "0", "1"));
    check(!*output && page.ready && !page.batch && !page.frozen && page.length == 1 &&
          page.total == 3 && page.bytes == 4 && !strcmp(page.selected_uuid, a) &&
          !strcmp(page.selected_path, "selected") && strlen(page.snapshot) == 64);
    check(items[0].state == CC_ORIGIN_AVAILABLE && !strcmp(items[0].path, raw) &&
          !strcmp(items[0].uuid, b) && !items[0].tied && items[0].mode == 0640 &&
          !strcmp(items[0].reasons[0], "Preferred source"));
    char expected[512];
    snprintf(expected, sizeof(expected), "originals\t3\t%s\tselected\t4\norigin\t%s\t%s\t"
             "available\t0640\t%" PRId64 "\t%zu\tPreferred source\n",
             a, b, encoded, items[0].modified, items[0].attributes);
    job.origins = NULL;
    check(!run("originals", "p", dest, b, "0", "1") && !strcmp(expected, output));
    job.origins = &page;
    check(!run("originals", "p", dest, b, "2", "1") && !*output);
    check(page.offset == 2 && page.length == 1 && items[0].tied && !strcmp(items[0].path, "tied"));
    check(!run("originals", "p", dest, b, "9999999", "1") && !*output);
    check(page.ready && page.total == 3 && !page.length && !items[0].path);
    check(run("originals", "p", dest, b, "0", "5") < 0);
    check(!page.ready && !page.selected_path && !page.length && !*output);
    check(!run("review-originals", "p", b, "0", "4") && !*output);
    check(page.ready && page.batch && page.total == 4 && page.length == 4);
    check(items[0].state == CC_ORIGIN_EMPTY && !items[0].path &&
          items[1].state == CC_ORIGIN_FOLDER && !items[1].current_path);
    struct cc_origin_row *offer = &items[2];
    check(offer->state == CC_ORIGIN_OFFER && !strcmp(offer->dest, dest) &&
          !strcmp(offer->path, raw) && !strcmp(offer->current_path, "selected") &&
          !strcmp(offer->current_uuid, a) && !strcmp(offer->uuid, b));
    snprintf(expected, sizeof(expected), "review\t4\nchoice\tresult-%%25%%0A\toffer\t%s\t"
             "selected\t%s\t%s\t0640\t%" PRId64 "\t%zu\tPreferred source\n",
             a, b, encoded, offer->modified, offer->attributes);
    job.origins = NULL;
    check(!run("review-originals", "p", b, "0", "3") && !strcmp(expected, output));
    job.origins = &page;
    job.expected = "stale";
    check(run("review-originals", "p", b, "0", "4") < 0 && !*output);
    check(!page.ready && !page.length && !offer->dest && !offer->path && !offer->current_path);
    job.expected = NULL;
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("originals", "p", dest, b, "0", "1") < 0 && !page.ready && !*output);
    check(run("review-originals", "p", b, "0", "1") < 0 && !page.ready && !*output);
    job.cancel = NULL;
    check(!unlink("a/lost") && !run("refresh", "p", a));
    check(run("review-originals", "p", b, "0", "4") < 0 && !*output);
    check(strstr(error.message, "Missing planned content") && !page.ready &&
          !page.length && !offer->path && !offer->dest);
    cc_origin_page_clear(&page);
    job.origins = NULL;
    check(!chdir(".."));
}
