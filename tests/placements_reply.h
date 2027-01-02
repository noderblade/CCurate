#include <inttypes.h>

static void test_placements_reply(void)
{
    check(!mkdir("placements", 0700) && !chdir("placements"));
    check(!mkdir("a", 0700) && !mkdir("b", 0700));
#ifdef __linux__
    char raw[] = "source-%\t\xff";
    const char *encoded = "source-%25%09%FF";
#else
    char raw[] = "source-%\t";
    const char *encoded = "source-%25%09";
#endif
    char dest[] = "copy-%\n";
    check(!chdir("a"));
    put(raw, "data");
    check(!chmod(raw, 0640) && !chdir(".."));
    put("b/second", "data");
    char a[37], b[37];
    check(!run("init", "p", "Placements"));
    scan(a, "a.cci", "a");
    scan(b, "b.cci", "b");
    check(!run("add", "p", a, raw, dest));
    check(!run("mkdir", "p", "folder"));

    struct cc_review_reply reply = {0};
    struct cc_placement_page *page = &reply.placements;
    job.review_reply = &reply;
    check(!run("plan-details", "p", "0", "1") && !*output);
    check(reply.kind == CC_REVIEW_PLACEMENTS && strlen(reply.snapshot) == 64 &&
          page->total == 2 && page->length == 1 && !page->approved && !page->offset);
    const struct cc_placement_row *entry = page->rows;
    check(entry->state == CC_PLACEMENT_DRAFT && !strcmp(entry->uuid, a) &&
          !strcmp(entry->path, raw) && !strcmp(entry->dest, dest) && entry->bytes == 4 &&
          entry->paths == 2 && !entry->supplier_label && !entry->original_label);
    check(!run("plan-details", "p", "1", "1") && !*output);
    check(page->length == 1 && page->offset == 1 &&
          page->rows[0].state == CC_PLACEMENT_NEW_FOLDER && !*page->rows[0].uuid &&
          !*page->rows[0].path && !strcmp(page->rows[0].dest, "folder"));
    check(!run("plan-details", "p", "99999999", "1") && !*output &&
          !page->rows && !page->length && page->total == 2);
    check(run("plan-details", "p", "0", "501") < 0 && !*output && !reply.kind);
    check(!run("approve", "p"));
    check(!run("plan-details", "p") && !*output && page->approved && page->length == 2);
    entry = page->rows;
    check(entry->state == CC_PLACEMENT_SELECTED && entry->mode == 0640 &&
          !strcmp(entry->original_label, "a") && !strcmp(entry->supplier_label, "a"));
    char expected[512];
    snprintf(expected, sizeof(expected), "item\tcopy-%%25%%0A\t4\t%s\t%s\t2\tselected\ta\t"
             "0640\t%" PRId64 "\ta\nitem\tfolder\t0\t\t\t0\tnew-folder\n",
             a, encoded, entry->modified);
    job.review_reply = NULL;
    check(!run("plan-details", "p") && !strcmp(output, expected));
    job.review_reply = &reply;
    check(!rename("a", "offline-a"));
    check(!run("plan-details", "p") && !*output &&
          page->rows[0].state == CC_PLACEMENT_ALTERNATE &&
          !strcmp(page->rows[0].supplier_label, "b") &&
          !strcmp(page->rows[0].original_label, "a"));
    check(!rename("b", "offline-b"));
    check(!run("plan-details", "p") && !*output &&
          page->rows[0].state == CC_PLACEMENT_OFFLINE && page->rows[0].supplier_label);
    job.expected = "stale";
    check(run("plan-details", "p") < 0 && !*output && !reply.kind && !page->rows);
    job.expected = NULL;
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("plan-details", "p") < 0 && !*output && !reply.kind && !page->rows);
    job.cancel = NULL;
    job.review_reply = NULL;
    cc_review_reply_clear(&reply);
    check(!chdir(".."));
}
