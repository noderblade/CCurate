/* Included by session.c to exercise private checkpoints and real executions. */
#include "../engine/project/job.h"
#include "ccurate/queue.h"
#include <signal.h>
#include <sys/wait.h>

static void check_history(const struct cc_local_job *cache, const char *expected)
{
    size_t size = 0;
    char *result = NULL;
    struct cc_job reader = {.output = open_memstream(&result, &size)};
    check(reader.output);
    cc_active_job = &reader;
    int rc = cc_job_details(cache->target->file, cache->project, 0, 0, CC_JOB_TOTALS, &error);
    cc_active_job = NULL;
    check(!fclose(reader.output));
    check(expected ? !rc && strstr(result, expected) : rc < 0);
    free(result);
}

static void test_history_journal(void)
{
    const struct cc_target target = {.root = "/archive", .file = "/project"};
    struct cc_project p = {.n = 5000, .approved = true, .planned_bytes = 5000};
    check(!cc_uuid(p.archive, &error) && !cc_uuid(p.revision, &error));
    p.items = calloc(p.n, sizeof(*p.items));
    check(p.items);
    for (size_t i = 0; i < p.n; ++i) {
        p.items[i].kind = CC_FILE;
        p.items[i].n_facts = 1;
        p.items[i].key.size = 1;
    }
    struct cc_local_job cache = {.directory = -1, .project = &p, .target = &target};
    struct cc_wait waits[] = {{.reason = CC_DONOR_IO}, {.reason = CC_DONOR_LOCKED},
                              {.reason = CC_DONOR_ACCESS}};
    struct cc_checkpoint c = {.phase = CC_COPYING, .map = calloc(p.n / 4, 1), .waits = waits};
    check(c.map);
    cc_save_checkpoint(&cache, &c);
    struct stat base, updated;
    check(!cache.failed && !fstat(cache.journal, &base));
    /* Bound writes per observation, including the first compaction. */
    for (size_t i = 0; i < 1100; ++i) {
        c.row = i;
        c.supplied = i % 2;
        c.map[i / 4] |= CC_FINISHED << (2 * (i % 4));
        if (c.supplied) {
            ++c.copied;
            ++c.copied_bytes;
        } else {
            ++c.reused;
            ++c.reused_bytes;
        }
        cc_save_checkpoint(&cache, &c);
        check(!cache.failed && !fstat(cache.journal, &updated));
        check(updated.st_size <= base.st_size + 65536);
        if (!i)
            check(base.st_ino == updated.st_ino && updated.st_size == base.st_size + 64);
    }
    check_history(&cache, "\tcopying\t5000\t5000\t550\t550\t550\t550\t0\n");
    /* An isolated short tail cannot advance a count. A subsequent append
     * must compact it away. Corrupted complete entries fail closed. */
    check(write(cache.journal, "tail", 4) == 4);
    check_history(&cache, "states\t1100\t1100\t0\t0\t3900\t3900\t0\t0");
    for (size_t i = 1100; i < 1102; ++i) {
        c.row = i;
        ++c.n_waits;
        c.map[i / 4] |= CC_NEED_SOURCE << (2 * (i % 4));
        cc_save_checkpoint(&cache, &c);
    }
    check(cache.tail == 64);
    check_history(&cache, "states\t1100\t1100\t2\t2\t3898\t3898\t0\t0");
    int fd = openat(cache.directory, cache.name, O_RDWR);
    unsigned char byte;
    check(fd >= 0 && pread(fd, &byte, 1, base.st_size) == 1);
    byte ^= 1;
    check(pwrite(fd, &byte, 1, base.st_size) == 1 && !close(fd));
    check_history(&cache, NULL);
    /* A foreign hard link prevents both appending and replacing the file.
     * Even in the same second a final checkpoint must retry after recovery. */
    int dir = dup(cache.directory);
    check(dir >= 0 && !linkat(dir, cache.name, dir, "blocked", 0));
    c.row = 1102;
    ++c.n_waits;
    c.map[c.row / 4] |= CC_NEED_SOURCE << (2 * (c.row % 4));
    cc_save_checkpoint(&cache, &c);
    check(cache.failed && cache.directory < 0);
    check(!unlinkat(dir, "blocked", 0) && !close(dir));
    c.phase = CC_PAUSED;
    cc_save_checkpoint(&cache, &c);
    check(!cache.failed && cache.directory < 0);
    check_history(&cache, "states\t1100\t1100\t3\t3\t3897\t3897\t0\t0");
    free(c.map);
    free(p.items);
}

static void stop_transfer(void *context, const char *line)
{
    int reason = *(int *)context;
    if (!reason && strstr(line, "Verifying output 100 of 100"))
        raise(SIGKILL);
    if (reason && strstr(line, "Verifying output 1 of 100"))
        cc_cancelled = reason;
}

