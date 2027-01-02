/* Included by session.c. Reuse one typed result across several unrelated
 * requests, including a failed page and a cancelled confirmation. */
#include "ccurate/maintenance_reply.h"

static void test_maintenance_reply(char *source, char *uuid)
{
    struct cc_maintenance_reply reply = {0};
    job.maintenance = &reply;
    check(!run("archive-names", "out", source, "", "0", "100", "--verify", uuid));
    check(!*output && reply.kind == CC_MAINT_NAMES && !strcmp(reply.uuid, uuid));
    check(reply.total == 2 && reply.length == 2 && reply.checked == 2 && !reply.failed);
    check(reply.verifying && reply.names[0].kind == CC_NAME_FILE &&
          reply.names[0].state == CC_NAME_RECORDED && reply.names[0].result == CC_NAME_MATCHED);
    check(!strcmp(reply.names[0].leaf, "x") && !strcmp(reply.names[0].destination, "x") &&
          !strcmp(reply.names[0].uuid, source) && reply.names[0].bytes == 3);
    check(run("archive-names", "out", source, "", "1", "1", "--verify", source) < 0);
    check(!reply.kind && !reply.length && !reply.names);
    check(!run("archive-folder", "p", "out", "reserved") && !*output);
    check(reply.kind == CC_MAINT_REVIEW && !strcmp(reply.uuid, uuid) &&
          strlen(reply.snapshot) == 64 && strlen(reply.token) == 64 && !reply.has_links);
    check(access("out/reserved", F_OK) < 0);
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("archive-folder", "p", "out", "reserved") < 0);
    check(!reply.kind && !reply.token[0] && !reply.snapshot[0]);
    job.cancel = NULL;

    struct cc_archive_detail row;
    job.links = tmpfile();
    check(job.links);
    check(!run("archive-manage", "p", "out", "review-relocate", "x", "renamed", "--links"));
    check(!*output && reply.kind == CC_MAINT_REVIEW && reply.placements == 1 &&
          reply.has_links && reply.links == 1 && strlen(reply.token) == 64);
    rewind(job.links);
    check(cc_archive_detail_read(job.links, &row) && row.kind == CC_DETAIL_MAPPING);
    check(!strcmp(row.source, source) && !strcmp(row.path, "x") && !strcmp(row.destination, "x"));
    cc_archive_detail_clear(&row);
    check(fgetc(job.links) == EOF && !fclose(job.links));

    job.links = tmpfile();
    check(job.links && !mkdir("restore", 0700));
    check(!run("restore-check", "out", source, "restore", "x") && !*output);
    check(reply.kind == CC_MAINT_RESTORE && reply.restore.files == 1 && reply.restore.bytes == 3 &&
          reply.has_links && reply.links == 1 && !reply.restore.samples);
    rewind(job.links);
    check(cc_archive_detail_read(job.links, &row) && row.kind == CC_DETAIL_FILE);
    check(!strcmp(row.path, "x") && !strcmp(row.destination, "x") && row.bytes == 3);
    cc_archive_detail_clear(&row);
    check(fgetc(job.links) == EOF && !fclose(job.links));
    job.links = NULL;
    check_empty("restore");
    put("restore/x", "existing");
    check(run("restore-check", "out", source, "restore", "x") < 0 && !*output);
    check(reply.kind == CC_MAINT_RESTORE && !reply.has_links && !reply.token[0] &&
          reply.restore.conflicts == 1 && reply.restore.samples == 1 &&
          !strcmp(reply.restore.examples[0].path, "x"));
    check(!run("archive-inspect", "out") && !*output);
    check(reply.kind == CC_MAINT_INSPECT && reply.inspection.verified == 2 &&
          !reply.inspection.count && !reply.restore.samples);
    check(!run("archive-verify", "out") && !*output && reply.kind == CC_MAINT_VERIFY);
    check(reply.placements == 2 && !strcmp(reply.target, "out") && !*reply.scope);
    check(!run("audit", "out", "x") && !*output && reply.kind == CC_MAINT_AUDIT);
    check(reply.placements == 1 && !strcmp(reply.scope, "x") && !strcmp(reply.uuid, uuid));
    check(run("audit", "out", "missing") < 0 && !reply.kind && !reply.target);
    check(!rename("out/x", "out/absent"));
    check(!run("compare-archive", "p", "out", "0", "0", "--verify") && !*output);
    check(reply.kind == CC_MAINT_COMPARE && reply.comparison.live &&
          reply.comparison.totals[CC_DIFF_LIVE_ACCESS].records == 1 &&
          reply.comparison.totals[CC_DIFF_LIVE_OK].records == 1 &&
          reply.comparison.differences == cc_usage_index_count(job.usage_index));
    check(!rename("out/absent", "out/x"));
    struct cc_archive_difference diff;
    check(cc_archive_difference(job.usage_index, 0, &diff));
    check(diff.category == CC_DIFF_LIVE_ACCESS && diff.bytes == 3 && !strcmp(diff.uuid, source) &&
          !strcmp(diff.destination, "x") && !strcmp(diff.path, "x"));
    char *text = cc_usage_index_row(job.usage_index, 0);
    check(text && strstr(text, "diff\tlive-access\t") && strstr(text, "\tx\tx\t3"));
    free(text);
    check(!cc_archive_difference(job.usage_index, reply.comparison.differences, &diff));
    cc_usage_index_free(job.usage_index);
    job.usage_index = NULL;
    job.cancel = &cancelled;
    check(run("compare-archive", "p", "out", "0", "0") < 0 && !reply.kind && !job.usage_index);
    job.cancel = NULL;

    check(!run("audit-plan", "schedule", "out", "17") && !*output);
    check(reply.kind == CC_MAINT_SAVED);
    check(!run("audit-status", "schedule", "1", "1", "due") && !*output);
    const struct cc_schedule_page *page = &reply.schedule;
    check(reply.kind == CC_MAINT_SCHEDULE && !strcmp(reply.uuid, uuid));
    check(page->count == 2 && page->selected == 2 && page->days == 17 && page->length == 1);
    check(page->rows[0].state == CC_SCHEDULE_DUE && !strcmp(page->rows[0].path, "y"));
    struct cc_schedule_version saved = page->version;
    check(!rename("out/x", "out/absent"));
    check(run("audit-run", "schedule", "out", "all") == 2 && !*output);
    check(reply.kind == CC_MAINT_SAVED && !page->length);
    check(!run("audit-status", "schedule", "0", "100", "attention") && !*output);
    check(page->run.failures == 1 && page->run.checked == 2 && page->length == 1);
    check(page->rows[0].state == CC_SCHEDULE_FAILED && page->rows[0].reason == CC_CHECK_ACCESS &&
          !strcmp(page->rows[0].path, "x") && page->rows[0].bytes == 3);
    check(memcmp(saved.publication, page->version.publication, sizeof(saved.publication)));
    check(!rename("out/absent", "out/x"));
    check(!run("audit-run", "schedule", "out", "path", "x") && !*output);
    check(!run("audit-status", "schedule", "0", "100", "upcoming") && !*output);
    check(page->length == 2 && page->run.mode == CC_SCHEDULE_ONE_PATH && page->run.checked == 1 &&
          page->version.totals[CC_SCHEDULE_VERIFIED] == 2 && page->rows[0].success);
    job.cancel = &cancelled;
    check(run("audit-status", "schedule", "0", "100", "all") < 0);
    check(!reply.kind && !page->rows && !page->length);
    job.cancel = NULL;
    cc_maintenance_clear(&reply);
    job.maintenance = NULL;
    check(!run("archive-names", "out", source, "", "0", "1", "--verify", uuid));
    check(strstr(output, "name\tfile\t") && strstr(output, "\tmatched\npage\t2\t"));
}
