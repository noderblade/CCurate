#include "reader.h"
#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <poppler.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

static GdkPixbuf *raster(cairo_surface_t *surface)
{
    cairo_surface_flush(surface);
    int w = cairo_image_surface_get_width(surface), h = cairo_image_surface_get_height(surface);
    GdkPixbuf *pix = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w, h);
    if (!pix)
        return NULL;
    for (int y = 0; y < h; y++) {
        const uint32_t *from = (const uint32_t *)(cairo_image_surface_get_data(surface) +
                                                  y * cairo_image_surface_get_stride(surface));
        guchar *to = gdk_pixbuf_get_pixels(pix) + y * gdk_pixbuf_get_rowstride(pix);
        for (int x = 0; x < w; x++) {
            *to++ = from[x] >> 16;
            *to++ = from[x] >> 8;
            *to++ = from[x];
        }
    }
    return pix;
}

static GdkPixbuf *document(const char *file, int size)
{
    g_autofree char *uri = g_filename_to_uri(file, NULL, NULL);
    if (!uri)
        return NULL;
    PopplerDocument *doc = poppler_document_new_from_file(uri, NULL, NULL);
    if (!doc)
        return NULL;
    PopplerPage *page = poppler_document_get_page(doc, 0);
    g_object_unref(doc);
    if (!page)
        return NULL;
    double w, h;
    poppler_page_get_size(page, &w, &h);
    if (!(w > 0 && h > 0 && w < 1000000 && h < 1000000)) {
        g_object_unref(page);
        return NULL;
    }
    double scale = size / MAX(w, h);
    cairo_surface_t *surface = cairo_image_surface_create(
        CAIRO_FORMAT_RGB24, MAX(1, (int)(w * scale)), MAX(1, (int)(h * scale)));
    cairo_t *cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    cairo_scale(cr, scale, scale);
    poppler_page_render(page, cr);
    GdkPixbuf *pix = cairo_status(cr) == CAIRO_STATUS_SUCCESS ? raster(surface) : NULL;
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    g_object_unref(page);
    return pix;
}

static GdkPixbuf *text_card(const char *file, bool zip)
{
    char bytes[4097] = {0};
    g_auto(GStrv) lines = NULL;
    if (zip) {
        struct archive *a = archive_read_new();
        if (!a)
            return NULL;
        archive_read_support_format_zip(a);
        if (archive_read_open_filename(a, file, 16384) == ARCHIVE_OK) {
            struct archive_entry *entry;
            for (int i = 0; i < 24 && archive_read_next_header(a, &entry) == ARCHIVE_OK; i++) {
                const char *path = archive_entry_pathname(entry);
                if (path)
                    g_strlcat(bytes, path, sizeof(bytes));
                g_strlcat(bytes, "\n", sizeof(bytes));
            }
        }
        archive_read_free(a);
    } else {
        int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
        if (fd < 0)
            return NULL;
        ssize_t got = read(fd, bytes, sizeof(bytes) - 1);
        close(fd);
        if (got < 1 || memchr(bytes, 0, got))
            return NULL;
    }
    g_autofree char *safe = g_utf8_make_valid(bytes, -1);
    lines = g_strsplit(safe, "\n", 25);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 880, 530);
    cairo_t *cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 0.08, 0.10, 0.14);
    cairo_paint(cr);
    cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 15);
    cairo_set_source_rgb(cr, 0.82, 0.90, 0.95);
    for (int i = 0; lines[i] && i < 24; i++) {
        cairo_move_to(cr, 16, 24 + i * 21);
        cairo_show_text(cr, lines[i]);
    }
    GdkPixbuf *pix = raster(surface);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return pix;
}

