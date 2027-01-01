/* Included by session.c. The desktop sees raw paths and bytes even when
 * the public CLI must escape them in a one-line record. */
#include "ccurate/inspection.h"

static void test_inspection(void)
{
    check(!mkdir("inspector", 0700) && !chdir("inspector") && !mkdir("a", 0700));
#ifdef __linux__
    char name[] = "raw%\t\xff";
#else
    char name[] = "raw%\t";
#endif
    char path[64];
    snprintf(path, sizeof(path), "a/%s", name);
    const unsigned char bytes[] = {'a', 0, 'b', '\t', '\n', '%', 255};
    for (int i = 0; i < 2; ++i) {
        FILE *file = fopen(i ? "a/alias" : path, "wb");
        check(file && fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes) && !fclose(file));
    }
    check(!symlink(name, "a/link"));
    char id[37];
    check(!run("init", "p", "Inspector"));
    scan(id, "a.cci", "a");
    check(!run("add", "p", id, name, "destination"));
    check(!run("approve", "p"));
    check(!run("hex", "p", id, name, "1"));
    check(!strcmp(output, "bytes\t7\t1\tsame-attributes\t0062090a25ff\n"));
    check(!run("locations", "p", id, name, "0", "2", "--inspect", "name"));
    check(strstr(output, "raw%25%09") && strstr(output, "planned\tdestination\t"));
    struct cc_location locations[2] = {0};
    struct cc_inspection reply = {.capacity = 2, .items = locations};
    job.inspection = &reply;
    check(!run("locations", "p", id, name, "0", "2", "--inspect", "name"));
    check(!*output && reply.paths == 2 && reply.length == 2 && reply.sources == 1);
    check(reply.file.verified && reply.file.key.size == sizeof(bytes) && reply.header_scope);
    check(!strcmp(reply.file.path, name) && !strcmp(reply.items[0].path, "alias"));
    check(!strcmp(locations[1].uuid, id) && !strcmp(locations[1].path, name));
    check(reply.planned && reply.approved && !strcmp(reply.destination, "destination"));
    check(!strcmp(reply.original, name) && !strcmp(reply.owner, id));
    check(!run("locations", "p", id, name, "1", "1", "--details", "-name"));
    check(!*output && reply.offset == 1 && reply.length == 1 && !reply.destination);
    check(!strcmp(locations[0].path, "alias") && !locations[1].path);
    check(!run("locations", "p", id, "link", "0", "1", "--inspect"));
    check(!*output && reply.file.kind == CC_LINK && reply.attributes);
    check(!reply.fields[0].name_size && reply.fields[0].size == strlen(name));
    check(!memcmp(reply.fields[0].data, name, strlen(name)));
    check(!run("live-path", "p", id, name));
    char *full = realpath(path, NULL);
    check(!*output && full && reply.live_path && !strcmp(reply.live_path, full));
    free(full);
    check(!run("hex", "p", id, name, "1"));
    check(!*output && reply.range && !reply.live_path && !reply.file.path && !reply.length);
    check(!reply.changed && reply.offset == 1 && reply.count == sizeof(bytes) - 1);
    check(!memcmp(reply.bytes, bytes + 1, reply.count));
    check(run("hex", "p", id, name, "7") < 0 && !reply.range && !reply.count);
    reply.capacity = 1;
    check(run("locations", "p", id, name, "0", "2", "--inspect") < 0);
    check(!reply.length && !reply.file.path && !locations[0].path && !reply.paths);
    check(!run("locations", "p", id, name, "0", "1", "--inspect"));
    atomic_int stop = 1;
    job.cancel = &stop;
    check(run("locations", "p", id, name, "0", "1", "--inspect") < 0);
    job.cancel = NULL;
    check(!reply.file.path && !locations[0].path && !reply.length && !reply.destination);
    cc_inspection_clear(&reply);
    job.inspection = NULL;
    check(!chdir(".."));
}
