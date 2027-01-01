#include "../engine/catalog/fields.h"
#include "ccurate/catalog.h"

#include <fcntl.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/xattr.h>
#endif

#ifdef __APPLE__
/* APFS rejects invalid UTF-8. Retain the embedded newline and a multibyte name. */
static const char unusual_path[] = "disk/album/f\n\xf0\x9f\x8c\x8d";
#else
static const char unusual_path[] = "disk/album/f\n\xff";
#endif

static struct cc_error problem;
#define check(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #expr, problem.message);       \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

static void write_file(const char *path, const char *content)
{
    FILE *f = fopen(path, "wb");
    check(f && fputs(content, f) >= 0 && !fclose(f));
}

static struct cc_catalog *catalog(void)
{
    struct cc_catalog *c = NULL;
    check(!cc_catalog_open("source.ccs", &c, &problem));
    check(!cc_catalog_verify(c, &problem));
    return c;
}

static void test_damage(struct cc_catalog *c)
{
    int fd = open("source.ccs", O_RDWR);
    struct stat s;
    check(fd >= 0 && !fstat(fd, &s));
    for (off_t pos = 0; pos < s.st_size; pos += 4096) {
        unsigned char byte;
        check(pread(fd, &byte, 1, pos) == 1);
        byte ^= 1;
        check(pwrite(fd, &byte, 1, pos) == 1);
        check(cc_catalog_verify(c, &problem) < 0);
        byte ^= 1;
        check(pwrite(fd, &byte, 1, pos) == 1);
    }
    check(!cc_catalog_verify(c, &problem));
    check(!close(fd));
}

/* Recover a prefix-only observation from an older catalog. The media box
 * spans a sparse region and its extended length crosses the initial sample. */
