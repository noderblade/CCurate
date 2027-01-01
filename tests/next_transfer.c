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
#ifdef __linux__
#include <sys/xattr.h>
#endif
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

/* A payload ending at a block boundary must not create an empty continuation.
 * Pad the first source definition to exercise the bytes on either side too. */
static void block_edges(struct cc_origin zero)
{
    check(!mkdir("edges", 0700));
    struct cc_book book;
    check(!cc_book_open(&book, "edges", true, &error) && !cc_book_create(&book, &error));
    struct cc_origin origins[3];
    struct cc_placement items[3];
    char names[][2] = {"x", "y", "z"};
    for (size_t i = 0; i < 3; i++) {
        size_t payload = 65535 + i;
        /* 81 fixed intent bytes, 101 for origin plus source definition. */
        size_t n =
            payload - 81 - strlen(names[i]) - 101 - strlen(zero.root) - strlen(zero.entry.path);
        origins[i] = zero;
        origins[i].label = malloc(n + 1);
        check(origins[i].label);
        memset(origins[i].label, 'x', n);
        origins[i].label[n] = 0;
        items[i] = (struct cc_placement){names[i], &origins[i], 1};
        size_t id;
        uint64_t before = book.end;
        check(!cc_intent(&book, &items[i], &id, &error) && id == i);
        check(book.end - before == payload + (i == 2 ? 2 : 1) * 84);
    }
    cc_book_close(&book);
    check(!cc_book_open(&book, "edges", false, &error) && book.count == 3 && book.nsources == 3);
    for (size_t i = 0; i < 3; i++) {
        check(!strcmp(book.ops[i].item.origins[0].label, origins[i].label));
        free(origins[i].label);
    }
    cc_book_close(&book);
}

/* Set CC_TEST_LARGE_ARCHIVE=1 to round-trip over two million aliases in a
 * single intent exceeding the former 256 MiB encoded operation limit. */
