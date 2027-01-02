#include "ccurate/usage_page.h"
/* Compare every virtual position with a fresh CLI cursor walk after the
 * producing worker has already released its project and catalog handles. */
static void check_usage_positions(char *mode, char *scope, char *id, char *dir, size_t total)
{
    job.index_usage = true;
    check(!run("usage", "p", "--tree", "3", mode, "all", "-", scope, id, dir));
    struct cc_usage_index *index = job.usage_index;
    job.index_usage = false;
    job.usage_index = NULL;
    check(index && cc_usage_index_count(index) == total && !cc_usage_index_row(index, total));
    size_t position = 0;
    char *cursor = strdup("-");
    do {
        check(cursor && !run("usage", "p", "--tree", "3", mode, "all", cursor, scope, id, dir));
        free(cursor);
        char *save = NULL, *balance = strtok_r(output, "\n", &save);
        check(balance && !strncmp(balance, "balance\t", 8));
        cursor = strdup(strrchr(balance, '\t') + 1);
        check(cursor);
        for (char *p = cursor, *out = cursor; ; ++p) {
            if (*p == '%') {
                unsigned byte;
                check(sscanf(p + 1, "%2x", &byte) == 1);
                *out++ = (char)byte;
                p += 2;
            } else if (!(*out++ = *p)) {
                break;
            }
        }
        for (char *line = strtok_r(NULL, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            if (strncmp(line, "node\t1\t", 7))
                continue;
            char *row = cc_usage_index_row(index, position++);
            check(row && !strcmp(row, line));
            free(row);
        }
    } while (*cursor);
    free(cursor);
    check(position == total);
    cc_usage_index_free(index);
}

static void test_usage_index(void)
{
    check(!mkdir("usage-index", 0700) && !chdir("usage-index"));
    check(!mkdir("a", 0700) && !mkdir("a/sub", 0700) && !mkdir("a/sub/inside", 0700));
    put("a/sub/inside/item", "original");
    put("a/sub/!%\t", "test");
    for (unsigned i = 0; i < 71; ++i) {
        char path[40];
        snprintf(path, sizeof(path), "a/sub/item-%03u", i);
        put(path, i % 3 == 0 ? "" : i % 3 == 1 ? "duplicate" : "another");
    }
    check(!run("init", "p", "Usage"));
    char id[37];
    scan(id, "a.cci", "a");
    check(!run("add", "p", id, "sub/!%\t", "planned"));
    char *orders[] = {"bytes", "files", "name", "distinct", "repeats", "unverified"};
    for (size_t i = 0; i < sizeof(orders) / sizeof(*orders); ++i) {
        char reversed[32];
        snprintf(reversed, sizeof(reversed), "reverse-%s", orders[i]);
        check_usage_positions(orders[i], "source", id, "sub", 73);
        check_usage_positions(reversed, "source", id, "sub", 73);
    }
    check_usage_positions("bytes", "project", "-", "", 1);
    check_usage_positions("name", "plan", "-", "", 1);
    job.index_usage = true;
    check(run("usage", "p", "--tree", "3", "name", "all", "-", "source", id, "absent") < 0);
    check(!job.usage_index);
    job.index_usage = false;
    job.native_usage = true;
    check(!run("usage", "p", "--tree", "3", "name", "all", "-", "source", id, "sub"));
    const struct cc_usage_page *page = cc_usage_page(job.usage_index);
    check(!*output && page && page->kind == CC_USAGE_TREE && page->total.children == 73);
    check(page->length && page->nodes[0].level == 1 && !strcmp(page->nodes[0].path, "sub/!%\t"));
    struct cc_usage_entry row;
    check(cc_usage_entry(job.usage_index, 0, &row) && row.bytes == 4 && !row.directory);
    check(!strcmp(row.prefix, "sub/") && !strcmp(row.path, "!%\t") && !strcmp(row.id, id));
    check(!cc_usage_entry(job.usage_index, 73, &row));
    cc_usage_index_free(job.usage_index);
    job.usage_index = NULL;
    check(!run("usage-groups", "p", id, "sub", "extension", "0", "0", "--report", ""));
    page = cc_usage_page(job.usage_index);
    check(!*output && page && page->kind == CC_USAGE_GROUPS && page->groups == 1);
    check(cc_usage_entry(job.usage_index, 0, &row) && !strcmp(row.path, "No extension"));
    check(row.files == 73 && row.bytes == page->total.bytes);
    cc_usage_index_free(job.usage_index);
    job.usage_index = NULL;
    check(!run("usage-groups", "p", id, "sub", "extension", "0", "0", "--report", "",
               "No extension"));
    page = cc_usage_page(job.usage_index);
    check(!*output && page && page->kind == CC_USAGE_MEMBERS &&
          cc_usage_index_count(job.usage_index) == 73);
    check(cc_usage_entry(job.usage_index, 72, &row) && !strcmp(row.id, id));
    cc_usage_index_free(job.usage_index);
    job.usage_index = NULL;
    job.native_usage = false;
    check(!chdir(".."));
}
