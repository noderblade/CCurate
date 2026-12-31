/* Standalone integration suite. Run in an isolated temporary directory. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../engine/transfer/internal.h"
#include "ccurate/transfer.h"
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static struct cc_error error;
#define check(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d %s: %s (%s)\n", __LINE__, #expr, error.message,               \
                    strerror(errno));                                                              \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static int remove_file(const char *path, const struct stat *s, int kind, struct FTW *info)
{
    (void)s;
    (void)kind;
    (void)info;
    return remove(path);
}

static void file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    check(f && fputs(text, f) >= 0 && !fclose(f));
}

static struct cc_origin origin(char *id, char *root, char *path, unsigned mode, bool directory)
{
    struct cc_origin o = {.label = root, .root = root, .live = root, .eligible = true};
    strcpy(o.uuid, id);
    o.entry.path = path;
    o.entry.mode = mode;
    o.entry.kind = directory ? CC_DIR : CC_FILE;
    o.entry.mtime_ns = 1011111111000000000;
    o.entry.atime_ns = 1011111111000000000;
    /* Match scanner ownership, including when a new file inherits its
     * parent directory's group rather than the process's primary group. */
    char *name = cc_join(root, path);
    struct stat st;
    check(name && !stat(name, &st));
    o.entry.uid = st.st_uid;
    o.entry.gid = st.st_gid;
    if (!directory) {
        int fd = open(name, O_RDONLY);
        check(fd >= 0 && !cc_hash_fd(fd, &o.entry.key, &error));
        o.entry.verified = true;
        close(fd);
    }
    free(name);
    return o;
}

static void corrupt(const char *path, off_t pos)
{
    int fd = open(path, O_RDWR);
    unsigned char b;
    check(fd >= 0 && pread(fd, &b, 1, pos) == 1);
    b ^= 1;
    check(pwrite(fd, &b, 1, pos) == 1 && !close(fd));
}

static void publication_recovery(struct cc_placement *p, bool linked)
{
    const char *target = linked ? "linked" : "prepared";
    check(!mkdir(target, 0700));
    struct cc_book book;
    check(!cc_book_open(&book, target, true, &error) && !cc_book_create(&book, &error));
    size_t id;
    check(!cc_intent(&book, p, &id, &error));
    char name[37];
    int stage = cc_stage(book.control, name, &error);
    check(stage >= 0);
    check(!cc_metadata(stage, &p->origins->entry, true, &error));
    check(!cc_sync(stage) && !cc_sync(book.control));
    check(!cc_ready(&book, id, 1, name, &error));
    if (linked) {
        check(!linkat(book.control, name, book.root, p->dest, 0));
        check(!cc_sync(book.root));
    }
    close(stage);
    cc_book_close(&book);
    p->origins->live = NULL;
    check(!cc_archive_verify(target, false, &error));
    check(cc_archive_verify(target, true, &error) < 0);
    check(!cc_execute(target, p, 1, &error));
    check(!cc_archive_verify(target, true, &error));
    p->origins->live = "a";
}

