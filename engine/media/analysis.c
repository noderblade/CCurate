#include "ccurate/manual.h"
#include "ccurate/root.h"
#include "reader.h"
#include "sandbox.h"
#include "ccurate/scratch.h"
#include <fcntl.h>
#include <gio/gio.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct sample {
    struct cc_source *source;
    uint64_t bits[9], row, size;
    unsigned color[3], frames;
    uint8_t digest[64];
    uint32_t next[8];
};
struct run {
    struct cc_scratch index;
    unsigned limit;
    struct sample *samples;
    uint32_t first[8][256];
    size_t n, cap;
    uint64_t findings, examined, skipped, comparisons;
    struct cc_source *source;
    const char *path;
    bool details, checking, rebuilding, progress;
    unsigned checks;
    gint64 last_report;
    uint64_t resume, complete, saved_findings, saved_skipped;
    off_t committed;
    GChecksum *evidence;
    const char *expected;
};

static void display(const char *text)
{
    while (*text) {
        unsigned char c = *text++;
        if (c < 32 || c >= 127 || c == '%')
            printf("%%%02X", c);
        else
            putchar(c);
    }
}
static void issue(struct run *r, const char *path, const char *reason)
{
    ++r->findings;
    printf("review\t");
    display(path);
    putchar('\t');
    display(reason);
    if (r->details) {
        printf("\t%s", r->source->uuid);
    }
    putchar('\n');
}

static void field_issue(void *data, const char *reason)
{
    struct run *r = data;
    issue(r, r->path, reason);
}

static void skip(struct run *r, const char *reason)
{
    if (r->rebuilding) {
        return;
    }
    ++r->skipped;
    printf("skipped\t");
    display(r->path);
    putchar('\t');
    display(reason);
    printf("\t%s\n", r->source->uuid);
}

/* Native content-type identifiers and raw-byte guessing differ across
 * platforms. Recognize unambiguous file signatures before asking GIO.
 * Do not infer the document type of a container from ZIP magic alone. */
static const char *signature(const uint8_t *bytes, size_t n)
{
    if (n >= 8 && !memcmp(bytes, "\211PNG\r\n\032\n", 8))
        return "image/png";
    if (n >= 3 && !memcmp(bytes, "\377\330\377", 3))
        return "image/jpeg";
    if (n >= 6 && (!memcmp(bytes, "GIF87a", 6) || !memcmp(bytes, "GIF89a", 6)))
        return "image/gif";
    if (n >= 12 && !memcmp(bytes, "RIFF", 4) && !memcmp(bytes + 8, "WEBP", 4))
        return "image/webp";
    if (n >= 5 && !memcmp(bytes, "%PDF-", 5))
        return "application/pdf";
    return NULL;
}
static const char *extension_type(const char *path)
{
    static const struct {
        const char *suffix, *mime;
    } types[] = {{".png", "image/png"},      {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"},
                 {".jpe", "image/jpeg"},     {".gif", "image/gif"},  {".webp", "image/webp"},
                 {".pdf", "application/pdf"}};
    const char *suffix = strrchr(path, '.');
    if (suffix)
        for (size_t i = 0; i < G_N_ELEMENTS(types); i++)
            if (!g_ascii_strcasecmp(suffix, types[i].suffix))
                return types[i].mime;
    return NULL;
}

static void quality(struct run *r, struct cc_entry *e, const char *file)
{
    if ((r->checks & CC_CHECK_DATES) &&
        (e->mtime_ns <= 0 || e->mtime_ns / 1000000000 > (int64_t)time(NULL) + 86400)) {
        g_autofree char *reason = g_strdup_printf("Modification time %" PRId64
                                                  " ns is missing, before 1970 or in the future",
                                                  e->mtime_ns);
        issue(r, e->path, reason);
    }
    if ((r->checks & CC_CHECK_FIELDS) && (e->meta_flags & CC_META_PARTIAL))
        issue(r, e->path, "Some source metadata was unavailable during indexing");
    if (!(r->checks & CC_CHECK_LIVE))
        return;
    if (!file) {
        issue(r, e->path,
              "Content type and embedded fields unavailable. Reconnect or refresh this file");
        ++r->skipped;
        return;
    }
    g_autofree uint8_t *bytes = g_malloc(262144);
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        issue(r, e->path, "Cannot read type information");
        return;
    }
    struct stat st;
    ssize_t n = read(fd, bytes, 262144);
    bool valid = !fstat(fd, &st) && cc_stat_matches(&st, e);
    close(fd);
    if (!valid) {
        issue(r, e->path, "File changed. Embedded metadata unavailable until refreshed");
        ++r->skipped;
        return;
    }
    if (n <= 0) {
        issue(r, e->path, "No readable signature");
        return;
    }
    if (r->checks & CC_CHECK_EMBEDDED)
        cc_capture_fields(bytes, (size_t)n, (uint64_t)n == e->key.size, field_issue, r);
    if (!(r->checks & CC_CHECK_TYPE))
        return;
    const char *actual = signature(bytes, (size_t)n);
    const char *expected = extension_type(e->path);
    g_autofree char *type = NULL, *name = NULL, *type_mime = NULL, *name_mime = NULL;
    if (!actual) {
        gboolean uncertain = FALSE;
        type = g_content_type_guess(NULL, bytes, (gsize)n, &uncertain);
        if (!type || uncertain || g_content_type_is_unknown(type)) {
            issue(r, e->path, "Signature inconclusive");
            return;
        }
        type_mime = g_content_type_get_mime_type(type);
        actual = type_mime ? type_mime : type;
    }
    if (!expected) {
        name = g_content_type_guess(e->path, NULL, 0, NULL);
        if (name && !g_content_type_is_unknown(name)) {
            if (type && (g_content_type_is_a(type, name) || g_content_type_is_a(name, type)))
                return;
            name_mime = g_content_type_get_mime_type(name);
            expected = name_mime ? name_mime : name;
        }
    }
    if (!expected || strcmp(actual, expected)) {
        g_autofree char *reason = g_strdup_printf("File name suggests %s, signature suggests %s",
                                                  expected ? expected : "unknown", actual);
        issue(r, e->path, reason);
    }
}

