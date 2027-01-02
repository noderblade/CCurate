#include "ccurate/decision_reply.h"

static void test_decision_reply(void)
{
    check(!mkdir("decisions", 0700) && !chdir("decisions") && !mkdir("a", 0700));
#ifdef __linux__
    char raw[] = "0\tname\xff";
#else
    char raw[] = "0\tname";
#endif
    for (int i = 0; i < 105; i++) {
        char path[40];
        if (i)
            snprintf(path, sizeof(path), "a/copy-%03d", i);
        else
            snprintf(path, sizeof(path), "a/%s", raw);
        FILE *f = fopen(path, "wb");
        check(f && fputs("same", f) >= 0 && !fclose(f));
    }
    check(!run("init", "project", "Decisions"));
    check(!run("scan", "project", "a.cci", "a", "One", ""));
    char uuid[37], snapshot[65];
    memcpy(uuid, output, 36);
    uuid[36] = 0;
    get_snapshot(snapshot);
    struct cc_decision_reply reply = {0};
    job.decisions = &reply;
    check(!run("labels", "project") && !*output && !reply.count && reply.goal == CC_GOAL_ALL);
    job.decisions = NULL;
    check(!run("set-goal", "project", "decide"));
    check(!run("review", "project", uuid, raw, "on"));
    check(!run("tag", "project", uuid, raw, "path", "Copies", "on"));
    check(!run("tag", "project", uuid, raw, "content", "Copies", "on"));
    check(!run("collection", "project", uuid, raw, "path", "Set: one", "on"));
    check(!run("labels", "project"));
    check(!strcmp(output, "goal\tdecide\ntag\tCopies\ncollection\tSet: one\n"));
    job.decisions = &reply;
    check(!run("decisions", "project", uuid, raw) && !*output && reply.reviewed && !reply.rejected);
    check(reply.count == 3 && reply.goal == CC_GOAL_DECIDE);
    const struct cc_label_ref *labels = reply.labels.data;
    const char *names = reply.names.data;
    check(!labels[0].content && labels[1].content && labels[0].kind == CC_TAG);
    check(!strcmp(names + labels[1].name, "Copies"));
    check(!labels[2].content && labels[2].kind == CC_COLLECTION);
    check(!strcmp(names + labels[2].name, "Set: one"));
    check(!run("labels", "project") && !*output && reply.count == 2 && !reply.reviewed);
    check(!run("members", "project", "tag", "Copies", "0", "101") && !*output);
    check(!reply.count && reply.length == 101 && !strcmp(reply.members[0].uuid, uuid));
    check(reply.members[0].bytes == 4 && !strcmp(reply.members[0].path, raw));
    check(!run("members", "project", "tag", "Copies", "101", "101") && reply.length == 4);
    check(run("members", "project", "tag", "Copies", "0", "102") && !reply.length);
    check(!run("members", "project", "collection", "Set: one", "0", "1"));
    check(reply.length == 1 && !strcmp(reply.members[0].path, raw));
    job.expected = snapshot;
    check(run("labels", "project") && !reply.count && !reply.length);
    job.expected = NULL;
    check(!run("labels", "project") && reply.count == 2);
    atomic_int cancel = 1;
    job.cancel = &cancel;
    check(run("labels", "project") && !reply.count && !reply.names.data);
    job.cancel = NULL;
    check(!run("labels", "project") && reply.count == 2);
    cc_decision_reply_clear(&reply);
    job.decisions = NULL;
    check(!chdir(".."));
}