static void scoped_operations(char *a, char *b)
{
    check(!mkdir("a/day", 0700) && !mkdir("a/days", 0700) && !mkdir("b/day", 0700));
    check(!mkdir("scope", 0700) && !mkdir("subset", 0700) && !mkdir("single", 0700));
    file("a/day/one", "group");
    file("a/day/two", "group");
    file("a/days/other", "group");
    file("b/day/copy", "group");
    file("a/days/unrelated", "other");
    struct cc_origin shared[] = {
        origin(b, "b", "day/copy", 0600, false),
        origin(a, "a", "day/one", 0640, false),
        origin(a, "a", "day/two", 0644, false),
        origin(a, "a", "days/other", 0600, false),
    };
    struct cc_origin other = origin(a, "a", "days/unrelated", 0600, false);
    struct cc_origin dir = origin(a, "a", "day", 0700, true);
    struct cc_placement plan[] = {
        {"photos/pick", shared, 4}, {"photos2/unrelated", &other, 1}, {"photos", &dir, 1}};
    check(!cc_execute("scope", plan, 3, &error));
    check(!cc_archive_verify("scope", true, &error));
    corrupt("scope/photos2/unrelated", 1);
    check(cc_archive_verify("scope", true, &error) < 0);
    check(cc_audit_scope("scope", "photos2", &error) < 0);
    check(!cc_audit_scope("scope", "photos", &error));
    check(!cc_audit_scope("scope", "photos/pick", &error));
    check(cc_audit_scope("scope", "photo", &error) < 0);
    check(cc_audit_scope("scope", "photos/../photos2", &error) < 0);
    check(cc_audit_scope("scope", "", &error) < 0);
    check(cc_audit_scope("scope", ".ccurate", &error) < 0);
    check(cc_restore_check("scope", a, "subset", &error) < 0);
    check(cc_restore_scope("scope", a, "da", "subset", false, &error) < 0);
    check(cc_restore_scope("scope", a, "../day", "subset", true, &error) < 0);
    check(cc_restore_scope("scope", a, "", "subset", true, &error) < 0);
    check(cc_restore_scope("scope", a, "day", "a", false, &error) < 0);
    check(cc_restore_scope("scope", a, "day", "scope", false, &error) < 0);
    check(!cc_restore_scope("scope", a, "day", "subset", false, &error));
    check(access("subset/day", F_OK) && errno == ENOENT);
    check(!cc_restore_scope("scope", a, "day", "subset", true, &error));
    check(!access("subset/day/one", F_OK) && !access("subset/day/two", F_OK));
    check(access("subset/day/copy", F_OK) && errno == ENOENT);
    check(access("subset/days", F_OK) && errno == ENOENT);
    check(!cc_restore_scope("scope", a, "day/two", "single", true, &error));
    check(!access("single/day/two", F_OK));
    check(access("single/day/one", F_OK) && errno == ENOENT);
    check(cc_restore_scope("scope", a, "day/two", "single", true, &error) < 0);
}

struct binding_probe {
    char uuid[37];
    unsigned calls;
    bool reject;
    bool swap;
};

static int record_binding(const char *uuid, void *ctx, struct cc_error *err)
{
    struct binding_probe *probe = ctx;
    check(strlen(uuid) == 36);
    probe->calls++;
    memcpy(probe->uuid, uuid, 37);
    /* Even a callback that fails to persist the project sees a durable
     * empty ledger, with no file or directory created by this execution. */
    check(!access("bound/.ccurate/archive.ccr", F_OK));
    check(access("bound/zero", F_OK) && errno == ENOENT);
    int fd = open("bound", O_RDONLY | O_DIRECTORY);
    check(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) < 0);
    close(fd);
    if (probe->swap) {
        check(!rename("bound", "prior") && !mkdir("bound", 0700));
    }
    return probe->reject ? cc_fail(err, "Cannot store project binding") : 0;
}

static void bound_execution(struct cc_placement *p)
{
    check(!mkdir("bound", 0700) && !mkdir("substitute", 0700));
    int pin = open("bound", O_RDONLY | O_DIRECTORY);
    check(pin >= 0);
    struct binding_probe probe = {.reject = true};
    check(cc_execute_bound("substitute", p, 1, "", pin, record_binding, &probe, &error) < 0);
    check(!probe.calls && access("substitute/.ccurate", F_OK));
    check(cc_execute_bound("bound", p, 1, "wrong", pin, record_binding, &probe, &error) < 0);
    check(!probe.calls && access("bound/.ccurate", F_OK));
    check(cc_execute_bound("bound", p, 1, "", pin, record_binding, &probe, &error) < 0);
    char id[37];
    check(probe.calls == 1 && !cc_archive_identity("bound", id, &error));
    check(!strcmp(probe.uuid, id) && access("bound/zero", F_OK));
    probe.reject = false;
    check(cc_execute_bound("bound", p, 1, "", pin, record_binding, &probe, &error) < 0);
    check(cc_execute_bound("bound", p, 1, "wrong", pin, record_binding, &probe, &error) < 0);
    check(probe.calls == 1 && access("bound/zero", F_OK));
    probe.swap = true;
    check(cc_execute_bound("bound", p, 1, id, pin, record_binding, &probe, &error) < 0);
    check(probe.calls == 2 && access("bound/.ccurate", F_OK) && access("prior/zero", F_OK));
    check(!rename("bound", "other") && !rename("prior", "bound"));
    probe.swap = false;
    check(!cc_execute_bound("bound", p, 1, id, pin, record_binding, &probe, &error));
    check(probe.calls == 3 && !access("bound/zero", F_OK));
    close(pin);
}