static void test_movie_reuse(void)
{
    static const uint8_t head[] = {
        0, 0, 0, 20, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm', 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 1, 'm', 'd', 'a', 't', 0, 0, 0, 0, 0, 32, 0, 16};
    static const uint8_t tail[] = {
        0, 0, 0, 36, 'm', 'o', 'o', 'v', 0, 0, 0, 28, 'm', 'v', 'h', 'd',
        0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 3, 232, 0, 0, 0, 2};
    int fd = open("movie", O_CREAT | O_EXCL | O_RDWR, 0600);
    off_t offset = sizeof(head) + 2 * 1024 * 1024;
    check(fd >= 0 && write(fd, head, sizeof(head)) == (ssize_t)sizeof(head));
    check(pwrite(fd, tail, sizeof(tail), offset) == (ssize_t)sizeof(tail));
    struct cc_entry old = {.kind = CC_FILE, .format_hint = cc_format_hint(head, sizeof(head)),
                           .key.size = offset + sizeof(tail), .verified = true};
    struct cc_entry repaired = old, reused = old;
    old.meta_flags = CC_META_HEADER_PARTIAL;
    cc_reuse_fields(&old, &repaired, fd);
    check(!close(fd) && !unlink("movie"));
    check(cc_embedded_valid(&repaired) && repaired.meta_flags == CC_META_EMBEDDED);
    size_t at = 0;
    struct cc_field field;
    check(cc_next_field(&repaired, &at, &field) && field.name_size == 5 &&
          !memcmp(field.name, "Brand", 5));
    check(cc_next_field(&repaired, &at, &field) && field.size == 4 && !memcmp(field.data, "1000", 4));
    /* A complete observation must work with no readable descriptor. */
    cc_reuse_fields(&repaired, &reused, -1);
    check(reused.meta_flags == CC_META_EMBEDDED && reused.metadata_size == repaired.metadata_size &&
          !memcmp(reused.metadata, repaired.metadata, repaired.metadata_size));
    cc_entry_clear(&reused);
    cc_entry_clear(&repaired);
}

static void test_lifecycle(void)
{
    const char *rules[] = {"ignore"};
    check(!mkdir("disk", 0700));
    const char *initial = "11111111-2222-4333-a444-555555555555.cci";
    check(!cc_scan(initial, "disk", "Test", "note", rules, 1, true, &problem));
    check(!rename(initial, "source.ccs"));
    struct cc_catalog *c = catalog();
    struct cc_info first = *cc_catalog_info(c);
    check(first.rows == 0 && !strcmp(first.label, "Test"));
    check(!strncmp(first.uuid, initial, 36));
    check(!mkdir("disk/album", 0700));
    check(!mkdir("disk/album/b", 0700));
    check(!mkdir("disk/album/empty", 0700));
    check(!mkdir("disk/ignore", 0700));
    write_file("disk/ignore/n", "skip");
    write_file("disk/ignored", "u");
    write_file("disk/a", "a");
    write_file("disk/z", "b");
    write_file("disk/album/b/c", "a");
    write_file("disk/album/d", "a");
    write_file(unusual_path, "b");
    write_file("disk/album/0", "");
    check(!symlink("../../", "disk/album/link"));
    check(!mkfifo("disk/pipe", 0600));
#ifdef __linux__
    int xattr = setxattr("disk/a", "user.key", "a\0b", 3, 0);
#endif
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    check(!cc_catalog_verify(c, &problem) && !cc_catalog_info(c)->rows);
    cc_catalog_close(c);
    c = catalog();
    const struct cc_info *m = cc_catalog_info(c);
    check(!strcmp(m->uuid, first.uuid) && strcmp(m->token, first.token));
    check(!strcmp(m->note, "note") && m->n_exclude == 1);
    check(m->rows == 12 && m->files == 7 && m->dirs == 3 && m->empty == 1);
    check(m->groups == 3 && m->logical_bytes == 6 && m->unique_bytes == 3);
    struct cc_entry e;
    uint64_t row, count;
    check(!cc_children(c, "", &row, &count, &problem) && !row && count == 5);
    check(!cc_children(c, "album", &row, &count, &problem) && row == 5 && count == 6);
    check(!cc_children(c, "album/empty", &row, &count, &problem) && count == 0);
    check(cc_lookup(c, "ignore/n", &e, &problem) == 1);
    check(cc_lookup(c, "../x", &e, &problem) < 0);
    check(!cc_lookup(c, "album/link", &e, &problem) && e.kind == CC_LINK && e.metadata_size == 14);
    cc_entry_clear(&e);
    check(!cc_lookup(c, "a", &e, &problem));
#ifdef __linux__
    check(xattr || e.metadata_size >= 19);
#endif
    struct cc_key a = e.key;
    cc_entry_clear(&e);
    struct cc_group g;
    check(!cc_find(c, &a, &g, &problem) && g.count == 3);
    for (uint64_t n = 0; n < 3; n++) {
        check(!cc_occurrence(c, &g, n, &row, &problem));
        check(!cc_row(c, row, &e, &problem) && !cc_key_cmp(&a, &e.key));
        cc_entry_clear(&e);
    }
    a.size++;
    check(cc_find(c, &a, &g, &problem) < 0);
    a.size--;
    test_damage(c);
    cc_catalog_close(c);
    check(!rename("disk", "offline"));
    c = catalog();
    struct cc_info before = *cc_catalog_info(c);
    char note[8193];
    memset(note, 'z', sizeof(note) - 1);
    note[sizeof(note) - 1] = 0;
    check(!cc_catalog_describe("source.ccs", "Offline", note, &problem));
    struct cc_catalog *updated = catalog();
    const struct cc_info *after = cc_catalog_info(updated);
    check(!strcmp(before.uuid, after->uuid) && strcmp(before.token, after->token));
    check(!strcmp(before.root, after->root) && before.scanned == after->scanned);
    check(!strcmp(after->label, "Offline") && !strcmp(after->note, note));
    check(before.rows == after->rows && before.n_exclude == after->n_exclude);
    check(!strcmp(before.exclude[0], after->exclude[0]));
    for (uint64_t i = 0; i < before.rows; ++i) {
        struct cc_entry l, r;
        check(!cc_row(c, i, &l, &problem) && !cc_row(updated, i, &r, &problem));
        check(!strcmp(l.path, r.path) && !cc_key_cmp(&l.key, &r.key) && l.kind == r.kind);
        check(l.metadata_size == r.metadata_size && l.mtime_ns == r.mtime_ns);
        check(!l.metadata_size || !memcmp(l.metadata, r.metadata, l.metadata_size));
        cc_entry_clear(&l);
        cc_entry_clear(&r);
    }
    cc_catalog_close(updated);
    cc_catalog_close(c);
    check(!cc_catalog_describe("source.ccs", NULL, "", &problem));
    c = catalog();
    check(!*cc_catalog_info(c)->note && !strcmp(cc_catalog_info(c)->label, "Offline"));
    cc_catalog_close(c);
    check(!mkdir("disk", 0700));
    check(cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem) < 0);
    write_file("disk/wrong", "wrong mount");
    check(cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, false, &problem) < 0);
    check(!unlink("disk/wrong") && !rmdir("disk"));
    check(!cc_exclude("source.ccs", "album", &problem));
    c = catalog();
    m = cc_catalog_info(c);
    check(m->rows == 4 && m->files == 3 && m->groups == 3 && m->n_exclude == 2);
    check(cc_lookup(c, "album/b/c", &e, &problem) == 1);
    check(!cc_find(c, &a, &g, &problem) && g.count == 1);
    cc_catalog_close(c);
    check(!rename("offline", "disk"));
    int fd = open("disk/a", O_RDONLY);
    check(fd >= 0 && !flock(fd, LOCK_EX));
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, false, &problem));
    check(!close(fd));
    c = catalog();
    check(cc_catalog_info(c)->unverified == 1 && cc_find(c, &a, &g, &problem) == 1);
    cc_catalog_close(c);
    write_file("disk/a", "b");
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    c = catalog();
    check(cc_catalog_info(c)->groups == 2 && cc_find(c, &a, &g, &problem) == 1);
    struct cc_info stable = *cc_catalog_info(c);
    cc_catalog_close(c);
    cc_cancelled = 1;
    check(cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem) < 0);
    cc_cancelled = 0;
    c = catalog();
    check(!strcmp(cc_catalog_info(c)->token, stable.token));
    cc_catalog_close(c);
    check(cc_scan("disk/self", "disk", NULL, NULL, NULL, 0, false, &problem) < 0);
    const char *files[] = {"disk/a",       "disk/z",          "disk/ignored", "disk/ignore/n",
                           "disk/pipe",    "disk/album/link", "disk/album/d", unusual_path,
                           "disk/album/0", "disk/album/b/c",  "source.ccs",   NULL};
    for (unsigned i = 0; files[i]; i++) {
        check(!unlink(files[i]));
    }
    check(!rmdir("disk/ignore") && !rmdir("disk/album/empty") && !rmdir("disk/album/b"));
    check(!rmdir("disk/album") && !rmdir("disk"));
}