static int intensity(guchar *pixel)
{
    return 3 * pixel[0] + 6 * pixel[1] + pixel[2];
}

static bool gradients(struct sample *a, GdkPixbuf *image)
{
    g_autoptr(GdkPixbuf) small =
        image ? gdk_pixbuf_scale_simple(image, 9, 8, GDK_INTERP_BILINEAR) : NULL;
    if (!small) {
        return false;
    }
    int channels = gdk_pixbuf_get_n_channels(small);
    uint64_t bits = 0;
    for (int y = 0; y < 8; y++) {
        guchar *p = gdk_pixbuf_get_pixels(small) + y * gdk_pixbuf_get_rowstride(small);
        for (int x = 0; x < 8; x++, p += channels) {
            bits = (bits << 1) | (intensity(p) > intensity(p + channels));
            if (!a->frames) {
                for (int c = 0; c < 3; ++c) {
                    a->color[c] += p[c];
                }
            }
        }
    }
    a->bits[a->frames++] = bits;
    return true;
}

/* At most seven changed leading gradients guarantees a shared 8-bit
 * bucket. Compare later frames or pages independently when available. */
static int similar(struct run *r, struct cc_entry *e, const char *file, struct cc_error *err)
{
    struct sample a = {.source = r->source, .row = e->row, .size = e->key.size};
    memcpy(a.digest, e->key.sha512, sizeof(a.digest));
    int count = 1;
    g_autoptr(GdkPixbuf) image = cc_review_image(file, 0, r->limit, &count);
    if (!gradients(&a, image)) {
        skip(r, "Unsupported input or unavailable image, PDF or video sample");
        return 0;
    }
    int samples = MIN(count, (int)r->limit);
    for (int i = 1; i < samples; ++i) {
        int position = ((int64_t)i * (count - 1) + (samples - 1) / 2) / (samples - 1);
        if (cc_manual_priority(err)) {
            return -1;
        }
        int ignored = 0;
        g_autoptr(GdkPixbuf) next = cc_review_image(file, position, r->limit, &ignored);
        if (!gradients(&a, next)) {
            skip(r, "A later page or frame could not be decoded");
            return 0;
        }
    }
    struct stat after;
    if (lstat(file, &after) || !cc_stat_matches(&after, e)) {
        skip(r, "File changed during sampling");
        return 0;
    }
    if (r->n == r->cap) {
        size_t cap = r->cap ? 2 * r->cap : 256;
        if (cap <= r->cap || cap > UINT32_MAX || cap > SIZE_MAX / sizeof(*r->samples)) {
            return cc_fail(err, "Choose a smaller scope");
        }
        struct sample *next = cc_scratch_grow(&r->index, cap, sizeof(*next));
        if (!next) {
            return cc_fail(err, "Cannot extend similarity index");
        }
        r->cap = cap;
        r->samples = next;
    }
    for (unsigned b = 0; b < 8; b++) {
        uint32_t *head = &r->first[b][(a.bits[0] >> (8 * b)) & 255];
        for (uint32_t i = r->rebuilding ? 0 : *head; i; i = r->samples[i - 1].next[b]) {
            if (!(++r->comparisons % 2048) && cc_manual_priority(err)) {
                return -1;
            }
            struct sample *prior = &r->samples[i - 1];
            uint64_t diff = a.bits[0] ^ prior->bits[0];
            int distance = __builtin_popcountll(diff);
            if (distance > 7 || !memcmp(prior->digest, a.digest, 64)) {
                continue;
            }
            unsigned first = 0;
            while (first < b && ((diff >> (8 * first)) & 255)) {
                first++;
            }
            if (first != b) {
                continue;
            }
            int color = 0;
            for (int c = 0; c < 3; ++c) {
                color += abs((int)a.color[c] - (int)prior->color[c]);
            }
            unsigned common = MIN(a.frames, prior->frames);
            for (unsigned j = 1; j < common; ++j) {
                distance += __builtin_popcountll(a.bits[j] ^ prior->bits[j]);
            }
            if ((unsigned)distance > 7 * common || color > 64 * 112) {
                continue;
            }
            struct cc_entry other = {0};
            if (cc_row_meta(prior->source->catalog, prior->row, &other, err)) {
                return -1;
            }
            ++r->findings;
            printf("candidate\t");
            display(other.path);
            putchar('\t');
            display(e->path);
            printf("\t%d of %u gradients differ across %u sample(s), %" PRIu64 " vs %" PRIu64
                   " bytes, distinct SHA-512",
                   distance, common * 64, common, prior->size, a.size);
            if (r->details) {
                printf("\t%s\t%s", prior->source->uuid, a.source->uuid);
            }
            putchar('\n');
            cc_entry_clear(&other);
        }
        a.next[b] = *head;
        *head = (uint32_t)(r->n + 1);
    }
    r->samples[r->n++] = a;
    return 0;
}

