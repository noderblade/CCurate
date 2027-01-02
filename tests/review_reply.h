#include "ccurate/review_reply.h"
#include "ccurate/status.h"

static void test_notes_reply(char *id, char *dest)
{
    struct cc_status result = {0};
    job.status = &result;
    check(!run("status", "p") && !*output && result.name && !result.notes && result.count == 1);
    char revision[37];
    memcpy(revision, result.revision, sizeof(revision));
    check(!run("notes", "p") && !*output && result.notes && !*result.notes &&
          !result.name && !result.sources && !strcmp(result.revision, revision));
    char memo[] = "Notes\t100%\nLine two";
    check(!run("set-notes", "p", memo, "") && !*output && !result.notes);
    check(!run("notes", "p") && !*output && !strcmp(result.notes, memo) &&
          !strcmp(result.revision, revision));
    check(run("set-notes", "p", "other", "") < 0 && !*output && !result.notes);
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("notes", "p") < 0 && !*output && !result.notes && !*result.revision);
    job.cancel = NULL;
    job.status = NULL;
    check(!run("notes", "p") && !strcmp(output, "notes\tNotes%09100%25%0ALine two\n"));
    check(!run("add", "p", id, "copy", dest));
    check(!rename("a.cci", "away.cci"));
    job.status = &result;
    check(!run("notes", "p") && !*output && !strcmp(result.notes, memo) &&
          strlen(result.revision) == 36 && strcmp(result.revision, revision));
    check(!rename("away.cci", "a.cci"));
    job.status = NULL;
    cc_status_clear(&result);
}

static void test_mark_reply(char *id, char *raw)
{
    struct cc_review_reply reply = {0};
    job.review_reply = &reply;
    check(!run("scope", "p", "--mark", "directory", id, "", "input-", "all") && !*output);
    check(reply.kind == CC_REVIEW_MARKS && strlen(reply.snapshot) == 64 &&
          !reply.marks.whole && reply.marks.count == 1 &&
          !strcmp(reply.marks.items[0].uuid, id) && !strcmp(reply.marks.items[0].path, raw));
    check(!run("scope", "p", "--mark", "search", "? path:input-") && !*output &&
          reply.kind == CC_REVIEW_MARKS && reply.marks.count == 1 &&
          !strcmp(reply.marks.items[0].path, raw));
    char omitted[64];
    snprintf(omitted, sizeof(omitted), "%s:copy", id);
    check(run("scope", "p", "--mark", "--except", "1", omitted, "directory", id, "",
              "input-", "all") < 0 && !*output && !reply.kind && !reply.marks.items);
    job.expected = "stale";
    check(run("scope", "p", "--mark", "directory", id, "", "", "all") < 0 && !*output &&
          !reply.kind && !reply.marks.items && !*reply.snapshot);
    job.expected = NULL;
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("scope", "p", "--mark", "directory", id, "", "", "all") < 0 && !*output &&
          !reply.kind && !reply.marks.items);
    job.cancel = NULL;
    cc_review_reply_clear(&reply);
    job.review_reply = NULL;
    /* The CLI keeps escaping reserved bytes even though GTK receives raw paths. */
    char expected[128];
    snprintf(expected, sizeof(expected), "mark\t%s\tinput-%%25%%09%s\n", id,
             strchr(raw, '\xff') ? "%FF" : "");
    check(!run("scope", "p", "--mark", "directory", id, "", "input-", "all") &&
          !strcmp(output, expected));
}

static void test_mark_limit(void)
{
    char id[37];
    check(!mkdir("many", 0700));
    for (unsigned i = 0; i < 512; ++i) {
        char path[40];
        snprintf(path, sizeof(path), "many/bounded-%03u", i);
        put(path, "");
    }
    put("many/extra", "");
    scan(id, "many.cci", "many");
    struct cc_review_reply reply = {0};
    job.review_reply = &reply;
    check(!run("scope", "p", "--mark", "directory", id, "", "bounded-", "all") && !*output);
    check(reply.kind == CC_REVIEW_MARKS && reply.marks.count == 512 && !reply.marks.whole &&
          !strcmp(reply.marks.items[511].path, "bounded-511"));
    check(!run("scope", "p", "--mark", "directory", id, "", "", "all") && !*output);
    check(reply.kind == CC_REVIEW_MARKS && reply.marks.whole && !reply.marks.count &&
          !reply.marks.items && strlen(reply.snapshot) == 64);
    cc_review_reply_clear(&reply);
    job.review_reply = NULL;
    check(!run("scope", "p", "--mark", "directory", id, "", "", "all") &&
          strstr(output, "bounded-511\nwhole\n"));
}