/* A sibling range can start and end inside frames shared with unrelated
 * directories. These names also force real comparisons after prefix ties. */
static void test_name_boundaries(void)
{
    check(!mkdir("disk", 0700));
    const unsigned counts[] = {123, 521, 2, 128, 266};
    char path[128];
    for (unsigned d = 0; d < 5; ++d) {
        snprintf(path, sizeof(path), "disk/group-%u", d);
        check(!mkdir(path, 0700));
        for (unsigned i = 0; i < counts[d]; ++i) {
            snprintf(path, sizeof(path), "disk/group-%u/abcdefghijklmnop-%04u", d, i);
            write_file(path, path);
        }
    }
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    struct cc_catalog *c = NULL;
    check(!cc_catalog_browse("source.ccs", &c, &problem));
    check(!cc_catalog_verify(c, &problem));
    for (unsigned d = 0; d < 5; ++d) {
        uint64_t first, count;
        snprintf(path, sizeof(path), "disk/group-%u", d);
        check(!cc_children(c, path + 5, &first, &count, &problem) && count == counts[d]);
        for (unsigned i = 0; i <= counts[d]; ++i) {
            snprintf(path, sizeof(path), "disk/group-%u/abcdefghijklmnop-%04u", d, i);
            struct cc_entry e;
            int rc = cc_lookup(c, path + 5, &e, &problem);
            if (i == counts[d]) {
                check(rc == 1);
                break;
            }
            check(!rc && e.row == first + i && !strcmp(path + 5, e.path));
            struct cc_group g;
            check(!cc_find(c, &e.key, &g, &problem) && g.count == 1);
            cc_entry_clear(&e);
            check(!unlink(path));
        }
        snprintf(path, sizeof(path), "disk/group-%u", d);
        check(!rmdir(path));
    }
    cc_catalog_close(c);
    check(!rmdir("disk") && !unlink("source.ccs"));
}

/* The progress callback runs on the worker thread, making the race
 * reproducible without timing sleeps or private fault injection hooks. */
static void mutate_source(void *context, const char *message)
{
    int *counter = context;
    if (!strncmp(message, "Listing folder", 14))
        return;
    if (!strncmp(message, "Checking ", 9)) {
        write_file("disk/n/a", "changed after stable re-read");
        *counter = 1;
    } else if (++*counter == 2) {
        check(!rename("disk", "held") && !mkdir("disk", 0700));
    }
}

