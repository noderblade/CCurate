/* Durable local continuation for scan-interrupted manual analysis.
 * Only committed findings are copied. The sealed prefix and scope are
 * checked with bounded memory before being returned to the GTK tab. */
#include "manual_pause.h"

static gboolean valid_marker(const char *token)
{
    g_auto(GStrv) fields = g_strsplit(token, ":", 6);
    guint64 count, ignored;
    return g_strv_length(fields) == 5 && strlen(fields[0]) == 64 && strlen(fields[4]) == 64 &&
           strspn(fields[0], "0123456789abcdef") == 64 &&
           strspn(fields[4], "0123456789abcdef") == 64 &&
           g_ascii_string_to_unsigned(fields[1], 10, 1, G_MAXINT64, &count, NULL) &&
           g_ascii_string_to_unsigned(fields[2], 10, 0, G_MAXINT64, &ignored, NULL) &&
           g_ascii_string_to_unsigned(fields[3], 10, 0, count, &ignored, NULL);
}

void cc_finding_clear(struct cc_manual_finding *item)
{
    g_free(item->wire);
    g_free(item->path[0]);
    g_free(item->path[1]);
    g_free(item->reason);
    *item = (struct cc_manual_finding){0};
}

enum cc_finding_result cc_manual_next(FILE *file, struct cc_manual_finding *item)
{
    *item = (struct cc_manual_finding){0};
    g_autoptr(GString) line = g_string_new(NULL);
    char part[4096];
    long start = ftell(file);
    if (start < 0)
        return CC_FINDING_ERROR;
    while (fgets(part, sizeof(part), file)) {
        g_string_append(line, part);
        if (line->len && line->str[line->len - 1] == '\n')
            break;
    }
    if (ferror(file) || (long)line->len != ftell(file) - start)
        return CC_FINDING_ERROR;
    if (!line->len)
        return CC_FINDING_END;
    if (line->str[line->len - 1] != '\n')
        return CC_FINDING_ERROR;
    g_string_truncate(line, line->len - 1);
    g_auto(GStrv) entry = g_strsplit(line->str, "\t", 7);
    if (!entry[0])
        return CC_FINDING_ERROR;
    if (!strcmp(entry[0], "checkpoint") || !strcmp(entry[0], "examined") ||
        !strcmp(entry[0], "incomplete"))
        return CC_FINDING_END;
    gboolean pair = !strcmp(entry[0], "candidate");
    gboolean skipped = !strcmp(entry[0], "skipped");
    if ((!pair && !skipped && strcmp(entry[0], "review")) ||
        g_strv_length(entry) != (pair ? 6u : 4u))
        return CC_FINDING_ERROR;
    guint reason = pair ? 3 : 2;
    for (guint i = 0; i < (pair ? 2u : 1u); ++i) {
        const char *id = entry[reason + 1 + i];
        item->path[i] = g_uri_unescape_string(entry[i + 1], NULL);
        if (!cc_valid_path(item->path[i]) || !g_uuid_string_is_valid(id)) {
            cc_finding_clear(item);
            return CC_FINDING_ERROR;
        }
        g_strlcpy(item->source[i], id, sizeof(item->source[i]));
    }
    item->reason = g_uri_unescape_string(entry[reason], NULL);
    if (!item->reason || !*item->reason) {
        cc_finding_clear(item);
        return CC_FINDING_ERROR;
    }
    item->pair = pair;
    item->skipped = skipped;
    item->wire = g_string_free(g_steal_pointer(&line), FALSE);
    return CC_FINDING_ROW;
}

/* The final summary and optional checkpoint fit in 512 bytes, regardless
 * of the number or size of preceding findings. Start at a full row. */