static int deny_nested(AVFormatContext *fmt, AVIOContext **io, const char *url, int flags,
                       AVDictionary **options)
{
    (void)fmt;
    (void)io;
    (void)url;
    (void)flags;
    (void)options;
    return AVERROR(EACCES);
}
static GdkPixbuf *video(const char *file, int size)
{
    AVFormatContext *fmt = avformat_alloc_context();
    AVCodecContext *codec = NULL;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    const AVCodec *decoder = NULL;
    GdkPixbuf *pix = NULL;
    if (!packet || !frame || !fmt)
        goto done;
    fmt->probesize = 2 * 1024 * 1024;
    fmt->max_analyze_duration = 2000000;
    fmt->protocol_whitelist = av_strdup("file");
    fmt->format_whitelist = av_strdup("mov,matroska,avi");
    if (!fmt->format_whitelist || !fmt->protocol_whitelist)
        goto done;
    if (avformat_open_input(&fmt, file, NULL, NULL) < 0)
        goto done;
    fmt->io_open = deny_nested;
    if (avformat_find_stream_info(fmt, NULL) < 0)
        goto done;
    int stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (stream < 0 || !(codec = avcodec_alloc_context3(decoder)))
        goto done;
    codec->thread_count = 1;
    codec->max_pixels = 64000000;
    if (avcodec_parameters_to_context(codec, fmt->streams[stream]->codecpar) < 0 ||
        avcodec_open2(codec, decoder, NULL) < 0)
        goto done;
    for (int i = 0; i < 256 && av_read_frame(fmt, packet) >= 0; i++) {
        bool got = packet->stream_index == stream && avcodec_send_packet(codec, packet) >= 0 &&
                   avcodec_receive_frame(codec, frame) >= 0;
        av_packet_unref(packet);
        if (!got)
            continue;
        int w = frame->width, h = frame->height;
        if (w <= 0 || h <= 0 || w > 65536 || h > 65536)
            break;
        int tw = MAX(1, w * size / MAX(w, h)), th = MAX(1, h * size / MAX(w, h));
        struct SwsContext *scale = sws_getContext(w, h, frame->format, tw, th, AV_PIX_FMT_RGB24,
                                                  SWS_BILINEAR, NULL, NULL, NULL);
        if (!scale)
            break;
        pix = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, tw, th);
        if (pix) {
            uint8_t *out[4] = {gdk_pixbuf_get_pixels(pix)};
            int stride[4] = {gdk_pixbuf_get_rowstride(pix)};
            if (sws_scale(scale, (const uint8_t *const *)frame->data, frame->linesize, 0, h, out,
                          stride) != th)
                g_clear_object(&pix);
        }
        sws_freeContext(scale);
        break;
    }
done:
    avcodec_free_context(&codec);
    av_packet_free(&packet);
    av_frame_free(&frame);
    avformat_close_input(&fmt);
    return pix;
}

GdkPixbuf *thumbnail(const char *file, int size, bool preview)
{
    uint8_t header[16] = {0};
    struct stat st;
    int fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return NULL;
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && read(fd, header, sizeof(header)) > 0;
    close(fd);
    if (!ok)
        return NULL;
    if (!memcmp(header, "%PDF-", 5))
        return document(file, size);
    if (!memcmp(header, "PK\003\004", 4))
        return preview ? text_card(file, true) : NULL;
    if (!memcmp(header + 4, "ftyp", 4) || !memcmp(header, "\032E\337\243", 4) ||
        !memcmp(header + 8, "AVI ", 4))
        return video(file, size);
    int w = 0, h = 0;
    if (gdk_pixbuf_get_file_info(file, &w, &h) && w > 0 && h > 0 && (int64_t)w * h < 200000000)
        return gdk_pixbuf_new_from_file_at_scale(file, size, size, TRUE, NULL);
    return preview ? text_card(file, false) : NULL;
}

static void cancel(int sig)
{
    (void)sig;
    cc_cancelled = 1;
}
int main(int argc, char **argv)
{
    av_log_set_level(AV_LOG_ERROR);
    if (argc == 3 && !strcmp(argv[1], "preview")) {
        struct rlimit cpu = {10, 12};
        setrlimit(RLIMIT_CPU, &cpu);
        alarm(18);
        g_autofree char *path = g_canonicalize_filename(argv[2], NULL);
        g_autoptr(GdkPixbuf) pix = thumbnail(path, 1024, true);
        g_autofree char *data = NULL;
        gsize n = 0;
        return !pix || !gdk_pixbuf_save_to_buffer(pix, &data, &n, "png", NULL, NULL) ||
               fwrite(data, 1, n, stdout) != n || fflush(stdout);
    }
    if (argc == 5 && (!strcmp(argv[1], "quality") || !strcmp(argv[1], "similarity"))) {
        signal(SIGINT, cancel);
        signal(SIGTERM, cancel);
        struct cc_error err = {0};
        int rc = analysis(argv[1], argv[2], argv[3], argv[4], &err);
        if (rc)
            fprintf(stderr, "%s\n", err.message);
        return rc ? 1 : 0;
    }
    return 1;
}