static void change_during_read(void *context, const char *text)
{
    int *state = context;
    if (!*state && !strncmp(text, "Reading ", 8)) {
        check(strstr(text, "large") && strstr(text, "MiB/s"));
        write_file("disk/large", "changed");
        ++*state;
    } else if (*state == 1 && strstr(text, "Retrying large")) {
        ++*state;
    } else if (*state == 2 && strstr(text, "Traversal complete")) {
        check(strstr(text, "verified=1") && strstr(text, "retries=1"));
        ++*state;
    }
}

static void pending_name(void *data, const char *line)
{
    int *stage = data;
    check(!strstr(line, "excluded"));
    if (!strncmp(line, "Listing folder", 14)) {
        check(!*stage && strstr(line, "Pending") && !strstr(line, "ETA"));
        check(strstr(line, "visible\\x0A\\x5C") && strchr(line, '\n') == line + strlen(line) - 1);
        *stage = 1;
    } else if (strstr(line, "Traversal complete")) {
        if (*stage == 2)
            check(strstr(line, "files=0"));
        else
            check(*stage == 1 && strstr(line, "verified=1"));
        ++*stage;
    }
}

static void test_listing_progress(void)
{
    check(!mkdir("disk", 0700));
    write_file("disk/visible\n\\", "data");
    int stage = 0;
    struct cc_job job = {.progress = pending_name, .context = &stage};
    cc_active_job = &job;
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    cc_active_job = NULL;
    check(stage == 2);
    struct cc_catalog *c = catalog();
    struct cc_entry e = {0};
    check(!cc_lookup(c, "visible\n\\", &e, &problem) && e.verified && e.key.size == 4);
    cc_entry_clear(&e);
    cc_catalog_close(c);
    check(!unlink("disk/visible\n\\"));
    write_file("disk/excluded", "data");
    const char *excluded[] = {"excluded"};
    cc_active_job = &job;
    check(!unlink("source.ccs"));
    check(!cc_scan("source.ccs", "disk", NULL, NULL, excluded, 1, true, &problem));
    check(stage == 3);
    cc_active_job = NULL;
    check(!unlink("disk/excluded") && !rmdir("disk") && !unlink("source.ccs"));
}

struct scan_observations {
    uint64_t expected, bytes, pending, reused;
    bool started, counted, reading, eta, done, cancel, grow, resize;
};

static void observe_scan(void *context, const struct cc_scan_progress *sample)
{
    struct scan_observations *state = context;
    check(!sample->path || !strstr(sample->path, "omitted"));
    check(!sample->total_known || sample->completed <= sample->discovered);
    check(!sample->bytes_known || (sample->total_known &&
                                   sample->processed_bytes <= sample->total_bytes));
    check(sample->bytes_known || sample->scan_eta < 0);
    if (sample->phase == CC_SCAN_DISCOVER) {
        check(!sample->total_known && !sample->completed && !sample->processed_bytes);
        state->started = true;
        if (state->cancel)
            cc_cancelled = 1;
    } else if (sample->phase == CC_SCAN_LIST) {
        if (!state->counted) {
            check(state->started && sample->total_known && sample->discovered == state->expected);
            check(sample->bytes_known && sample->total_bytes == state->bytes);
            state->counted = true;
            if (state->grow) {
                write_file("disk/n/late", "late");
                ++state->expected;
                state->bytes += 4;
            } else if (state->resize) {
                write_file("disk/n/empty", "resize");
                state->bytes += 6;
            }
        }
    } else if (sample->phase == CC_SCAN_READ) {
        if (state->grow) {
            check(!sample->total_known && !sample->bytes_known && !strcmp(sample->path, "n/late"));
            state->reading = true;
            return;
        }
        if (state->resize) {
            check(sample->total_known && !sample->bytes_known && !strcmp(sample->path, "n/empty"));
            state->reading = true;
            return;
        }
        check(state->counted && sample->total_known && sample->bytes_read <= sample->size);
        check(sample->bytes_known &&
              (sample->completed || sample->processed_bytes == sample->bytes_read));
        if (!state->reading) {
            check(!sample->completed && !strcmp(sample->path, "a%\t") && sample->size == 2097152);
            state->reading = true;
            /* Give the first chunk a deterministic, measurable interval. */
            struct timespec delay = {.tv_sec = 1, .tv_nsec = 10000000};
            check(!nanosleep(&delay, NULL));
        } else if (!sample->completed && sample->bytes_read && sample->bytes_read < sample->size) {
            check(sample->bytes_per_second > 0 && sample->file_eta > 0 && sample->scan_eta > 0);
            state->eta = true;
        }
    } else if (sample->phase == CC_SCAN_VERIFY) {
        check(state->counted && sample->total_known && sample->completed == state->expected &&
              sample->discovered == sample->completed && sample->unverified == state->pending &&
              sample->reused == state->reused && sample->bytes_known &&
              sample->processed_bytes == state->bytes && sample->total_bytes == state->bytes &&
              sample->scan_eta < 0);
        state->done = true;
    }
}

