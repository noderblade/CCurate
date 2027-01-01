/* A fresh reader process handles one explicitly requested tool. Only the
 * supplied local files can be opened. No path read from a catalog is used
 * as a file name. Decode the same bounded bytes that matched SHA-512. */
#include "win_media.h"
#include "reader.h"
#include "ccurate/embedded.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include "input.h"
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#endif

enum { max_input = 64 * 1024 * 1024, preview_side = 640, sample_side = 16 };

static int selected(struct cc_catalog *catalog, char *path, struct cc_entry *e,
                    struct cc_error *err)
{
    if (cc_reader_path(path, err))
        return -1;
    int rc = cc_lookup(catalog, path, e, err);
    if (rc < 0)
        return -1;
    if (rc || e->kind != CC_FILE)
        return cc_fail(err, "Choose an indexed regular file");
    return 0;
}

static int read_image(const struct cc_entry *e, const char *file, guchar **data,
                      struct cc_error *err)
{
    if (!e->verified || !e->key.size || e->key.size > max_input)
        return cc_fail(err, "Select a verified file from 1 byte to 64 MiB");
#ifdef _WIN32
    int fd = cc_windows_open(file, err);
    if (fd < 0)
        return -1;
    uint64_t length;
    bool valid = !cc_windows_size(fd, &length, err) && length == e->key.size;
#else
    int fd = open(file, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return cc_fail(err, "Cannot open the local file");
    struct stat st;
    bool valid = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= 0 &&
                 (uint64_t)st.st_size == e->key.size && !flock(fd, LOCK_SH | LOCK_NB);
#endif
    size_t size = (size_t)e->key.size;
    g_autofree guchar *bytes = valid ? g_try_malloc(size) : NULL;
    if (!bytes) {
        close(fd);
        return cc_fail(err, "Cannot read this file. Check its length and availability.");
    }
    size_t used = 0;
    while (used < size) {
        ssize_t got = read(fd, bytes + used, MIN(size - used, 1024 * 1024));
        if (got <= 0)
            break;
        used += (size_t)got;
    }
    guchar extra;
    valid = used == size && read(fd, &extra, 1) == 0;
    close(fd);
    char expected[129];
    cc_hex(e->key.sha512, sizeof(e->key.sha512), expected);
    g_autofree char *digest = valid ? g_compute_checksum_for_data(G_CHECKSUM_SHA512, bytes, size)
                                    : NULL;
    if (!digest || strcmp(expected, digest))
        return cc_fail(err, "Local bytes differ from the selected catalog entry");
    *data = g_steal_pointer(&bytes);
    return 0;
}

struct dimensions {
    int width, height;
    bool rejected;
};

static void prepare(GdkPixbufLoader *loader, int width, int height, gpointer data)
{
    struct dimensions *d = data;
    d->width = width;
    d->height = height;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        (uint64_t)width * height > 64000000) {
        d->rejected = true;
        gdk_pixbuf_loader_set_size(loader, 1, 1);
    } else if (MAX(width, height) > preview_side) {
        int side = MAX(width, height);
        gdk_pixbuf_loader_set_size(loader, MAX(1, width * preview_side / side),
                                    MAX(1, height * preview_side / side));
    }
}