static char *checkpoint_hash(GChecksum *evidence, uint64_t complete, uint64_t findings,
                             uint64_t skipped)
{
    g_autoptr(GChecksum) prefix = g_checksum_copy(evidence);
    uint64_t counters[] = {complete, findings, skipped};
    g_checksum_update(prefix, (const guchar *)counters, sizeof(counters));
    return g_strdup(g_checksum_get_string(prefix));
}

static void report_item(struct run *r)
{
    if (!r->progress)
        return;
    gint64 now = g_get_monotonic_time();
    if (r->last_report && now - r->last_report < 150000)
        return;
    r->last_report = now;
    struct cc_manual_progress item = {.examined = r->examined,
                                      .findings = r->findings,
                                      .skipped = r->skipped,
                                      .rebuilding = r->rebuilding};
    _Static_assert(sizeof(item) <= 512, "Atomic manual progress record");
    g_strlcpy(item.uuid, r->source->uuid, sizeof(item.uuid));
    /* Never turn a truncated path into an inspection target. */
    if (strlen(r->path) < sizeof(item.path))
        g_strlcpy(item.path, r->path, sizeof(item.path));
    ssize_t sent = write(3, &item, sizeof(item));
    if (sent < 0 && errno != EAGAIN && errno != EINTR)
        r->progress = false;
}