static void test_scan_progress(void)
{
    check(!mkdir("disk", 0700) && !mkdir("disk/n", 0700) && !mkdir("disk/omitted", 0700));
    write_file("disk/omitted/ignore", "excluded");
    write_file("disk/n/empty", "");
    check(!symlink("n/empty", "disk/link") && !mkfifo("disk/pipe", 0600));
    int fd = open("disk/a%\t", O_CREAT | O_WRONLY, 0600);
    check(fd >= 0 && !ftruncate(fd, 2097152) && !close(fd));
    const char *excluded[] = {"omitted"};
    struct scan_observations state = {.expected = 2, .cancel = true};
    struct cc_job job = {.scan_progress = observe_scan, .context = &state};
    cc_active_job = &job;
    check(cc_scan("source.ccs", "disk", NULL, NULL, excluded, 1, true, &problem) < 0);
    check(state.started && !state.done && access("source.ccs", F_OK));
    cc_cancelled = 0;
    check(!link("disk/a%\t", "disk/n/alias"));
    write_file("disk/n/locked", "busy");
    fd = open("disk/n/locked", O_RDONLY);
    check(fd >= 0 && !flock(fd, LOCK_EX));
    state = (struct scan_observations){.expected = 4, .bytes = 4194308, .pending = 1};
    check(!cc_scan("source.ccs", "disk", NULL, NULL, excluded, 1, true, &problem));
    check(state.eta && state.done);
    state = (struct scan_observations){.expected = 4, .bytes = 4194308, .pending = 1, .reused = 3};
    check(!cc_scan("source.ccs", "disk", NULL, NULL, excluded, 1, false, &problem));
    check(state.done && !state.reading);
    check(!close(fd) && !unlink("disk/n/locked") && !unlink("disk/n/alias"));
    check(!unlink("source.ccs") && !unlink("disk/a%\t"));
    state = (struct scan_observations){.expected = 1, .resize = true};
    check(!cc_scan("source.ccs", "disk", NULL, NULL, excluded, 1, true, &problem));
    check(state.done && state.reading);
    check(!unlink("source.ccs") && !unlink("disk/n/empty"));
    state = (struct scan_observations){0};
    check(!cc_scan("source.ccs", "disk", NULL, NULL, excluded, 1, true, &problem));
    check(state.done && !state.reading);
    /* A nested directory can change after the initial count but before
     * the scanner has observed it. Don't present an impossible ratio. */
    check(!unlink("source.ccs"));
    state = (struct scan_observations){.grow = true};
    check(!cc_scan("source.ccs", "disk", NULL, NULL, excluded, 1, true, &problem));
    check(state.done && state.reading && !unlink("disk/n/late"));
    cc_active_job = NULL;
    check(!unlink("disk/link") && !unlink("disk/pipe") && !unlink("disk/omitted/ignore") &&
          !rmdir("disk/n") && !rmdir("disk/omitted") && !rmdir("disk") && !unlink("source.ccs"));
}

static void observe_retry(void *context, const struct cc_scan_progress *sample)
{
    (void)context;
    if (sample->phase == CC_SCAN_VERIFY)
        check(sample->retries == 1 && sample->completed == 1 && sample->bytes_known &&
              sample->total_bytes == 7 && sample->processed_bytes == 7);
}