gboolean cc_manual_footer(FILE *file, const char *token, struct cc_manual_totals *result)
{
    *result = (struct cc_manual_totals){0};
    if (!file || fseek(file, 0, SEEK_END))
        return FALSE;
    long end = ftell(file);
    if (end <= 0)
        return FALSE;
    char tail[514];
    size_t count = (size_t)MIN(end, 513L);
    if (fseek(file, end - (long)count, SEEK_SET) || fread(tail, 1, count, file) != count ||
        memchr(tail, 0, count) || tail[count - 1] != '\n')
        return FALSE;
    tail[count - 1] = 0;
    char *summary = strrchr(tail, '\n');
    if (!summary && end > (long)count)
        return FALSE;
    if (summary)
        *summary++ = 0;
    else
        summary = tail;
    g_auto(GStrv) fields = g_strsplit(summary, "\t", 7);
    if (g_strv_length(fields) != 6 ||
        (strcmp(fields[0], "examined") && strcmp(fields[0], "incomplete")) ||
        strcmp(fields[2], "findings") || strcmp(fields[4], "skipped") ||
        !g_ascii_string_to_unsigned(fields[1], 10, 0, G_MAXUINT64, &result->examined, NULL) ||
        !g_ascii_string_to_unsigned(fields[3], 10, 0, G_MAXUINT64, &result->findings, NULL) ||
        !g_ascii_string_to_unsigned(fields[5], 10, 0, result->examined, &result->skipped, NULL))
        return FALSE;
    result->incomplete = !strcmp(fields[0], "incomplete");
    if (!result->incomplete || summary == tail)
        return TRUE;
    const char *line = strrchr(tail, '\n');
    if (!line && end > (long)count)
        return TRUE;
    line = line ? line + 1 : tail;
    if (!g_str_has_prefix(line, "checkpoint\t"))
        return TRUE;
    g_auto(GStrv) parts = g_strsplit(line, "\t", 4);
    guint64 position = end - (long)count + (line - tail);
    if (!token || strlen(token) != 64 || g_strv_length(parts) != 3 ||
        !g_str_has_prefix(parts[1], token) || !valid_marker(parts[1]) ||
        strlen(parts[1]) >= sizeof(result->checkpoint) ||
        !g_ascii_string_to_unsigned(parts[2], 10, 0, position, &result->committed, NULL))
        return FALSE;
    g_strlcpy(result->checkpoint, parts[1], sizeof(result->checkpoint));
    return TRUE;
}

#ifdef G_OS_UNIX
#include <fcntl.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/mman.h>
#endif
#include <unistd.h>

struct header {
    char magic[8], snapshot[65], checkpoint[256];
    guint8 lengths[16];
};
enum { DIGEST = 32 };

size_t cc_manual_scope_size(const char *const *args, size_t count)
{
    if (count < 2 || count > G_MAXINT - 8)
        return 0;
    size_t bytes = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t length = strlen(args[i]) + 1;
        if (length > G_MAXSSIZE - sizeof(struct cc_manual_scope_header) - bytes)
            return 0;
        bytes += length;
    }
    return bytes;
}

/* Never give the helper a pathname to reopen. Keep small inputs in
 * memory on Linux. Use an anonymous temporary file for larger selections
 * so the transport need not reserve RAM for the entire selection. The
 * launcher owns the returned fd. */
int cc_manual_scope_stream(const char *const *args, const atomic_int *cancel, struct cc_error *err)
{
    size_t count = g_strv_length((char **)args);
    size_t bytes = cc_manual_scope_size(args, count);
    if (!bytes)
        return cc_fail(err, "Invalid or unrepresentable analysis selection");
    FILE *stream = NULL;
#if defined(__linux__) && defined(MFD_CLOEXEC)
    int memory = bytes <= 16 * 1024 * 1024 ? memfd_create("ccurate-analysis", MFD_CLOEXEC) : -1;
    if (memory >= 0) {
        if (!fchmod(memory, 0600))
            stream = fdopen(memory, "w+b");
        if (!stream)
            close(memory);
    }
#endif
    if (!stream)
        stream = tmpfile();
    if (!stream)
        return cc_fail(err, "Cannot create private analysis input");
    struct cc_manual_scope_header h = {.magic = CC_MANUAL_SCOPE_MAGIC,
                                        .fields_le = GUINT64_TO_LE(count),
                                        .bytes_le = GUINT64_TO_LE(bytes)};
    gboolean ok = fwrite(&h, 1, sizeof(h), stream) == sizeof(h);
    for (size_t i = 0; ok && i < count; ++i) {
        if (cancel && !(i % 1024) && atomic_load(cancel)) {
            fclose(stream);
            return cc_fail(err, "Scope preparation cancelled");
        }
        size_t length = strlen(args[i]) + 1;
        ok = fwrite(args[i], 1, length, stream) == length;
    }
    int fd = -1;
    if (ok && !fflush(stream) && !fseek(stream, 0, SEEK_SET))
        fd = fcntl(fileno(stream), F_DUPFD_CLOEXEC, 4);
    fclose(stream);
    return fd < 0 ? cc_fail(err, "Cannot prepare private analysis input") : fd;
}

char *cc_pause_path(const char *project, const char *tool)
{
    g_autofree char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, project, -1);
    g_autofree char *name = g_strdup_printf("%s-%s", hash, tool);
    return g_build_filename(g_get_user_state_dir(), "ccurate", "paused", name, NULL);
}

void cc_pause_free(gpointer data)
{
    struct cc_paused_review *saved = data;
    if (!saved) {
        return;
    }
    if (saved->prefix) {
        fclose(saved->prefix);
    }
    g_ptr_array_unref(saved->pairs);
    cc_scratch_clear(&saved->scope);
    g_free(saved->checkpoint);
    g_free(saved);
}