static int examine(void *context, struct cc_source *s, struct cc_entry *e, struct cc_error *err)
{
    struct run *r = context;
    r->source = s;
    r->path = e->path;
    r->examined++;
    r->rebuilding = r->examined <= r->resume;
    if (cc_manual_priority(err)) {
        return -1;
    }
    report_item(r);
    bool live = !r->checking || (r->checks & CC_CHECK_LIVE);
    g_autofree char *path = live && s->online ? cc_join(s->binding, e->path) : NULL;
    g_autofree char *resolved = path ? realpath(path, NULL) : NULL;
    struct stat st;
    bool available = resolved && !strcmp(path, resolved) && !lstat(path, &st) &&
                     S_ISREG(st.st_mode) && cc_stat_matches(&st, e) && !access(path, R_OK);
    if (r->checking) {
        if (!r->rebuilding) {
            quality(r, e, available ? path : NULL);
        }
    } else if (!available || !e->verified || !e->key.size) {
        skip(r, !s->online     ? "Source offline"
                : !available   ? "Changed or inaccessible file"
                : !e->verified ? "Unverified file"
                               : "Empty file");
    } else if (similar(r, e, path, err)) {
        return -1;
    }
    if (ferror(stdout)) {
        return cc_fail(err, "Cannot write analysis results");
    }
    if (r->evidence) {
        /* Revalidate the prefix before accepting any new findings. Similarity
         * needs its earlier samples but never compares old pairs twice. */
        const guint8 state = available;
        g_checksum_update(r->evidence, (const guchar *)s->uuid, -1);
        g_checksum_update(r->evidence, (const guchar *)e->path, strlen(e->path) + 1);
        g_checksum_update(r->evidence, &state, 1);
        g_checksum_update(r->evidence, (const guchar *)&r->n, sizeof(r->n));
        if (r->resume && r->examined == r->resume) {
            g_autofree char *hash =
                checkpoint_hash(r->evidence, r->resume, r->findings, r->skipped);
            if (strcmp(r->expected, hash)) {
                return cc_fail(err, "Evidence changed. Review the current scope and start again");
            }
        }
        r->committed = ftello(stdout);
        r->complete = r->examined;
        r->saved_findings = r->findings;
        r->saved_skipped = r->skipped;
    }
    return 0;
}

/* Read only the anonymous descriptor inherited from this launch. Bound
 * allocation before parsing, including malicious runs of empty fields. */
static int receive_scope(char **storage, char ***fields, struct cc_error *err)
{
    struct stat s;
    struct cc_manual_scope_header h;
    if (fstat(STDIN_FILENO, &s) || !S_ISREG(s.st_mode) || s.st_nlink ||
        s.st_uid != geteuid() || (s.st_mode & 0077) ||
        fread(&h, 1, sizeof(h), stdin) != sizeof(h) ||
        memcmp(h.magic, CC_MANUAL_SCOPE_MAGIC, sizeof(h.magic)))
        return cc_fail(err, "Missing or invalid private analysis input");
    uint32_t count = GUINT32_FROM_LE(h.fields_le), bytes = GUINT32_FROM_LE(h.bytes_le);
    if (count < 2 || count > CC_MANUAL_SCOPE_FIELDS || bytes < count ||
        bytes > CC_MANUAL_SCOPE_BYTES || s.st_size != (off_t)(sizeof(h) + bytes))
        return cc_fail(err, "Invalid analysis input size");
    *storage = g_try_malloc(bytes);
    *fields = g_try_new0(char *, count + 1);
    if (!*storage || !*fields || fread(*storage, 1, bytes, stdin) != bytes ||
        fgetc(stdin) != EOF || ferror(stdin))
        return cc_fail(err, "Cannot read complete analysis input");
    char *start = *storage, *end = start + bytes;
    for (uint32_t i = 0; i < count; ++i) {
        char *nul = memchr(start, 0, (size_t)(end - start));
        if (!nul)
            return cc_fail(err, "Incomplete analysis selection");
        (*fields)[i] = start;
        start = nul + 1;
    }
    return start == end ? (int)count : cc_fail(err, "Unexpected analysis fields");
}