static void test_unstable_retry(void)
{
    check(!mkdir("disk", 0700));
    int fd = open("disk/large", O_CREAT | O_WRONLY, 0600);
    check(fd >= 0 && !ftruncate(fd, 2097152) && !close(fd));
    int state = 0;
    struct cc_job job = {.progress = change_during_read, .scan_progress = observe_retry,
                         .context = &state};
    cc_active_job = &job;
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    cc_active_job = NULL;
    check(state == 3);
    struct cc_catalog *c = catalog();
    struct cc_entry e = {0};
    check(!cc_lookup(c, "large", &e, &problem) && e.verified && e.key.size == 7);
    fd = open("disk/large", O_RDONLY);
    struct cc_key key = {0};
    check(fd >= 0 && !cc_hash_fd(fd, &key, &problem) && !close(fd));
    check(!cc_key_cmp(&key, &e.key));
    cc_entry_clear(&e);
    cc_catalog_close(c);
    check(!unlink("disk/large") && !rmdir("disk") && !unlink("source.ccs"));
}

static void test_publication_guard(void)
{
    check(!mkdir("disk", 0700) && !mkdir("disk/n", 0700));
    write_file("disk/n/a", "old");
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    struct cc_catalog *c = catalog();
    struct cc_info first = *cc_catalog_info(c);
    cc_catalog_close(c);
    int counter = 0;
    struct cc_job job = {.progress = mutate_source, .context = &counter};
    cc_active_job = &job;
    check(cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem) < 0);
    cc_active_job = NULL;
    check(counter == 2 && !rmdir("disk") && !rename("held", "disk"));
    write_file("disk/n/a", "new");
    const char *paths[] = {"n/a"};
    counter = 0;
    cc_active_job = &job;
    check(cc_catalog_correct("source.ccs", "disk", paths, 1, &problem) < 0);
    cc_active_job = NULL;
    check(counter == 1);
    check(!rename("disk/n", "disk/other") && !symlink("other", "disk/n"));
    check(!cc_catalog_correct("source.ccs", "disk", paths, 1, &problem));
    check(!unlink("disk/n") && !rename("disk/other", "disk/n"));
    int fd = open("disk/n/a", O_RDONLY);
    check(fd >= 0 && !flock(fd, LOCK_EX));
    check(!cc_catalog_correct("source.ccs", "disk", paths, 1, &problem));
    check(!close(fd));
    c = catalog();
    check(!strcmp(first.token, cc_catalog_info(c)->token));
    cc_catalog_close(c);
    check(!unlink("disk/n/a") && !rmdir("disk/n") && !rmdir("disk") && !unlink("source.ccs"));
}