static GdkPixbuf *decode(const struct cc_entry *e, const char *local, bool text,
                         struct dimensions *d, struct cc_error *err)
{
    g_autofree guchar *data = NULL;
    if (read_image(e, local, &data, err))
        return NULL;
    const char *type = cc_format_name(cc_format_hint(data, e->key.size));
    if (strcmp(type, "jpeg") && strcmp(type, "png")) {
        if (text && g_utf8_validate((const char *)data, e->key.size, NULL)) {
            size_t n = MIN(e->key.size, 16384);
            while (n && !g_utf8_validate((const char *)data, n, NULL))
                --n;
            g_autofree char *sample = g_strndup((const char *)data, n);
            cc_reader_field("text", sample);
            if (n < e->key.size)
                cc_reader_field("note", "Preview limited to the first 16 KiB.");
        } else {
            cc_fail(err, "Choose JPEG or PNG images, or UTF-8 text for preview");
        }
        return NULL;
    }
    g_autoptr(GdkPixbufLoader) loader = gdk_pixbuf_loader_new_with_type(type, NULL);
    if (!loader) {
        cc_fail(err, "Image decoder unavailable for %s", type);
        return NULL;
    }
    g_signal_connect(loader, "size-prepared", G_CALLBACK(prepare), d);
    gboolean ok = gdk_pixbuf_loader_write(loader, data, e->key.size, NULL);
    if (!gdk_pixbuf_loader_close(loader, NULL) || !ok || d->rejected) {
        cc_fail(err, "Image invalid or exceeds 64 megapixels or 16384 pixels per side");
        return NULL;
    }
    GdkPixbuf *pix = gdk_pixbuf_loader_get_pixbuf(loader);
    if (!pix || gdk_pixbuf_get_width(pix) > preview_side || gdk_pixbuf_get_height(pix) > preview_side) {
        cc_fail(err, "Image decoder did not produce a bounded preview");
        return NULL;
    }
    return g_object_ref(pix);
}

static int preview(const struct cc_entry *e, const char *file, struct cc_error *err)
{
    struct dimensions d = {0};
    g_autoptr(GdkPixbuf) image = decode(e, file, true, &d, err);
    if (!image)
        return *err->message ? -1 : 0;
    int width = gdk_pixbuf_get_width(image), height = gdk_pixbuf_get_height(image);
    int channels = gdk_pixbuf_get_n_channels(image);
    int stride = gdk_pixbuf_get_rowstride(image);
    if ((channels != 3 && channels != 4) || stride < width * channels)
        return cc_fail(err, "Unsupported image channels");
    size_t bytes = (size_t)width * height * channels;
    g_autofree guchar *flat = g_malloc(bytes);
    for (int y = 0; y < height; ++y)
        memcpy(flat + y * width * channels, gdk_pixbuf_get_pixels(image) + y * stride,
               width * channels);
    g_autofree char *encoded = g_base64_encode(flat, bytes);
    printf("pixels\t%d\t%d\t%d\t%s\n", width, height, channels, encoded);
    printf("note\t%d x %d pixels. Local bytes match SHA-512.\n", d.width, d.height);
    return 0;
}

static int similarity(const struct cc_entry *e, char **args, struct cc_error *err)
{
    struct cc_catalog *other = NULL;
    if (cc_catalog_open(args[2], &other, err))
        return -1;
    struct cc_entry second = {0};
    int rc = strcmp(cc_catalog_info(other)->token, args[3])
                 ? cc_fail(err, "Reference catalog changed. Select the comparison pair again")
                 : selected(other, args[4], &second, err);
    cc_catalog_close(other);
    if (rc) {
        cc_entry_clear(&second);
        return -1;
    }
    struct dimensions a = {0}, b = {0};
    g_autoptr(GdkPixbuf) first = decode(e, args[1], false, &a, err);
    g_autoptr(GdkPixbuf) last = first ? decode(&second, args[5], false, &b, err) : NULL;
    bool exact = !cc_key_cmp(&e->key, &second.key);
    cc_entry_clear(&second);
    if (!last)
        return -1;
    g_autoptr(GdkPixbuf) x = gdk_pixbuf_scale_simple(first, sample_side, sample_side, GDK_INTERP_BILINEAR);
    g_autoptr(GdkPixbuf) y = gdk_pixbuf_scale_simple(last, sample_side, sample_side, GDK_INTERP_BILINEAR);
    if (!x || !y)
        return cc_fail(err, "Cannot allocate image samples");
    unsigned distance = 0;
    for (int row = 0; row < sample_side; ++row) {
        for (int col = 0; col < sample_side; ++col) {
            const guchar *left = gdk_pixbuf_get_pixels(x) + row * gdk_pixbuf_get_rowstride(x) +
                                 col * gdk_pixbuf_get_n_channels(x);
            const guchar *right = gdk_pixbuf_get_pixels(y) + row * gdk_pixbuf_get_rowstride(y) +
                                  col * gdk_pixbuf_get_n_channels(y);
            unsigned alpha = gdk_pixbuf_get_has_alpha(x) ? left[3] : 255;
            unsigned beta = gdk_pixbuf_get_has_alpha(y) ? right[3] : 255;
            for (int c = 0; c < 3; ++c) {
                int l = left[c] * alpha / 255 + 255 - alpha;
                int r = right[c] * beta / 255 + 255 - beta;
                distance += abs(l - r);
            }
        }
    }
    unsigned percent = 100 - distance * 100 / (255 * 3 * sample_side * sample_side);
    printf("note\tColor similarity %u%% on a 16 x 16 RGB sample over white.\n", percent);
    printf("note\tSelected %d x %d pixels. Reference %d x %d pixels.\n", a.width, a.height,
           b.width, b.height);
    cc_reader_field("note", exact ? "The recorded SHA-512 and lengths match."
                                  : "The files have distinct content. Similarity is advisory.");
    return 0;
}

