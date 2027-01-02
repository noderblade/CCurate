/* Decode from the checked file descriptor inside the existing media sandbox.
 * JPEG must not depend on a loader cache or the ability to launch a process. */
#include "reader.h"
#include <jpeglib.h>
#include <jerror.h>
#include <setjmp.h>
#include <string.h>

struct jpeg_state {
    struct jpeg_error_mgr errors;
    struct jpeg_decompress_struct codec;
    struct cc_error *error;
    jmp_buf failed;
    GdkPixbuf *image;
    unsigned orientation;
};

static void jpeg_failure(j_common_ptr codec)
{
    struct jpeg_state *state = (struct jpeg_state *)codec->err;
    char message[JMSG_LENGTH_MAX];
    codec->err->format_message(codec, message);
    cc_fail(state->error, "JPEG / libjpeg (%d)    %s", codec->err->msg_code, message);
    longjmp(state->failed, 1);
}

static void jpeg_warning(j_common_ptr codec, int level)
{
    /* A synthetic end marker can otherwise turn a short read into a
     * plausible, partially gray preview or a bogus similarity candidate. */
    if (level < 0 && codec->err->msg_code == JWRN_JPEG_EOF)
        jpeg_failure(codec);
}

/* jpeg_stdio_src never suspends. Read one APP1 segment at a time instead of
 * retaining an arbitrary number of metadata blocks with jpeg_save_markers. */
static void marker_bytes(j_decompress_ptr codec, uint8_t *out, size_t count)
{
    struct jpeg_source_mgr *src = codec->src;
    while (count) {
        if (!src->bytes_in_buffer && !src->fill_input_buffer(codec))
            ERREXIT(codec, JERR_BAD_LENGTH);
        size_t n = MIN(count, src->bytes_in_buffer);
        memcpy(out, src->next_input_byte, n);
        src->next_input_byte += n;
        src->bytes_in_buffer -= n;
        out += n;
        count -= n;
    }
}

static boolean read_orientation(j_decompress_ptr codec)
{
    struct jpeg_state *state = (struct jpeg_state *)codec->err;
    uint8_t data[UINT16_MAX];
    marker_bytes(codec, data, 2);
    int size = data[0] * 256 + data[1] - 2;
    if (size < 0)
        ERREXIT(codec, JERR_BAD_LENGTH);
    marker_bytes(codec, data, size);
    if (!state->orientation && size >= 6 && !memcmp(data, "Exif\0\0", 6))
        state->orientation = cc_exif_orientation(data + 6, size - 6);
    return TRUE;
}

static void cmyk_to_rgb(const JSAMPLE *in, guchar *out, unsigned width, bool inverted)
{
    for (unsigned x = 0; x < width; ++x, in += 4) {
        unsigned black = inverted ? in[3] : 255 - in[3];
        for (int channel = 0; channel < 3; ++channel) {
            unsigned value = inverted ? in[channel] : 255 - in[channel];
            *out++ = (value * black + 127) / 255;
        }
    }
}

/* All resources that survive a libjpeg error belong to the caller. */
static int decode(struct jpeg_state *state, FILE *input, int size, int *width, int *height)
{
    j_decompress_ptr codec = &state->codec;
    codec->err = jpeg_std_error(&state->errors);
    state->errors.error_exit = jpeg_failure;
    state->errors.emit_message = jpeg_warning;
    if (setjmp(state->failed))
        return -1;
    jpeg_create_decompress(codec);
    jpeg_stdio_src(codec, input);
    jpeg_set_marker_processor(codec, JPEG_APP0 + 1, read_orientation);
    jpeg_read_header(codec, TRUE);
    *width = codec->image_width;
    *height = codec->image_height;
    if ((int64_t)*width * *height >= CC_IMAGE_PIXELS)
        return cc_fail(state->error, "JPEG    %d × %d px exceeds the preview limit (< %d pixels)",
                       *width, *height, CC_IMAGE_PIXELS);

    bool cmyk = codec->jpeg_color_space == JCS_CMYK || codec->jpeg_color_space == JCS_YCCK;
    codec->out_color_space = cmyk ? JCS_CMYK : JCS_RGB;
    codec->scale_num = codec->scale_denom = 1;
    while (codec->scale_denom < 8 && MAX(*width, *height) / (int)codec->scale_denom >= 2 * size)
        codec->scale_denom *= 2;
    jpeg_start_decompress(codec);
    if (codec->output_components != (cmyk ? 4 : 3))
        return cc_fail(state->error, "JPEG    Unexpected channel count %d", codec->output_components);
    state->image = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, codec->output_width,
                                  codec->output_height);
    if (!state->image)
        return cc_fail(state->error, "JPEG    Cannot allocate %u × %u RGB preview",
                       codec->output_width, codec->output_height);
    JSAMPARRAY row = codec->mem->alloc_sarray((j_common_ptr)codec, JPOOL_IMAGE,
                                             codec->output_width * codec->output_components, 1);
    while (codec->output_scanline < codec->output_height) {
        guchar *pixels = gdk_pixbuf_get_pixels(state->image) +
                         codec->output_scanline * gdk_pixbuf_get_rowstride(state->image);
        if (jpeg_read_scanlines(codec, row, 1) != 1)
            return cc_fail(state->error, "JPEG    No data at row %u", codec->output_scanline);
        if (cmyk)
            cmyk_to_rgb(*row, pixels, codec->output_width, codec->saw_Adobe_marker);
        else
            memcpy(pixels, *row, 3 * codec->output_width);
    }
    jpeg_finish_decompress(codec);
    return 0;
}

GdkPixbuf *cc_jpeg_image(FILE *input, int size, int *width, int *height, struct cc_error *err)
{
    struct jpeg_state state = {.error = err};
    int failed = decode(&state, input, size, width, height);
    jpeg_destroy_decompress(&state.codec);
    g_autoptr(GdkPixbuf) raw = state.image;
    if (failed)
        return NULL;
    int side = MAX(*width, *height);
    int w = MAX(1, (*width * size + side / 2) / side);
    int h = MAX(1, (*height * size + side / 2) / side);
    g_autoptr(GdkPixbuf) scaled = gdk_pixbuf_scale_simple(raw, w, h, GDK_INTERP_BILINEAR);
    if (!scaled) {
        cc_fail(err, "JPEG    Cannot scale the preview to %d × %d px", w, h);
        return NULL;
    }
    if (state.orientation > 1) {
        char value[] = {(char)('0' + state.orientation), 0};
        gdk_pixbuf_set_option(scaled, "orientation", value);
        return gdk_pixbuf_apply_embedded_orientation(scaled);
    }
    return g_steal_pointer(&scaled);
}