static void test_correction(void)
{
    check(!mkdir("disk", 0700) && !mkdir("disk/n", 0700));
    write_file("disk/n/a", "old");
    write_file("disk/n/b", "old");
    write_file("disk/c", "old");
    const char *rules[] = {"ignore"};
    check(!cc_scan("source.ccs", "disk", "source", "note", rules, 1, true, &problem));
    struct cc_catalog *c = catalog();
    struct cc_info first = *cc_catalog_info(c);
    cc_catalog_close(c);
    write_file("disk/n/a", "new");
    check(!unlink("disk/n/b") && !unlink("disk/c"));
    check(!symlink("a", "disk/n/b"));
    const char *skip[] = {"c", "n/b"};
    check(!cc_catalog_correct("source.ccs", "disk", skip, 2, &problem));
    c = catalog();
    check(!strcmp(first.token, cc_catalog_info(c)->token));
    cc_catalog_close(c);
    const char *paths[] = {"n/a", "n/a", "n/b", "c"};
    check(!cc_catalog_correct("source.ccs", "disk", paths, 4, &problem));
    c = catalog();
    const struct cc_info *m = cc_catalog_info(c);
    check(!strcmp(m->uuid, first.uuid) && strcmp(m->token, first.token));
    check(first.scanned == m->scanned && m->groups == 2 && m->files == 3 && m->n_exclude == 1);
    struct cc_entry e;
    check(!cc_lookup(c, "n/a", &e, &problem));
    struct cc_group g;
    check(!cc_find(c, &e.key, &g, &problem) && g.count == 1);
    cc_entry_clear(&e);
    check(!cc_lookup(c, "n/b", &e, &problem) && e.kind == CC_FILE);
    check(!cc_find(c, &e.key, &g, &problem) && g.count == 2);
    cc_entry_clear(&e);
    cc_catalog_close(c);
    check(cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem) < 0);
    check(!cc_scan_confirmed("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    c = catalog();
    check(cc_catalog_info(c)->files == 1);
    cc_catalog_close(c);
    check(!unlink("disk/n/b") && !unlink("disk/n/a") && !rmdir("disk/n") && !rmdir("disk") &&
          !unlink("source.ccs"));
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* Rewrite every payload while keeping path lengths, mtimes, content
 * cardinality and logical lengths fixed. The catalog must contain exactly
 * this pass's full keys and no occurrence from any earlier generation. */
static void test_current_inventory(void)
{
    enum { files = 1000, rounds = 8 };
    struct cc_key *keys = calloc(files * rounds, sizeof(*keys));
    char name[96], value[64], id[37] = {0}, token[37] = {0};
    struct timespec stamps[2] = {{1700000000, 0}, {1700000000, 0}};
    off_t base_size = 0;
    check(keys && !mkdir("disk", 0700));
    for (unsigned i = 0; i < files / 100; ++i) {
        snprintf(name, sizeof(name), "disk/album%02u", i);
        check(!mkdir(name, 0700));
    }
    for (unsigned pass = 0; pass < rounds; ++pass) {
        for (unsigned i = 0; i < files; ++i) {
            snprintf(name, sizeof(name), "disk/album%02u/%032u", i / 100, i);
            int length = snprintf(value, sizeof(value), "pass-%03u-item-%08u", pass, i);
            write_file(name, value);
            check(!utimensat(AT_FDCWD, name, stamps, 0));
            struct cc_key *key = keys + pass * files + i;
            key->size = (uint64_t)length;
            check(EVP_Digest(value, (size_t)length, key->sha512, NULL, EVP_sha512(), NULL) == 1);
        }
        check(!cc_scan_confirmed("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
        struct cc_catalog *c = catalog();
        const struct cc_info *info = cc_catalog_info(c);
        check(info->files == files && info->dirs == files / 100 && info->groups == files);
        check(!info->unverified && !info->empty && info->logical_bytes == keys[0].size * files);
        if (!pass)
            memcpy(id, info->uuid, sizeof(id));
        check(!strcmp(id, info->uuid) && strcmp(token, info->token));
        memcpy(token, info->token, sizeof(token));
        for (unsigned i = 0; i < (pass + 1) * files; ++i) {
            struct cc_group g;
            int rc = cc_find(c, keys + i, &g, &problem);
            if (i < pass * files)
                check(rc == 1);
            else
                check(rc == 0 && g.count == 1);
        }
        cc_catalog_close(c);
        struct stat st;
        check(!stat("source.ccs", &st));
        if (!pass)
            base_size = st.st_size;
        /* Allow frame compression and page alignment to vary. Keeping an
         * earlier generation's 1,000 full digests alone costs 64,000 bytes. */
        check(st.st_size <= base_size + 4 * 4096);
        printf("Inventory %u of %u, %lld bytes for %u current files\n", pass + 1, rounds,
               (long long)st.st_size, files);
    }
    for (unsigned i = 0; i < files; ++i) {
        snprintf(name, sizeof(name), "disk/album%02u/%032u", i / 100, i);
        check(!unlink(name));
        if (i % 100 == 99) {
            snprintf(name, sizeof(name), "disk/album%02u", i / 100);
            check(!rmdir(name));
        }
    }
    check(!rmdir("disk") && !unlink("source.ccs"));
    free(keys);
}

static void test_large(unsigned n)
{
    check(!mkdir("disk", 0700));
    char name[64];
    for (unsigned i = 0; i < n; ++i) {
        snprintf(name, sizeof(name), "disk/name%08u", i);
        write_file(name, i % 4 ? name : "repeated");
    }
    double start = now();
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    double published = now();
    struct cc_catalog *c = catalog();
    printf("scan and publish %.2fs, reopen and verify %.2fs\n", published - start,
           now() - published);
    unsigned groups = n - (n + 3) / 4 + 1;
    check(cc_catalog_info(c)->groups == groups);
    struct cc_key *keys = calloc(groups, sizeof(*keys));
    check(keys);
    for (unsigned i = 0; i < groups; ++i) {
        struct cc_group g;
        check(!cc_group(c, i, &g, &problem));
        keys[i] = g.key;
    }
    struct timespec begin, finish;
    clock_gettime(CLOCK_MONOTONIC, &begin);
    for (unsigned i = 0; i < groups; ++i) {
        unsigned id = (unsigned)(((uint64_t)i * 65537) % groups);
        struct cc_group g;
        check(!cc_find(c, keys + id, &g, &problem) && id == g.index);
    }
    clock_gettime(CLOCK_MONOTONIC, &finish);
    struct stat st;
    check(!stat("source.ccs", &st));
    double elapsed = finish.tv_sec - begin.tv_sec + (finish.tv_nsec - begin.tv_nsec) / 1e9;
    printf("%u files, %u groups, %lld bytes, %.2f bytes/file, %.2f us/warm digest lookup\n", n,
           groups, (long long)st.st_size, (double)st.st_size / n, elapsed * 1e6 / groups);
    free(keys);
    cc_catalog_close(c);
    for (unsigned i = 0; i < n; ++i) {
        snprintf(name, sizeof(name), "disk/name%08u", i);
        check(!unlink(name));
    }
    check(!rmdir("disk") && !unlink("source.ccs"));
}

/* Deliberately put directory-only and file-only rank blocks adjacent.
 * The first two references both point to row + 1. One is a valid file
 * group ordinal and the other is an empty directory. */
static bool folder_at(unsigned i)
{
    return i == 1 || (i >= 512 && i < 1024) || i == 1539;
}

static void test_folder_order(void)
{
    enum { count = 1540 };
    char path[64];
    check(!mkdir("disk", 0700));
    for (unsigned i = 0; i < count; ++i) {
        snprintf(path, sizeof(path), "disk/%04u", i);
        if (folder_at(i))
            check(!mkdir(path, 0700));
        else
            write_file(path, !i ? "b" : i == 2 ? "a" : "c");
    }
    write_file("disk/1539/child", "");
    int fd = open("disk/1538", O_RDONLY);
    check(fd >= 0 && !flock(fd, LOCK_EX));
    check(!cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem));
    check(!close(fd));
    /* An interrupted retry must leave the partial publication navigable. */
    cc_cancelled = 1;
    check(cc_scan("source.ccs", "disk", NULL, NULL, NULL, 0, true, &problem) < 0);
    cc_cancelled = 0;
    struct cc_catalog *c = catalog();
    check(cc_catalog_info(c)->unverified == 1 && cc_catalog_info(c)->groups == 3);
    uint32_t ordinal, folders;
    check(!cc_group_ref(c, 0, &ordinal, &problem) && ordinal == 1);
    struct cc_folder_order *order = NULL;
    cc_cancelled = 1;
    check(cc_folder_order(c, 0, count, &order, &folders, &problem) < 0 && !order);
    cc_cancelled = 0;
    check(!cc_folder_order(c, 0, count, &order, &folders, &problem));
    check(order && folders == 514);
    uint32_t next[] = {folders, 0};
    for (unsigned i = 0; i < count; ++i) {
        uint32_t rank = next[folder_at(i)]++;
        check(cc_sibling_row(order, rank) == i);
    }
    check(cc_sibling_row(order, count) == UINT32_MAX);
    free(order);
    check(!cc_folder_order(c, 511, 514, &order, &folders, &problem));
    check(order && folders == 512 && cc_sibling_row(order, 511) == 512);
    check(!cc_sibling_row(order, 512) && cc_sibling_row(order, 513) == 513);
    free(order);
    check(!cc_folder_order(c, count, 1, &order, &folders, &problem));
    check(!order && !folders && !cc_sibling_row(order, 0));
    check(cc_folder_order(c, count, 2, &order, &folders, &problem) < 0 && !order);
    cc_catalog_close(c);
    check(!unlink("disk/1539/child"));
    for (unsigned i = 0; i < count; ++i) {
        snprintf(path, sizeof(path), "disk/%04u", i);
        check(!(folder_at(i) ? rmdir(path) : unlink(path)));
    }
    check(!rmdir("disk") && !unlink("source.ccs"));
}

int main(int argc, char **argv)
{
    const char *root = getenv("TMPDIR");
    char *temp = cc_join(root && root[0] == '/' ? root : "/tmp", "cc-catalog-XXXXXX");
    check(temp && mkdtemp(temp) && !chdir(temp));
    test_movie_reuse();
    test_lifecycle();
    test_publication_guard();
    test_listing_progress();
    test_scan_progress();
    test_unstable_retry();
    test_correction();
    test_name_boundaries();
    test_folder_order();
    test_current_inventory();
    test_large(argc == 2 ? (unsigned)strtoul(argv[1], NULL, 10) : 4096);
    check(!chdir("/") && !rmdir(temp));
    free(temp);
    puts("catalog tests passed");
    return 0;
}