static FILE *read_header(const char *path, struct header *h, const char *snapshot)
{
    int fd = g_open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0);
    if (fd < 0) {
        return NULL;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_nlink != 1 ||
        (st.st_mode & 077)) {
        close(fd);
        return NULL;
    }
    FILE *in = fdopen(fd, "rb");
    if (!in) {
        close(fd);
        return NULL;
    }
    if (fread(h, sizeof(*h), 1, in) != 1 || memcmp(h->magic, "CCPAUS1", 8) || h->snapshot[64] ||
        (snapshot && strcmp(h->snapshot, snapshot)) || h->checkpoint[sizeof(h->checkpoint) - 1] ||
        !valid_marker(h->checkpoint)) {
        fclose(in);
        return NULL;
    }
    return in;
}

/* A successful new project observation invalidates earlier work. Never
 * show a historical prefix under a replacement binding or catalog. */
void cc_pause_expire(const char *project, const char *snapshot)
{
    if (strlen(snapshot) != 64)
        return;
    const char *tools[] = {"similarity", "quality"};
    for (guint i = 0; i < G_N_ELEMENTS(tools); ++i) {
        g_autofree char *path = cc_pause_path(project, tools[i]);
        struct header h;
        FILE *in = read_header(path, &h, NULL);
        if (!in)
            continue;
        struct stat opened, current;
        if (strcmp(h.snapshot, snapshot) && !fstat(fileno(in), &opened) &&
            !g_lstat(path, &current) && current.st_ino == opened.st_ino &&
            current.st_dev == opened.st_dev) {
            g_unlink(path);
        }
        fclose(in);
    }
}

gboolean cc_pause_current(const char *path, const char *snapshot)
{
    struct header h;
    FILE *in = read_header(path, &h, snapshot);
    if (!in) {
        return FALSE;
    }
    fclose(in);
    return TRUE;
}

static gboolean copy_findings(FILE *in, FILE *out, guint64 size, GChecksum *sum,
                              GCancellable *cancel)
{
    guint8 buffer[65536];
    while (size) {
        gsize n = MIN(sizeof(buffer), size);
        if ((cancel && g_cancellable_is_cancelled(cancel)) || fread(buffer, 1, n, in) != n ||
            fwrite(buffer, 1, n, out) != n) {
            return FALSE;
        }
        g_checksum_update(sum, buffer, n);
        size -= n;
    }
    return TRUE;
}

static GChecksum *digest_header(const struct header *h)
{
    GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA256);
    g_checksum_update(sum, (const guchar *)h, sizeof(*h));
    return sum;
}

gboolean cc_pause_record(char **args, const char *snapshot, FILE *file, gboolean cancelled,
                         gboolean success)
{
    if (g_strv_length(args) < 7 || strcmp(args[3], "--review") || strlen(args[4]) != 64) {
        return TRUE;
    }
    g_autofree char *path = cc_pause_path(args[2], args[1]);
    struct header h = {.magic = "CCPAUS1"};
    if (success || cancelled) {
        struct header prior;
        FILE *old = read_header(path, &prior, snapshot);
        if (old) {
            fclose(old);
            if (g_str_has_prefix(prior.checkpoint, args[4])) {
                return !g_unlink(path) || errno == ENOENT;
            }
        }
        return TRUE;
    }
    struct cc_manual_totals result;
    if (!cc_manual_footer(file, args[4], &result) || !*result.checkpoint)
        return TRUE;
    if (fseek(file, 0, SEEK_SET))
        return FALSE;
    g_strlcpy(h.checkpoint, result.checkpoint, sizeof(h.checkpoint));
    guint64 bytes = result.committed;
    g_strlcpy(h.snapshot, snapshot, sizeof(h.snapshot));
    guint start = !strcmp(args[5], "--resume") ? 7 : 5;
    gsize length = cc_manual_scope_size((const char *const *)args + start,
                                        g_strv_length(args) - start);
    if (!length)
        return FALSE;
    guint64 sizes[] = {GUINT64_TO_LE(length), GUINT64_TO_LE(bytes)};
    memcpy(h.lengths, sizes, sizeof(sizes));
    g_autofree char *dir = g_path_get_dirname(path);
    g_autofree char *stage = g_strconcat(path, ".XXXXXX", NULL);
    if (g_mkdir_with_parents(dir, 0700)) {
        return FALSE;
    }
    int fd = g_mkstemp_full(stage, O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) {
        return FALSE;
    }
    FILE *out = fdopen(fd, "wb");
    if (!out) {
        close(fd);
        g_unlink(stage);
        return FALSE;
    }
    /* The worker already owns all arguments. Stream them directly to the
     * sealed checkpoint instead of duplicating a potentially huge scope. */
    g_autoptr(GChecksum) sum = digest_header(&h);
    gboolean ok = fwrite(&h, sizeof(h), 1, out) == 1;
    for (guint i = start; ok && args[i]; ++i) {
        gsize len = strlen(args[i]) + 1;
        ok = fwrite(args[i], 1, len, out) == len;
        g_checksum_update(sum, (const guchar *)args[i], len);
    }
    ok = ok && copy_findings(file, out, bytes, sum, NULL);
    guint8 digest[DIGEST];
    gsize digest_size = sizeof(digest);
    g_checksum_get_digest(sum, digest, &digest_size);
    ok = ok && fwrite(digest, 1, digest_size, out) == digest_size && !fflush(out) && !fsync(fd);
    if (fclose(out) || !ok || g_rename(stage, path)) {
        g_unlink(stage);
        return FALSE;
    }
    int folder = g_open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
    if (folder >= 0) {
        fsync(folder);
        close(folder);
    }
    return TRUE;
}

