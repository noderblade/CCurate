#include "reader.h"
#include <fcntl.h>
#include <gio/gio.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct sample {
    uint64_t bits, row;
    uint8_t digest[64];
    uint32_t next[8];
};
struct run {
    struct sample *samples;
    uint32_t first[8][256];
    size_t n, cap;
    uint64_t findings, examined, skipped;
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
    if (r->findings++ < 1000) {
        printf("review\t");
        display(path);
        putchar('\t');
        display(reason);
        putchar('\n');
    }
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
    if (e->mtime_ns <= 0 || e->mtime_ns / 1000000000 > (int64_t)time(NULL) + 86400)
        issue(r, e->path, "Modification time is missing, before 1970 or in the future");
    if (!file) {
        issue(r, e->path, "Content type unavailable");
        return;
    }
    uint8_t bytes[64] = {0};
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        issue(r, e->path, "Cannot read type information");
        return;
    }
    ssize_t n = read(fd, bytes, sizeof(bytes));
    close(fd);
    if (n <= 0) {
        issue(r, e->path, "No readable signature");
        return;
    }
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

/* Advisory image distance only. Eight disjoint 8-bit buckets guarantee at
 * least one identical bucket for a pair with at most seven different bits. */
static int similar(struct run *r, struct cc_catalog *catalog, struct cc_entry *e, const char *file,
                   struct cc_error *err)
{
    g_autoptr(GdkPixbuf) image = file ? thumbnail(file, 256, false) : NULL;
    g_autoptr(GdkPixbuf) small =
        image ? gdk_pixbuf_scale_simple(image, 9, 8, GDK_INTERP_BILINEAR) : NULL;
    if (!small) {
        r->skipped++;
        return 0;
    }
    int channels = gdk_pixbuf_get_n_channels(small);
    uint64_t bits = 0;
    for (int y = 0; y < 8; y++) {
        guchar *p = gdk_pixbuf_get_pixels(small) + y * gdk_pixbuf_get_rowstride(small);
        for (int x = 0; x < 8; x++, p += channels)
            bits = (bits << 1) | (intensity(p) > intensity(p + channels));
    }
    if (r->n == r->cap) {
        size_t cap = r->cap ? 2 * r->cap : 256;
        if (cap > UINT32_MAX)
            return cc_fail(err, "Choose a smaller scope");
        struct sample *next = realloc(r->samples, cap * sizeof(*next));
        if (!next)
            return cc_fail(err, "Out of memory");
        r->cap = cap;
        r->samples = next;
    }
    struct sample *a = &r->samples[r->n];
    a->row = e->row;
    a->bits = bits;
    memcpy(a->digest, e->key.sha512, 64);
    for (unsigned b = 0; b < 8; b++) {
        uint32_t *head = &r->first[b][(bits >> (8 * b)) & 255];
        for (uint32_t i = *head; i && !cc_cancelled; i = r->samples[i - 1].next[b]) {
            struct sample *prior = &r->samples[i - 1];
            uint64_t diff = bits ^ prior->bits;
            int distance = __builtin_popcountll(diff);
            if (distance > 7 || !memcmp(prior->digest, a->digest, 64))
                continue;
            unsigned first = 0;
            while (first < b && ((diff >> (8 * first)) & 255))
                first++;
            if (first != b)
                continue;
            if (r->findings++ < 1000) {
                struct cc_entry other = {0};
                if (cc_row_meta(catalog, prior->row, &other, err))
                    return -1;
                printf("candidate\t");
                display(other.path);
                putchar('\t');
                display(e->path);
                printf("\t%d of 64 image gradients differ, distinct SHA-512\n", distance);
                cc_entry_clear(&other);
            }
        }
        a->next[b] = *head;
        *head = (uint32_t)(r->n + 1);
    }
    r->n++;
    return 0;
}

int analysis(const char *op, const char *project, const char *uuid, const char *scope,
             struct cc_error *err)
{
    struct cc_project p = {0};
    struct run r = {0};
    int rc = -1;
    if (cc_guard("scan/manual admission", true, err) < 0)
        return -1;
    if (cc_project_read(project, &p, err) || cc_open_sources(&p, err))
        goto done;
    int id = cc_source_id(&p, uuid);
    if (id < 0 || !p.sources[id].catalog || (*scope && !cc_valid_path(scope))) {
        cc_fail(err, "Select an available source and relative scope");
        goto done;
    }
    struct cc_source *s = p.sources + id;
    if (cc_guard(s->file, false, err) < 0)
        goto done;
    for (uint64_t row = 0; row < s->info->rows; row++) {
        if (!(row % 32)) {
            int fd = cc_guard("scan priority", true, err);
            if (fd < 0) {
                cc_fail(err, "Analysis incomplete. Run again explicitly after scanning");
                goto done;
            }
            close(fd);
        }
        if (cc_cancelled) {
            cc_fail(err, "Cancelled. Partial results are incomplete");
            goto done;
        }
        struct cc_entry e = {0};
        if (cc_row(s->catalog, row, &e, err))
            goto done;
        if (e.kind == CC_FILE && (!*scope || cc_under(scope, e.path))) {
            r.examined++;
            g_autofree char *path = s->online ? cc_join(s->binding, e.path) : NULL;
            g_autofree char *resolved = path ? realpath(path, NULL) : NULL;
            struct stat st;
            bool available =
                resolved && !strcmp(path, resolved) && !lstat(path, &st) && S_ISREG(st.st_mode);
            const char *input = available ? path : NULL;
            if (!strcmp(op, "quality"))
                quality(&r, &e, input);
            else if (!e.verified)
                r.skipped++;
            else if (similar(&r, s->catalog, &e, input, err)) {
                cc_entry_clear(&e);
                goto done;
            }
        }
        cc_entry_clear(&e);
    }
    printf("examined\t%" PRIu64 "\tfindings\t%" PRIu64 "\tskipped\t%" PRIu64 "\n", r.examined,
           r.findings, r.skipped);
    if (r.findings > 1000)
        puts("Showing first 1000 findings. Narrow the scope to inspect further.");
    rc = 0;
done:
    free(r.samples);
    cc_project_close(&p);
    return rc;
}
