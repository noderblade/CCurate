#include "ccurate/plan_check.h"

static void test_plan_validation(const char *uuid, const char *draft)
{
    struct cc_plan_check result = {0};
    job.plan_check = &result;
    job.expected = draft;
    check(!run("validate", "project") && !*output && !strcmp(result.snapshot, draft));
    check(result.validation && result.ok == 1 && !result.bad && result.paths == 1);
    check(result.count == 1 && !strcmp(result.sources[0].uuid, uuid));
    check(result.sources[0].chosen == 1 && result.sources[0].available == 1);
    check(!result.sources[0].missing && result.sources[0].online);
    atomic_int cancel = 1;
    job.cancel = &cancel;
    check(run("validate", "project") && !*result.snapshot && !result.sources);
    job.cancel = NULL;
    job.expected = "outdated";
    check(run("validate", "project") && !*result.snapshot);
    job.expected = NULL;
    check(!rename("index.cci", "temporarily-offline.cci"));
    check(run("validate", "project") && !*output && !result.validation);
    check(result.count == 1 && result.sources[0].missing && !strcmp(result.sources[0].uuid, uuid));
    check(!rename("temporarily-offline.cci", "index.cci"));
    cc_plan_check_clear(&result);
    job.plan_check = NULL;
    check(!run("validate", "project") && strstr(output, "validation\t1\t0\t"));
    check(strstr(output, "dependency\t") && strstr(output, uuid));
}

static void test_migration_totals(void)
{
    struct cc_plan_check result = {0};
    char snapshot[65];
    const char *old = job.expected;
    job.expected = NULL;
    get_snapshot(snapshot);
    job.expected = snapshot;
    job.plan_check = &result;
    job.issues = tmpfile();
    check(job.issues);
    check(!run("verify-migration", "project", "target") && !*output && result.migration);
    check(!strcmp(snapshot, result.snapshot) && result.totals.expected == 1);
    check(result.totals.verified == 1 && result.totals.verified_bytes == 14);
    FILE *extra = fopen("target/extra\tfile", "wb");
    check(extra && fputs("extra", extra) >= 0 && !fclose(extra));
    check(run("verify-migration", "project", "target") == 2 && result.migration);
    check(result.totals.unexpected == 1 && result.totals.unexpected_bytes == 5);
    check(ftell(job.issues) > 0 && !fclose(job.issues) && !unlink("target/extra\tfile"));
    job.issues = NULL;
    job.expected = "outdated";
    check(run("verify-migration", "project", "target") && !result.migration);
    check(!*result.snapshot && !result.totals.verified);
    job.expected = NULL;
    cc_plan_check_clear(&result);
    job.plan_check = NULL;
    check(!run("verify-migration", "project", "target"));
    check(strstr(output, "expected\t1\t14\nverified\t1\t14\n"));
    job.expected = old;
}