static void test_loss_reply(char *id)
{
    struct cc_review_reply reply = {0};
    FILE *stream = tmpfile();
    check(stream);
    job.review_reply = &reply;
    job.exposure = stream;
    check(!run("exposure", "p", id) && !*output && reply.kind == CC_REVIEW_LOSS);
    const struct cc_loss_review *loss = &reply.loss;
    check(strlen(reply.snapshot) == 64 && loss->total.count == 4 && loss->lost.count == 4 &&
          loss->lost.bytes == 15 && loss->planned.count == 1 && loss->planned.bytes == 4 &&
          loss->outside.bytes == 11 && !loss->reduced.count && !*loss->archive);
    rewind(stream);
    struct cc_loss_row row;
    check(cc_loss_read(stream, &row) && !strcmp(row.uuid, id) && !row.reduced &&
          row.archive == CC_LOSS_UNKNOWN);
    free(row.path);
    off_t mark = ftello(stream);
    char *text = NULL;
    size_t length = 0;
    FILE *out = open_memstream(&text, &length);
    check(out && cc_loss_export(stream, out, loss) && !fclose(out) && ftello(stream) == mark);
    for (int i = 1; i < 4; ++i) {
        check(cc_loss_read(stream, &row));
        free(row.path);
    }
    check(!cc_loss_read(stream, &row));
    job.review_reply = NULL;
    job.exposure = NULL;
    check(!run("exposure", "p", "--details", "0", "100", id));
    const char *summary = strstr(output, "total\t");
    check(summary && strlen(output) == length && !strncmp(text, summary, strlen(summary)) &&
          !strncmp(text + strlen(summary), output, (size_t)(summary - output)));
    free(text);
    check(!ftruncate(fileno(stream), mark));
    out = tmpfile();
    check(out && !cc_loss_export(stream, out, loss) && !fclose(out));
    check(!fclose(stream));
    job.review_reply = &reply;
    check(run("exposure", "p", "invalid") < 0 && !*output && !reply.kind);
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("exposure", "p", id) < 0 && !*output && !reply.kind);
    job.cancel = NULL;
    job.review_reply = NULL;
    cc_review_reply_clear(&reply);
}