static int quality(const struct cc_entry *e, const char *options, struct cc_error *err)
{
    uint64_t checks;
    if (cc_reader_decimal(options, &checks) || !checks || checks > 7)
        return cc_fail(err, "Choose at least one metadata check");
    unsigned findings = 0;
    if ((checks & 1) && (e->mtime_ns <= 0 || e->mtime_ns / 1000000000 > (int64_t)time(NULL) + 86400)) {
        printf("issue\tModification time %" PRId64 " ns is missing, before 1970 or in the future.\n",
               e->mtime_ns);
        ++findings;
    }
    if (checks & 2) {
        if (e->meta_flags & CC_META_PARTIAL) {
            cc_reader_field("unavailable", cc_attribute_problem(e));
            ++findings;
        }
        if (e->meta_flags & CC_META_HEADER_PARTIAL) {
            cc_reader_field("unavailable", cc_header_problem(e));
            ++findings;
        }
        size_t at = cc_attribute_size(e);
        struct cc_field f;
        while (cc_next_field(e, &at, &f)) {
            if (f.type == CC_UNAVAILABLE || !f.size) {
                g_autofree char *name = g_strndup((const char *)f.name, f.name_size);
                cc_reader_field(f.type == CC_UNAVAILABLE ? "unavailable" : "missing", name);
                ++findings;
            }
        }
    }
    if (checks & 4) {
        const char *type = cc_format_name(e->format_hint);
        const char *suffix = strrchr(e->path, '.');
        if (!type || !strcmp(type, "unknown") || !strcmp(type, "unobserved")) {
            cc_reader_field("unavailable", "No recognized content type in the catalog.");
            ++findings;
        } else if (!strcmp(type, "png") || !strcmp(type, "jpeg") || !strcmp(type, "gif") ||
                   !strcmp(type, "pdf") || !strcmp(type, "bmp") || !strcmp(type, "webp")) {
            if (!suffix || (g_ascii_strcasecmp(suffix + 1, type) &&
                            (strcmp(type, "jpeg") || (g_ascii_strcasecmp(suffix, ".jpg") &&
                                                       g_ascii_strcasecmp(suffix, ".jpe"))))) {
                printf("issue\tCatalog signature %s conflicts with the original extension.\n", type);
                ++findings;
            }
        } else {
            cc_reader_field("unavailable", "No extension rule for this container.");
            ++findings;
        }
    }
    printf("note\t%u findings or unavailable checks. Catalog facts only.\n", findings);
    return 0;
}

int cc_reader_media(struct cc_catalog *catalog, const char *verb, int n, char **args,
                    struct cc_error *err)
{
    bool pair = !strcmp(verb, "media-similarity");
    if (n != (pair ? 6 : 2))
        return cc_fail(err, "Choose a catalog item and the required inputs");
    struct cc_entry e = {0};
    int rc = selected(catalog, args[0], &e, err);
    if (!rc) {
        if (!strcmp(verb, "media-preview"))
            rc = preview(&e, args[1], err);
        else if (!strcmp(verb, "media-quality"))
            rc = quality(&e, args[1], err);
        else if (pair)
            rc = similarity(&e, args, err);
        else
            rc = cc_fail(err, "Choose a supported media operation");
    }
    cc_entry_clear(&e);
    return rc;
}