static void test_job_history(void)
{
    check(!mkdir("history-jobs", 0700) && !chdir("history-jobs"));
    test_history_journal();
    check(!mkdir("a", 0700) && !mkdir("b", 0700) && !mkdir("out", 0700));
    char paths[98][16], a[37], b[37];
    char *args[4 + 2 * 98] = {"ccurate", "add", "p", a};
    for (size_t i = 0; i < 98; ++i) {
        snprintf(paths[i], sizeof(paths[i]), "a/%02zu", i);
        put(paths[i], paths[i] + 2);
        args[4 + 2 * i] = args[5 + 2 * i] = paths[i] + 2;
    }
    put("b/first", "y");
    put("b/last", "z");
    check(!run("init", "p", "Recovery"));
    scan(a, "a.cci", "a");
    scan(b, "b.cci", "b");
    check(!invoke(200, args));
    check(!run("add", "p", b, "first", "first", "last", "last"));
    check(!run("unbind", "p", b));
    check(!run("approve", "p"));
    check(!run("preflight", "p", "out"));
    int reason = 0;
    job.context = &reason;
    job.progress = stop_transfer;
    pid_t pid = fork();
    check(pid >= 0);
    if (!pid) {
        run("execute", "p", "out");
        _exit(1);
    }
    int status;
    check(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    check(!close(review.fd));
    review.fd = -1;
    check(!rename("out", "offline"));
    check(!run("job-progress", "p", "--states"));
    check(strstr(output, "\tincomplete\t100\t198\t98\t196\t0\t0\t0\n"));
    check(strstr(output, "states\t98\t196\t1\t1\t1\t1\t0\t0"));
    check(!run("job-progress", "p", "0", "2"));
    check(strstr(output, "unfinished\tfirst\t1\tSource offline") && strstr(output, "\tfirst\n"));
    struct cc_queue_reply page = {0};
    job.queue = &page;
    check(!run("job-progress", "p", "0", "2", "--states") && !*output);
    check(page.local && page.same && page.has_states && page.length == 2);
    check(page.planned.count == 100 && page.copied.bytes == 196 && page.states[1].count == 1);
    check(!strcmp(page.rows[0].dest, "first") && !strcmp(page.rows[0].path, "first"));
    check(!strcmp(page.rows[0].supplier, b) && page.rows[0].count == 1 &&
          !strcmp(page.rows[0].eligible[0], b));
    check(!run("job-progress", "p", "1", "1") && !*output && !page.has_states);
    check(page.length == 1 && !strcmp(page.rows[0].dest, "last"));
    check(run("job-status", "p", "out") < 0 && !page.rows && !page.local);
    check(!rename("offline", "out"));
    check(!run("job-status", "p", "out", "0", "1") && !*output);
    check(page.connected && page.length == 1 && page.states[1].count == 98 &&
          page.states[2].count == 2 && page.sources == 1 && !strcmp(page.suppliers[0].uuid, b));
    check(page.rows[0].count == 1 && !strcmp(page.rows[0].eligible[0], b));
    check(!run("job-status", "p", "out", "2", "1") && page.connected && !page.rows);
    cc_queue_clear(&page);
    job.queue = NULL;
    for (reason = CC_STOP_PAUSE; reason <= CC_STOP_CANCEL; ++reason) {
        check(!run("preflight", "p", "out"));
        check(run("execute", "p", "out") < 0 && cc_cancelled == reason);
        check(strstr(error.message, reason == CC_STOP_PAUSE ? "Copy paused" : "Copy cancelled"));
        cc_cancelled = 0;
        check(!close(review.fd));
        review.fd = -1;
        check(!run("job-progress", "p", "--states"));
        check(strstr(output, reason == CC_STOP_PAUSE ? "\tpaused\t" : "\tcancelled\t"));
        check(strstr(output, "states\t98\t196\t"));
    }
    job.progress = NULL;
    job.context = NULL;
    check(!run("preflight", "p", "out"));
    check(run("execute", "p", "out") == 2);
    check(!close(review.fd));
    review.fd = -1;
    check(!run("job-progress", "p", "--states"));
    check(strstr(output, "\twaiting\t100\t198\t98\t196\t0\t0\t0\n"));
    check(strstr(output, "states\t98\t196\t2\t2\t0\t0\t0\t0"));
    check(!run("bind", "p", b, "b"));
    check(!run("preflight", "p", "out"));
    check(!run("execute", "p", "out") && !close(review.fd));
    review.fd = -1;
    check(!run("job-progress", "p", "--states"));
    check(strstr(output, "\trecorded\t100\t198\t100\t198\t0\t0\t0\n"));
    job.queue = &page;
    check(!run("job-progress", "p", "0", "100", "--states") && !*output);
    check(page.local && page.same && !page.length && page.states[0].count == 100);
    check(!run("job-status", "p", "out") && !*output);
    check(page.connected && page.states[1].count == 100 && !page.length && !page.sources);
    cc_queue_clear(&page);
    job.queue = NULL;
    check(!run("verify-migration", "p", "out"));
    check(!chdir(".."));
    puts("Bounded checkpoint replay, crash, pause, cancellation and retry passed");
}
