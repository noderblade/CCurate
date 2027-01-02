/* The isolated reader cannot start external image loaders or savers.
 * Keep the file descriptor and all PNG compression inside this process. */
#include "reader.h"
#include <png.h>
#include <string.h>

/* A preview averages source samples in proportion to their opacity. Even
 * a single output pixel containing the entire allowed image fits in 64 bits. */
struct average {
    uint64_t red, green, blue, alpha;
    uint32_t count;
};

struct png_reader {
    png_structp png;
    png_infop info;
    struct cc_error *err;
    GdkPixbuf *image;
    struct average *sums;
    uint8_t *row;
    unsigned orientation;
};

static void read_failed(png_structp png, const char *reason)
{
    struct png_reader *reader = png_get_error_ptr(png);
    cc_fail(reader->err, "PNG / libpng    %s", reason);
    png_longjmp(png, 1);
}

static void finish_row(struct png_reader *reader, unsigned y, unsigned width, unsigned channels,
                       struct average *sums)
{
    uint8_t *dst = gdk_pixbuf_get_pixels(reader->image) +
                   y * gdk_pixbuf_get_rowstride(reader->image);
    for (unsigned x = 0; x < width; ++x) {
        struct average *sample = sums + x;
        if (!sample->count)
            png_error(reader->png, "Missing sample in the decoded image");
        uint64_t weight = sample->alpha ? sample->alpha : 1;
        *dst++ = (sample->red + weight / 2) / weight;
        *dst++ = (sample->green + weight / 2) / weight;
        *dst++ = (sample->blue + weight / 2) / weight;
        if (channels == 4)
            *dst++ = (sample->alpha + sample->count / 2) / sample->count;
    }
}

/* Read compact Adam7 passes directly without reconstructing the full raster.
 * Ordinary PNGs use one row of sums. Interlaced images need sums for the
 * bounded preview because a later pass can revisit earlier output rows. */
static void read_pixels(struct png_reader *reader, unsigned w, unsigned h, unsigned tw, unsigned th)
{
    png_structp png = reader->png;
    bool adam7 = png_get_interlace_type(png, reader->info) == PNG_INTERLACE_ADAM7;
    unsigned channels = png_get_channels(png, reader->info);
    if ((channels != 3 && channels != 4) || png_get_rowbytes(png, reader->info) != w * channels)
        png_error(png, "Unexpected pixel layout after RGB conversion");
    reader->image = gdk_pixbuf_new(GDK_COLORSPACE_RGB, channels == 4, 8, tw, th);
    reader->row = g_try_malloc(w * channels);
    reader->sums = g_try_new0(struct average, tw * (adam7 ? th : 1));
    if (!reader->image || !reader->row || !reader->sums)
        png_error(png, "Cannot allocate scanline or preview");
    for (unsigned pass = 0; pass < (adam7 ? 7u : 1u); ++pass) {
        unsigned rows = adam7 ? PNG_PASS_ROWS(h, pass) : h;
        unsigned cols = adam7 ? PNG_PASS_COLS(w, pass) : w;
        if (!cols)
            continue;
        for (unsigned i = 0; i < rows; ++i) {
            if (cc_cancelled)
                png_error(png, "Decode cancelled");
            unsigned y = adam7 ? PNG_ROW_FROM_PASS_ROW(i, pass) : i;
            unsigned ty = (uint64_t)y * th / h;
            struct average *sums = reader->sums + (adam7 ? ty * tw : 0);
            png_read_row(png, reader->row, NULL);
            const uint8_t *src = reader->row;
            for (unsigned j = 0; j < cols; ++j, src += channels) {
                unsigned x = adam7 ? PNG_COL_FROM_PASS_COL(j, pass) : j;
                struct average *sample = sums + (uint64_t)x * tw / w;
                unsigned alpha = channels == 4 ? src[3] : 255;
                sample->red += src[0] * alpha;
                sample->green += src[1] * alpha;
                sample->blue += src[2] * alpha;
                sample->alpha += alpha;
                ++sample->count;
            }
            if (!adam7 && (uint64_t)(y + 1) * th / h != ty) {
                finish_row(reader, ty, tw, channels, sums);
                memset(sums, 0, tw * sizeof(*sums));
            }
        }
    }
    if (adam7)
        for (unsigned y = 0; y < th; ++y)
            finish_row(reader, y, tw, channels, reader->sums + y * tw);
}