static void waiting_donor(struct cc_placement *p)
{
    check(!mkdir("wait", 0700));
    struct cc_key expected = p->origins[0].entry.key;
    for (size_t i = 0; i < p->count; i++) {
        p->origins[i].entry.key.sha512[0] ^= 1;
    }
    check(cc_execute("wait", p, 1, &error) == 2);
    struct cc_book book;
    check(!cc_book_open(&book, "wait", false, &error));
    check(!book.count && !book.sequence);
    cc_book_close(&book);
    for (size_t i = 0; i < p->count; i++) {
        p->origins[i].entry.key = expected;
        p->origins[i].observed_change = false;
    }
    struct cc_placement replacement = {p->dest, p->origins + 1, 1};
    check(!cc_execute("wait", &replacement, 1, &error));
    check(!cc_archive_verify("wait", true, &error));
}

int main(void)
{
    char temp[] = "/tmp/ccurate-transfer-XXXXXX";
    char a[37], b[37];
    check(mkdtemp(temp) && !chdir(temp));
    check(!mkdir("a", 0700) && !mkdir("b", 0700) && !mkdir("target", 0700) &&
          !mkdir("restore", 0700) && !mkdir("a/empty", 0700));
    check(!cc_uuid(a, &error) && !cc_uuid(b, &error));
    file("a/picture", "picture bytes");
    file("a/alias", "picture bytes");
    file("a/zero", "");
    file("b/other", "picture bytes");
    struct cc_origin candidates[] = {
        origin(a, "a", "picture", 0640, false),
        origin(b, "b", "other", 0600, false),
        origin(a, "a", "alias", 0644, false),
    };
    candidates[1].label = "=1,\"<script>&\nŁódź";
    candidates[2].eligible = false;
    struct cc_origin zero = origin(a, "a", "zero", 0600, false);
    struct cc_origin dir = origin(a, "a", "empty", 0700, true);
    struct cc_placement plan[] = {
        {"photos/selected", candidates, 3}, {"zero", &zero, 1}, {"empty", &dir, 1}};
    bound_execution(&plan[1]);
    waiting_donor(plan);
    publication_recovery(&plan[1], false);
    publication_recovery(&plan[1], true);
    char identity[37], previous[37];
    check(cc_archive_identity("target", identity, &error) == 1 && !*identity);
    check(!cc_preflight("target", plan, 3, &error));
    check(access("target/.ccurate", F_OK) && errno == ENOENT);
    int lock = open("target", O_RDONLY | O_DIRECTORY);
    check(lock >= 0 && !flock(lock, LOCK_EX | LOCK_NB));
    check(cc_execute("target", plan, 3, &error) < 0);
    close(lock);
    check(!symlink("../a", "target/photos"));
    check(cc_execute("target", plan, 3, &error) < 0 && !unlink("target/photos"));
    check(cc_preflight("a", plan, 3, &error) < 0);
    file("target/unrelated1", "same");
    file("target/unrelated2", "same");
    check(cc_execute("target", plan, 3, &error) < 0);
    check(!unlink("target/unrelated1") && !unlink("target/unrelated2"));
    file("target/elsewhere", "picture bytes");
    check(cc_execute("target", plan, 3, &error) < 0 && !unlink("target/elsewhere"));
    file("target/zero", "existing data");
    check(cc_execute("target", plan, 3, &error) < 0 && !unlink("target/zero"));
    check(access("target/.ccurate", F_OK) && errno == ENOENT);
    struct cc_placement conflict[] = {plan[0], {"photos/again", candidates, 3}};
    check(cc_preflight("target", conflict, 2, &error) < 0);
    conflict[1].dest = "../../outside";
    check(cc_preflight("target", conflict + 1, 1, &error) < 0);
    conflict[1].dest = ".ccurate/archive.ccr";
    check(cc_preflight("target", conflict + 1, 1, &error) < 0);
    candidates[0].live = candidates[1].live = NULL;
    check(cc_execute("target", plan, 3, &error) == 2);
    check(!cc_archive_identity("target", previous, &error) && strlen(previous) == 36);
    file("target/.ccurate/unrecognized", "unknown");
    check(cc_execute("target", plan, 3, &error) < 0);
    check(!unlink("target/.ccurate/unrecognized"));
    check(!cc_archive_verify("target", false, &error));
    check(!cc_archive_verify("target", true, &error));
    check(cc_audit_scope("target", "photos/selected", &error) < 0);
    check(!access("target/zero", F_OK) && !access("target/empty", F_OK));
    file("a/picture", "picture BYTES");
    candidates[0].live = "a";
    candidates[1].live = "b";
    check(!cc_execute("target", plan, 3, &error));
    check(!cc_archive_identity("target", identity, &error) && !strcmp(previous, identity));
    check(candidates[0].observed_change && !candidates[1].observed_change);
    check(!cc_archive_verify("target", true, &error));
    check(!cc_execute("target", plan, 3, &error));
    struct stat s;
    check(!stat("target/photos/selected", &s) && (s.st_mode & 0777) == 0640);
    char *result = NULL;
    size_t len = 0;
    FILE *out = open_memstream(&result, &len);
    check(out && !cc_archive_export("target", out, &error) && !fclose(out));
    char *donor = strstr(result, b);
    check(donor && strstr(donor, "\"supplier\":true") && strstr(result, "\"path\":\"alias\""));
    check(strstr(result, "Łódź"));
    free(result);
    result = NULL;
    out = open_memstream(&result, &len);
    check(out && !cc_archive_report("target", out, "html", &error) && !fclose(out));
    check(strstr(result, "&lt;script&gt;&amp;") && !strstr(result, "<script>"));
    free(result);
    result = NULL;
    out = open_memstream(&result, &len);
    check(out && !cc_archive_report("target", out, "csv", &error) && !fclose(out));
    check(strstr(result, "\\x3D1,\"\"<script>&\\x0AŁódź") && !strstr(result, "\"=1"));
    free(result);
    check(!mkdir("nested", 0700));
    struct cc_placement folder[] = {{"d/file", candidates, 3}, {"d", &dir, 1}};
    check(!cc_execute("nested", folder, 2, &error));
    check(!stat("nested/d", &s) && s.st_mtime == 1011111111);
    check(!cc_execute("nested", folder, 2, &error));
    check(!unlink("a/picture") && !unlink("b/other") && !unlink("a/alias"));
    check(!cc_restore_check("target", a, "restore", &error));
    check(access("restore/alias", F_OK));
    check(!cc_restore("target", a, "restore", &error));
    check(!stat("restore/alias", &s) && (s.st_mode & 0777) == 0644);
    check(!stat("restore/picture", &s) && (s.st_mode & 0777) == 0640);
    check(!stat("restore/zero", &s) && !s.st_size);
    check(!stat("restore/empty", &s) && S_ISDIR(s.st_mode));
    check(cc_restore("target", a, "restore", &error) < 0);
    corrupt("target/photos/selected", 1);
    check(cc_archive_verify("target", true, &error) < 0);
    check(!cc_archive_verify("target", false, &error));
    corrupt("target/photos/selected", 1);
    corrupt("target/.ccurate/archive.ccr", 330);
    check(cc_archive_verify("target", false, &error) < 0);
    check(cc_execute("target", plan, 3, &error) < 0);
    corrupt("target/.ccurate/archive.ccr", 330);
    check(!cc_archive_verify("target", false, &error));
    corrupt("target/.ccurate/archive.ccr", 51);
    check(cc_archive_verify("target", false, &error) < 0);
    scoped_operations(a, b);
    check(!chdir("/") && !nftw(temp, remove_file, 16, FTW_DEPTH | FTW_PHYS));
    puts("Verified transfer, recovery, provenance, restore and corruption tests passed");
    return 0;
}