static void many_aliases(struct cc_origin zero)
{
    const char *path = "aliases/.ccurate/archive.ccr";
    const char *opt = getenv("CC_TEST_LARGE_ARCHIVE");
    bool large = opt && !strcmp(opt, "1");
    size_t count = large ? 2097152 : 4096;
    size_t donor = count - 1;
    struct cc_origin *origins = calloc(count, sizeof(*origins));
    char(*names)[80] = calloc(count, sizeof(*names));
    check(origins && names);
    for (size_t i = 0; i < count; i++) {
        origins[i] = zero;
        if (i != donor) {
            check(snprintf(names[i], sizeof(names[i]), "%077zu", i) == 77);
            origins[i].entry.path = names[i];
            origins[i].eligible = false;
        }
    }
    /* An opaque attribute spans two block boundaries inside one origin. */
    size_t n = 14 + 131072;
    uint8_t *metadata = calloc(n, 1);
    check(metadata);
    metadata[0] = 6;
    metadata[6] = 2;
    memcpy(metadata + 8, "user.x", 6);
    memset(metadata + 14, 0xab, n - 14);
    origins[1].entry.metadata = metadata;
    origins[1].entry.metadata_size = n;
    struct cc_placement plan = {"all", origins, count};
    struct cc_book book;
    check(!mkdir("aliases", 0700));
    check(!cc_book_open(&book, "aliases", true, &error) && !cc_book_create(&book, &error));
    size_t id;
    check(!cc_intent(&book, &plan, &id, &error) && !id && book.sequence == 1);
    uint64_t end = book.end;
    check(!large || end - 256 > (256u << 20));
    check(cc_complete(&book, id, &error) < 0);
    check(cc_ready(&book, id, 1, zero.uuid, &error) < 0);
    check(cc_ready(&book, id, count + 1, zero.uuid, &error) < 0);
    check(!cc_book_check(&book, &error) && book.end == end);
    cc_book_close(&book);

    /* Recovery after intent, using a distant donor and preserving all names. */
    check(!cc_execute("aliases", &plan, 1, &error));
    check(!cc_book_open(&book, "aliases", false, &error));
    check(book.sequence == 3 && book.count == 1 && book.nsources == 1);
    check(book.ops[0].state == CC_COMPLETE && book.ops[0].supplier == donor + 1);
    check(cc_same_approval(&plan, &book.ops[0].item));
    cc_book_close(&book);
    free(metadata);
    free(names);
    free(origins);
    check(!cc_archive_verify("aliases", true, &error));

    /* Break the continuation length, id, previous digest, payload and seal. */
    off_t second = 256 + 65536 + 84;
    off_t offsets[] = {256 + 7, second, second + 12, second + 20, second + 133, (off_t)end - 1};
    for (size_t i = 0; i < sizeof(offsets) / sizeof(*offsets); i++) {
        corrupt(path, offsets[i]);
        check(cc_archive_verify("aliases", false, &error) < 0);
        corrupt(path, offsets[i]);
    }
    check(!truncate(path, second));
    check(cc_archive_verify("aliases", false, &error) < 0);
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
    check(cc_preflight_bound("substitute", p, 1, "", pin, &error) < 0);
    check(cc_preflight_bound("bound", p, 1, "wrong", pin, &error) < 0);
    check(cc_preflight_bound("bound", p, 1, "", -1, &error) < 0);
    check(!cc_preflight_bound("bound", p, 1, "", pin, &error));
    check(access("bound/.ccurate", F_OK) && access("substitute/.ccurate", F_OK));
    struct binding_probe probe = {.reject = true};
    check(cc_execute_bound("substitute", p, 1, "", pin, record_binding, &probe, &error) < 0);
    check(!probe.calls && access("substitute/.ccurate", F_OK));
    check(cc_execute_bound("bound", p, 1, "wrong", pin, record_binding, &probe, &error) < 0);
    check(!probe.calls && access("bound/.ccurate", F_OK));
    check(cc_execute_bound("bound", p, 1, "", pin, record_binding, &probe, &error) < 0);
    char id[37];
    check(probe.calls == 1 && !cc_archive_identity("bound", id, &error));
    check(!strcmp(probe.uuid, id) && access("bound/zero", F_OK));
    check(cc_preflight_bound("bound", p, 1, "", pin, &error) < 0);
    check(!cc_preflight_bound("bound", p, 1, id, pin, &error));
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

static void cancel_after_directories(void *context, const char *line)
{
    (void)context;
    if (strstr(line, "Verifying output"))
        cc_cancelled = 1;
}

static char *job_page(const char *target, const struct cc_placement *plan, size_t count,
                      uint64_t offset, uint64_t limit)
{
    char id[37], *result = NULL;
    size_t size = 0;
    check(!cc_archive_identity(target, id, &error));
    FILE *f = open_memstream(&result, &size);
    check(f && !cc_migration_status(target, plan, count, id, -1, offset, limit, f, &error));
    check(!fclose(f) && result && size);
    return result;
}

static void job_suppliers(char *a, char *b)
{
    check(!mkdir("jobs", 0700));
    struct cc_origin donors[] = {origin(a, "a", "picture", 0640, false),
                                 origin(a, "a", "alias", 0640, false),
                                 origin(b, "b", "other", 0600, false)};
    for (size_t i = 0; i < 3; i++)
        donors[i].live = NULL;
    struct cc_origin empty = origin(a, "a", "zero", 0600, false);
    empty.live = NULL;
    struct cc_placement plan[] = {{"name%\t", donors, 3}, {"zero", &empty, 1}};
    check(cc_execute("jobs", plan, 2, &error) == 2);
    char *text = job_page("jobs", plan, 2, 0, 1);
    char expected[512];
    snprintf(expected, sizeof(expected),
             "job\t2\t13\t0\t0\t2\t13\t0\t0\t0\t0\n"
             "supplier\t%s\t2\t13\nsupplier\t%s\t1\t13\n"
             "pending\tname%%25%%09\t13\tnew\t%s,%s\n",
             a, b, a, b);
    check(!strcmp(text, expected));
    free(text);
    text = job_page("jobs", plan, 2, 1, 1);
    check(strstr(text, "pending\tzero\t0\tnew\t") && !strstr(text, "name%25"));
    free(text);
    text = job_page("jobs", plan, 2, 2, 1);
    check(!strstr(text, "pending\t"));
    free(text);
}

static void deferred_directory(char *uuid)
{
    check(!mkdir("a/tree", 0700) && !mkdir("a/tree/inside", 0700));
    check(!mkdir("resume", 0700) && !mkdir("cancel", 0700));
    file("a/tree/inside/file", "test");
    struct cc_origin dir = origin(uuid, "a", "tree", 0555, true);
    struct cc_origin inner = origin(uuid, "a", "tree/inside", 0555, true);
    struct cc_origin other = origin(uuid, "a", "empty", 0755, true);
    struct cc_origin child = origin(uuid, "a", "tree/inside/file", 0640, false);
    struct cc_placement items[] = {{"tree/inside/file", &child, 1},
                                   {"tree", &dir, 1},
                                   {"tree/inside", &inner, 1},
                                   {"tree!", &other, 1}};
    child.live = NULL;
    check(cc_execute("resume", items, 4, &error) == 2);
    struct stat s;
    check(!stat("resume/tree", &s) && (s.st_mode & 0777) == 0700);
    check(!stat("resume/tree/inside", &s) && (s.st_mode & 0777) == 0700);
    check(!stat("resume/tree!", &s) && (s.st_mode & 0777) == 0755);
    check(!cc_archive_verify("resume", false, &error));
    check(cc_archive_verify("resume", true, &error) < 0);
    check(!cc_audit_scope("resume", "tree!", &error));
    char identity[37];
    check(!cc_archive_identity("resume", identity, &error));
    struct cc_migration report;
    check(cc_verify_migration("resume", items, 4, identity, -1, &report, &error) == 2);
    check(report.expected == 4 && report.verified == 1 && report.pending == 3);
    check(report.expected_bytes == 4 && report.pending_bytes == 4);
    char *text = job_page("resume", items, 4, 0, 100);
    check(strstr(text, "pending\ttree\t0\tready\t\n") &&
          strstr(text, "pending\ttree/inside/file\t4\tnew\t"));
    free(text);
    child.live = "a";
    check(!rename("resume/tree", "resume/save") && !mkdir("resume/tree", 0700));
    check(cc_preflight("resume", items, 4, &error) < 0);
    check(cc_execute("resume", items, 4, &error) < 0);
    check(!rmdir("resume/tree") && !rename("resume/save", "resume/tree"));
    check(!cc_preflight("resume", items, 4, &error));
    check(!cc_execute("resume", items, 4, &error));
    check(!stat("resume/tree", &s) && (s.st_mode & 0777) == 0555 && s.st_mtime == 1011111111);
    check(!stat("resume/tree/inside", &s) && (s.st_mode & 0777) == 0555);
    check(!cc_archive_verify("resume", true, &error));
    check(!cc_verify_migration("resume", items, 4, identity, -1, &report, &error));
    check(report.verified == 4 && report.verified_bytes == 4 && !report.pending);
    check(!chmod("resume/tree", 0700) && !chmod("resume/tree/inside", 0700));
    check(cc_archive_verify("resume", true, &error) < 0);
    check(cc_verify_migration("resume", items, 4, identity, -1, &report, &error) == 2);
    check(report.mismatch == 2 && !report.mismatch_bytes && report.verified == 2);

    struct cc_job job = {.progress = cancel_after_directories};
    cc_active_job = &job;
    check(cc_execute("cancel", items, 4, &error) < 0 && cc_cancelled);
    cc_active_job = NULL;
    cc_cancelled = 0;
    check(!stat("cancel/tree", &s) && (s.st_mode & 0777) == 0700);
    check(!cc_execute("cancel", items, 4, &error));
    check(!cc_archive_verify("cancel", true, &error));
    check(!chmod("cancel/tree", 0700) && !chmod("cancel/tree/inside", 0700));
}

static void empty_aliases(struct cc_origin zero)
{
    check(!mkdir("markers", 0700) && !mkdir("restored-markers", 0700));
    struct cc_origin other = zero;
    struct cc_placement plan[] = {{"one", &zero, 1}, {"two", &other, 1}};
    other.entry.mode = 0644;
    check(cc_preflight("markers", plan, 2, &error) < 0);
    check(cc_execute("markers", plan, 2, &error) < 0);
    check(access("markers/.ccurate", F_OK) && errno == ENOENT);
    other = zero;
    check(!cc_execute("markers", plan, 2, &error));
    check(!cc_archive_verify("markers", true, &error));
    check(!cc_restore_check("markers", zero.uuid, "restored-markers", &error));
    check(!cc_restore("markers", zero.uuid, "restored-markers", &error));
    struct stat st;
    check(!stat("restored-markers/zero", &st) && S_ISREG(st.st_mode) && !st.st_size);
}

static void migration(char *uuid)
{
    check(!mkdir("migration", 0700));
    file("a/first", "1234");
    file("a/second", "56789");
    struct cc_origin first = origin(uuid, "a", "first", 0600, false);
    struct cc_origin second = origin(uuid, "a", "second", 0600, false);
    struct cc_placement plan[] = {{"implicit/a", &first, 1}, {"b", &second, 1}};
    second.live = NULL;
    check(cc_execute("migration", plan, 2, &error) == 2);
    check(!cc_archive_verify("migration", true, &error));
    char id[37];
    check(!cc_archive_identity("migration", id, &error));
    struct cc_migration r;
    check(cc_verify_migration("migration", plan, 2, id, -1, &r, &error) == 2);
    check(r.pending == 1 && r.pending_bytes == 5 && r.verified == 1 && r.verified_bytes == 4);
    check(!r.unexpected && !r.mismatch && !r.missing && r.expected_bytes == 9);
    second.live = "a";
    check(!cc_execute("migration", plan, 2, &error));
    check(!cc_verify_migration("migration", plan, 2, id, -1, &r, &error));
    check(r.expected == 2 && r.verified == 2 && r.verified_bytes == 9);
#ifdef __linux__
    check(!setxattr("migration/b", "user.unplanned", "x", 1, XATTR_CREATE));
    check(cc_archive_verify("migration", true, &error) < 0);
    check(cc_verify_migration("migration", plan, 2, id, -1, &r, &error) == 2);
    check(r.mismatch == 1 && r.mismatch_bytes == 5 && r.verified_bytes == 4);
    check(!removexattr("migration/b", "user.unplanned"));
    check(!cc_archive_verify("migration", true, &error));
#endif
    if (geteuid()) {
        struct cc_placement blocked = {"readonly/deeper/name", &first, 1};
        check(!mkdir("blocked", 0700) && !mkdir("blocked/readonly", 0555));
        check(cc_preflight("blocked", &blocked, 1, &error) < 0);
        blocked.dest = "readonly/file";
        check(cc_preflight("blocked", &blocked, 1, &error) < 0);
    }
    check(cc_verify_migration("migration", plan, 2, uuid, -1, &r, &error) < 0);
    int fd = open("a", O_RDONLY | O_DIRECTORY);
    check(fd >= 0 && cc_verify_migration("migration", plan, 2, id, fd, &r, &error) < 0);
    close(fd);
    check(cc_verify_migration("migration", plan, 1, id, -1, &r, &error) == 2);
    check(r.unexpected == 1 && r.unexpected_bytes == 5 && r.verified == 1);
    first.entry.mode = 0644;
    check(cc_verify_migration("migration", plan, 2, id, -1, &r, &error) == 2);
    check(r.mismatch == 1 && r.mismatch_bytes == 4);
    char *text = job_page("migration", plan, 1, 0, 1);
    check(!strcmp(text, "job\t1\t4\t0\t0\t0\t0\t1\t4\t1\t5\n"
                        "pending\timplicit/a\t4\tconflict\t\n"));
    free(text);
    first.entry.mode = 0600;
    check(!unlink("migration/b"));
    file("migration/extra", "xx");
    corrupt("migration/implicit/a", 1);
    check(cc_verify_migration("migration", plan, 2, id, -1, &r, &error) == 2);
    check(r.missing == 1 && r.missing_bytes == 5 && !r.verified && !r.pending);
    check(r.mismatch == 1 && r.mismatch_bytes == 4 && r.unexpected == 1 && r.unexpected_bytes == 2);
    check(!symlink("../a", "migration/link"));
    check(cc_verify_migration("migration", plan, 2, id, -1, &r, &error) < 0);
    check(!r.expected && !r.verified);
    /* No target enumeration or hash read. A recorded job can legitimately
     * require a full audit even when every operation has been published. */
    text = job_page("migration", plan, 2, 0, 1);
    check(!strcmp(text, "job\t2\t9\t2\t9\t0\t0\t0\t0\t0\t0\n"));
    free(text);
}

static void recorded_issue(struct cc_placement *plan)
{
    check(!rename("target/photos/selected", "held"));
    for (size_t skip = 0; skip < 2; ++skip) {
        struct cc_job job = {.issues = tmpfile(), .output = tmpfile()};
        check(job.issues && job.output);
        cc_active_job = &job;
        check(cc_preflight("target", plan + skip, 3 - skip, &error) < 0);
        cc_active_job = NULL;
        check(!fseek(job.issues, 0, SEEK_SET));
        struct cc_issue_row row;
        check(cc_issue_read(job.issues, &row) == CC_ISSUE_ROW);
        check(row.scope == CC_PREFLIGHT && !strcmp(row.path, "photos/selected"));
        check(strstr(row.reason, "Recorded output is missing"));
        if (!skip) {
            check(!strcmp(row.source, plan->origins[0].uuid));
            check(!strcmp(row.original, "picture") && row.action == CC_ISSUE_RECORDED);
        } else {
            check(row.action == CC_ISSUE_INSPECT);
        }
        cc_issue_clear(&row);
        check(!fclose(job.issues) && !fclose(job.output));
    }
    check(!rename("held", "target/photos/selected"));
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
    empty_aliases(zero);
    job_suppliers(a, b);
    deferred_directory(a);
    migration(a);
    block_edges(zero);
    many_aliases(zero);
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
    /* Candidate B has valid bytes but synthetic timestamps in its approved
     * metadata. Both changed reads must reach source reconciliation. */
    check(candidates[0].observed_change && candidates[1].observed_change);
    recorded_issue(plan);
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
    /* The ledger still has alias, but the retained tree excludes that rejection. */
    check(stat("restore/alias", &s) && errno == ENOENT);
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