static int read_image(struct png_reader *reader, FILE *input, int size, int *width, int *height)
{
    png_structp png = reader->png;
    if (setjmp(png_jmpbuf(png)))
        return -1;
    png_infop info = reader->info = png_create_info_struct(png);
    if (!info)
        return cc_fail(reader->err, "PNG / libpng    Cannot allocate image header");
    png_init_io(png, input);
    png_set_user_limits(png, 1000000, 1000000);
    png_set_chunk_cache_max(png, 64);
    png_set_chunk_malloc_max(png, 1024 * 1024);
#ifdef PNG_HANDLE_AS_UNKNOWN_SUPPORTED
    /* No text extraction or ICC processing in this preview path. */
    static const png_byte skip[] = "tEXt\0zTXt\0iTXt\0iCCP";
    png_set_keep_unknown_chunks(png, PNG_HANDLE_CHUNK_NEVER, skip, 4);
#endif
    png_read_info(png, info);
    unsigned w = png_get_image_width(png, info), h = png_get_image_height(png, info);
    if (!w || !h || (uint64_t)w * h >= CC_IMAGE_PIXELS)
        return cc_fail(reader->err, "PNG    %u × %u px outside the preview limit (< %d pixels)",
                       w, h, CC_IMAGE_PIXELS);
    *width = w;
    *height = h;
    int type = png_get_color_type(png, info);
    if (png_get_bit_depth(png, info) == 16)
        png_set_strip_16(png);
    png_set_expand(png);
    if (type == PNG_COLOR_TYPE_GRAY || type == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    png_read_update_info(png, info);
    unsigned side = MAX(w, h);
    unsigned tw = MAX(1u, ((uint64_t)w * size + side / 2) / side);
    unsigned th = MAX(1u, ((uint64_t)h * size + side / 2) / side);
    read_pixels(reader, w, h, MIN(w, tw), MIN(h, th));
    png_read_end(png, info);
#if defined(PNG_READ_eXIf_SUPPORTED) && PNG_LIBPNG_VER >= 10632
    png_uint_32 length = 0;
    png_bytep tiff = NULL;
    if (png_get_eXIf_1(png, info, &length, &tiff))
        reader->orientation = cc_exif_orientation(tiff, length);
#endif
    if (tw > w || th > h) {
        GdkPixbuf *scaled = gdk_pixbuf_scale_simple(reader->image, tw, th, GDK_INTERP_BILINEAR);
        if (!scaled)
            return cc_fail(reader->err, "PNG    Cannot scale the preview to %u × %u px", tw, th);
        g_object_unref(reader->image);
        reader->image = scaled;
    }
    return 0;
}

GdkPixbuf *cc_png_image(FILE *input, int size, int *width, int *height, struct cc_error *err)
{
    struct png_reader reader = {.err = err};
    reader.png = png_create_read_struct(PNG_LIBPNG_VER_STRING, &reader, read_failed, NULL);
    if (!reader.png) {
        cc_fail(err, "PNG / libpng    Cannot initialize reader");
        return NULL;
    }
    int failed = read_image(&reader, input, size, width, height);
    png_destroy_read_struct(&reader.png, &reader.info, NULL);
    g_free(reader.sums);
    g_free(reader.row);
    g_autoptr(GdkPixbuf) image = reader.image;
    if (failed)
        return NULL;
    if (reader.orientation > 1) {
        char value[] = {(char)('0' + reader.orientation), 0};
        gdk_pixbuf_set_option(image, "orientation", value);
        return gdk_pixbuf_apply_embedded_orientation(image);
    }
    return g_steal_pointer(&image);
}

/* Complete the bounded PNG before publishing a CCPV1 header. A failed
 * encode must leave stdout empty and the diagnostic on stderr. */
int cc_png_output(GdkPixbuf *pix, guchar **data, gsize *length, struct cc_error *err)
{
    png_image image = {.version = PNG_IMAGE_VERSION,
                       .width = gdk_pixbuf_get_width(pix),
                       .height = gdk_pixbuf_get_height(pix),
                       .format = gdk_pixbuf_get_has_alpha(pix) ? PNG_FORMAT_RGBA : PNG_FORMAT_RGB,
                       .flags = PNG_IMAGE_FLAG_FAST};
    if (!image.width || !image.height || image.width > 1024 || image.height > 1024)
        return cc_fail(err, "PNG output    Invalid preview size %u × %u px", image.width,
                       image.height);
    png_alloc_size_t capacity = PNG_IMAGE_PNG_SIZE_MAX(image);
    g_autofree guchar *buffer = g_try_malloc(capacity);
    if (!buffer)
        return cc_fail(err, "PNG output    Cannot allocate the preview buffer");
    int ok = png_image_write_to_memory(&image, buffer, &capacity, 0, gdk_pixbuf_read_pixels(pix),
                                       gdk_pixbuf_get_rowstride(pix), NULL);
    if (!ok)
        cc_fail(err, "PNG output / libpng    %s", image.message);
    png_image_free(&image);
    if (!ok)
        return -1;
    *data = g_steal_pointer(&buffer);
    *length = capacity;
    return 0;
}