struct cc_paused_review *cc_pause_open(const char *path, const char *snapshot, GCancellable *cancel)
{
    struct header h;
    FILE *in = read_header(path, &h, snapshot);
    if (!in) {
        return NULL;
    }
    guint64 sizes[2];
    memcpy(sizes, h.lengths, sizeof(sizes));
    guint64 length = GUINT64_FROM_LE(sizes[0]), size = GUINT64_FROM_LE(sizes[1]);
    struct stat st;
    if (length < 2 || length > G_MAXSSIZE || size > G_MAXLONG || fstat(fileno(in), &st) ||
        st.st_size < (off_t)(sizeof(h) + DIGEST) ||
        length + size != (guint64)st.st_size - sizeof(h) - DIGEST) {
        fclose(in);
        return NULL;
    }
    g_autoptr(GChecksum) sum = digest_header(&h);
    /* Validate the digest before interpreting field boundaries. All fields
     * borrow immutable bytes from one scratch buffer, including empty paths.
     * A missing terminator cannot trigger a giant string allocation. */
    struct cc_paused_review *saved = g_new0(struct cc_paused_review, 1);
    saved->pairs = g_ptr_array_new();
    char *raw = cc_scratch_grow(&saved->scope, length, 1);
    if (!raw) {
        fclose(in);
        cc_pause_free(saved);
        return NULL;
    }
    for (gsize done = 0; done < length;) {
        gsize len = MIN(length - done, 65536);
        if ((cancel && g_cancellable_is_cancelled(cancel)) ||
            fread(raw + done, 1, len, in) != len) {
            fclose(in);
            cc_pause_free(saved);
            return NULL;
        }
        g_checksum_update(sum, (const guchar *)raw + done, len);
        done += len;
    }
    saved->checkpoint = g_strdup(h.checkpoint);
    saved->prefix = tmpfile();
    saved->committed = (long)size;
    guint8 expected[DIGEST], actual[DIGEST];
    gsize n = sizeof(actual);
    gboolean ok = saved->prefix && copy_findings(in, saved->prefix, size, sum, cancel) &&
                  !fflush(saved->prefix) && fread(expected, 1, sizeof(expected), in) == n &&
                  fgetc(in) == EOF && !ferror(in);
    fclose(in);
    g_checksum_get_digest(sum, actual, &n);
    if (!ok || memcmp(actual, expected, n) || raw[length - 1]) {
        cc_pause_free(saved);
        return NULL;
    }
    for (gsize at = 0; at < length; at += strlen(raw + at) + 1) {
        if (saved->pairs->len >= G_MAXINT - 8 ||
            (cancel && !(saved->pairs->len % 4096) && g_cancellable_is_cancelled(cancel))) {
            cc_pause_free(saved);
            return NULL;
        }
        g_ptr_array_add(saved->pairs, raw + at);
    }
    for (guint i = 0; i < saved->pairs->len; i += 2) {
        const char *arg = g_ptr_array_index(saved->pairs, i);
        if (i + 1 >= saved->pairs->len) {
            cc_pause_free(saved);
            return NULL;
        }
        if (!strcmp(arg, "--matches")) {
            guint64 count;
            if (i + 2 >= saved->pairs->len ||
                !g_ascii_string_to_unsigned(g_ptr_array_index(saved->pairs, i + 1), 10, 1,
                                            saved->pairs->len - i - 2, &count, NULL)) {
                cc_pause_free(saved);
                return NULL;
            }
            i += (guint)count;
        } else if (!g_uuid_string_is_valid(arg) && (i || strcmp(arg, "--kind")) &&
                   (i > 2 || (strcmp(arg, "--checks") && strcmp(arg, "--samples")))) {
            cc_pause_free(saved);
            return NULL;
        }
    }
    return saved;
}
#endif