static void test_review_reply(void)
{
    char id[37];
    check(!mkdir("reviews", 0700) && !chdir("reviews") && !mkdir("a", 0700));
#ifdef __linux__
    char raw[] = "input-%\t\xff";
    char dest[] = "planned-\xfe\n";
#else
    char raw[] = "input-%\t";
    char dest[] = "planned-\n";
#endif
    check(!chdir("a"));
    put(raw, "test");
    put("copy", "test");
    put("a b", "other");
    put("a\tb", "two");
    put("a\\x09b", "one");
    put("empty", "");
    check(!chdir("..") && !run("init", "p", "Reviews"));
    scan(id, "a.cci", "a");
    test_mark_reply(id, raw);
    test_notes_reply(id, dest);
    test_loss_reply(id);
    struct cc_review_reply reply = {0};
    job.review_reply = &reply;
    check(!run("impact-move", "p", dest, "folder/child"));
    check(!*output && reply.kind == CC_REVIEW_EDIT && reply.edit.count == 1 &&
          reply.edit.parents == 2 && reply.edit.before == 4 && reply.edit.after == 4 &&
          !strcmp(reply.edit.parent[0].path, "") && !strcmp(reply.edit.parent[1].path, "folder") &&
          reply.edit.parent[1].before == 0 && reply.edit.parent[1].after == 4);
    check(!run("impact-remove", "p", dest) && !*output && reply.kind == CC_REVIEW_EDIT &&
          reply.edit.count == 1 && reply.edit.before == 4 && !reply.edit.after);
    check(run("impact-move", "p", "unavailable", "moved") < 0 && reply.kind == CC_REVIEW_NONE);
    check(!run("report", "p", "preview", "--paths", id, raw, "empty") && !*output);
    check(reply.kind == CC_REVIEW_REPORT && strlen(reply.snapshot) == 64 &&
          !reply.report.usage && reply.report.count == 2 && reply.report.files == 2 &&
          reply.report.empty == 1 && reply.report.covered_bytes == 4 &&
          !strcmp(reply.report.examples[1].uuid, id) && !strcmp(reply.report.examples[1].path, raw));
    check(!run("report", "p", "preview", "--usage", id, "", "folder", "logical", "all", "", "") &&
          !*output);
    check(reply.kind == CC_REVIEW_REPORT && reply.report.usage && reply.report.count == 5 &&
          reply.report.empty == 1 && reply.report.sources == 1 && reply.report.files == 6 &&
          reply.report.logical == 19 && reply.report.bytes == 15 && reply.report.covered_bytes == 4);
    check(run("report", "p", "preview", "--paths", id, raw, "missing") < 0 &&
          reply.kind == CC_REVIEW_NONE && !reply.report.count && !*output);
    check(!run("scope", "p", "--analysis", "similarity", id, raw, id, "empty") && !*output);
    check(reply.kind == CC_REVIEW_MANUAL && strlen(reply.manual.token) == 64 &&
          reply.manual.files == 2 && reply.manual.bytes == 4 && reply.manual.readable == 1 &&
          !reply.manual.offline && !reply.manual.incomplete);
    job.review_reply = NULL;
    char expected[128];
    snprintf(expected, sizeof(expected), "manual\t2\t4\t0\t0\t1\t%s\n", reply.manual.token);
    check(!run("scope", "p", "--analysis", "similarity", id, raw, id, "empty") &&
          !strcmp(expected, output));
    job.review_reply = &reply;
    check(!run("impact-mixed", "p", id, raw, "request\t", id, "a b", "unique",
               id, "empty", "emptied") && !*output);
    const struct cc_batch_impact *impact = &reply.impact;
    check(reply.kind == CC_REVIEW_BATCH && impact->added == 2 && impact->total == 9 &&
          impact->extra == 5 && impact->empty == 1 && impact->duplicates == 1 &&
          impact->logical == 9 && impact->distinct == 9 && impact->overlap == 4 &&
          impact->length == 1 && impact->notices[0].planned &&
          !strcmp(impact->notices[0].path, raw) && !strcmp(impact->notices[0].existing, dest) &&
          !strcmp(impact->notices[0].requested, "request\t"));
    check(!run("preview-eligible", "p", "1", "1", id, raw, "one", id, "copy", "two") && !*output);
    check(reply.kind == CC_REVIEW_BATCH && impact->length == 1 && impact->offset == 1 &&
          impact->duplicates == 2 && impact->overlap == 4 &&
          !strcmp(impact->notices[0].requested, "two"));
    check(run("impact-mixed", "p", id, "a\tb", dest) < 0 && !*output);
    check(reply.kind == CC_REVIEW_CONFLICTS && impact->collisions == 1 && !impact->length);
    const struct cc_review_side *pair = impact->conflicts[0].side;
    check(pair[0].planned != pair[1].planned && !strcmp(pair[0].dest, dest) &&
          !strcmp(pair[1].dest, dest) && !strcmp(pair[pair[0].planned].path, "a\tb"));
    job.expected = "stale";
    check(run("impact-mixed", "p", id, "a\tb", dest) < 0 && !*output &&
          reply.kind == CC_REVIEW_NONE && !impact->conflicts && !*reply.snapshot);
    job.expected = NULL;
    atomic_int cancelled = 1;
    job.cancel = &cancelled;
    check(run("impact-mixed", "p", id, "a\tb", dest) < 0 && !*output && !reply.kind);
    check(run("scope", "p", "--analysis", "quality", id, raw) < 0 && !*output && !reply.kind);
    check(run("report", "p", "preview", "--paths", id, raw) < 0 && !*output && !reply.kind);
    job.cancel = NULL;
    cc_review_reply_clear(&reply);
    job.review_reply = NULL;
    test_mark_limit();
    check(!chdir(".."));
}