int analysis(const char *op, const char *project, int n, char **args, struct cc_error *err)
{
    struct cc_project p = {0};
    struct run r = {.checking = !strcmp(op, "quality"), .details = n > 2};
    const char *review = NULL;
    g_auto(GStrv) checkpoint = NULL;
    g_autoptr(GChecksum) evidence = NULL;
    if (n >= 2 && !strcmp(args[0], "--progress-pipe")) {
        struct stat st;
        int flags = fcntl(3, F_GETFL);
        r.progress = flags >= 0 && (flags & O_NONBLOCK) && !fstat(3, &st) && S_ISFIFO(st.st_mode);
        --n;
        ++args;
    }
    if (n >= 2 && !strcmp(args[0], "--review")) {
        review = args[1];
        n -= 2;
        args += 2;
        evidence = g_checksum_new(G_CHECKSUM_SHA256);
        g_checksum_update(evidence, (const guchar *)review, -1);
        r.evidence = evidence;
        if (n >= 2 && !strcmp(args[0], "--resume")) {
            checkpoint = g_strsplit(args[1], ":", 6);
            if (g_strv_length(checkpoint) != 5 || strcmp(checkpoint[0], review) ||
                !g_ascii_string_to_unsigned(checkpoint[1], 10, 1, INT64_MAX, &r.resume, NULL) ||
                !g_ascii_string_to_unsigned(checkpoint[2], 10, 0, INT64_MAX, &r.findings, NULL) ||
                !g_ascii_string_to_unsigned(checkpoint[3], 10, 0, r.resume, &r.skipped, NULL) ||
                strlen(checkpoint[4]) != 64) {
                return cc_fail(err, "Checkpoint does not match the reviewed analysis");
            }
            r.expected = checkpoint[4];
            n -= 2;
            args += 2;
        }
    }
    g_autofree char *storage = NULL;
    g_autofree char **fields = NULL;
    if (n && !strcmp(args[0], "--scope-fd")) {
        if (!review || n != 1)
            return cc_fail(err, "Private analysis needs a single reviewed selection");
        n = receive_scope(&storage, &fields, err);
        if (n < 0)
            return -1;
        args = fields;
    }
    int admission = cc_guard("scan/manual admission", true, err);
    if (admission < 0) {
        return cc_fail(err, "A scan or another analysis is running. Nothing was queued");
    }
    int rc = -1;
    if (cc_manual_priority(err) || cc_project_read(project, &p, err) || cc_open_sources(&p, err)) {
        goto done;
    }
#ifdef __linux__
    if (cc_media_sandbox(NULL, &p, err) < 0)
        goto done;
#endif
    int first = n >= 2 && !strcmp(args[0], "--kind") ? 2 : 0;
    r.limit = n >= first + 2 && !strcmp(args[first], "--samples")
                  ? (unsigned)(args[first + 1][0] - '0') : 3;
    r.checks = n >= first + 2 && !strcmp(args[first], "--checks")
                   ? cc_quality_checks(args[first + 1]) : CC_CHECK_ALL;
    rc = cc_manual_walk(&p, op, n, args, review, examine, &r, err);
    if (!rc) {
        rc = cc_manual_priority(err);
    }
    if (!rc && r.complete < r.resume) {
        rc = cc_fail(err, "Checkpoint exceeds the selected scope");
    }
    if (rc && review && !cc_cancelled && r.complete && r.complete >= r.resume &&
        g_str_has_prefix(err->message, "Scan requested.")) {
        g_autofree char *hash =
            checkpoint_hash(evidence, r.complete, r.saved_findings, r.saved_skipped);
        printf("checkpoint\t%s:%" PRIu64 ":%" PRIu64 ":%" PRIu64 ":%s\t%jd\n", review, r.complete,
               r.saved_findings, r.saved_skipped, hash, (intmax_t)r.committed);
    }
    printf("%s\t%" PRIu64 "\tfindings\t%" PRIu64 "\tskipped\t%" PRIu64 "\n",
           rc ? "incomplete" : "examined", r.examined, r.findings, r.skipped);
    if (fflush(stdout) || ferror(stdout)) {
        rc = cc_fail(err, "Analysis results incomplete. Check free space");
    }
done:
    cc_scratch_clear(&r.index);
    cc_project_close(&p);
    close(admission);
    return rc;
}
