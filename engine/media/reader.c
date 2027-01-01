#include "reader.h"
#include "sandbox.h"
#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <gio/gio.h>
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

struct media_info {
    const char *kind;
    int position, count;
    unsigned samples;
    char facts[4096];
};

/* Facts travel as one bounded, escaped field. Never send a tag to a markup parser. */
static void fact(struct media_info *info, const char *key, const char *value)
{
    if (!value || !*value) {
        return;
    }
    g_autofree char *safe = g_utf8_make_valid(value, MIN(strlen(value), 512));
    g_strdelimit(safe, "\r\n\t", ' ');
    g_strlcat(info->facts, key, sizeof(info->facts));
    g_strlcat(info->facts, "    ", sizeof(info->facts));
    g_strlcat(info->facts, safe, sizeof(info->facts));
    g_strlcat(info->facts, "\n", sizeof(info->facts));
}

static GdkPixbuf *document(const char *file, int size, struct media_info *info)
{
    g_autofree char *uri = g_filename_to_uri(file, NULL, NULL);
    if (!uri)
        return NULL;
    PopplerDocument *doc = poppler_document_new_from_file(uri, NULL, NULL);
    if (!doc)
        return NULL;
    info->kind = "pdf";
    info->count = poppler_document_get_n_pages(doc);
    g_autofree char *title = poppler_document_get_title(doc);
    g_autofree char *author = poppler_document_get_author(doc);
    g_autofree char *creator = poppler_document_get_creator(doc);
    fact(info, "Title", title);
    fact(info, "Author", author);
    fact(info, "Creator", creator);
    PopplerPage *page = info->position < info->count
                            ? poppler_document_get_page(doc, info->position)
                            : NULL;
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

static GdkPixbuf *text_card(const char *file, bool zip, const char *tags)
{
    char bytes[4097] = {0};
    g_auto(GStrv) lines = NULL;
    if (tags) {
        g_strlcpy(bytes, tags, sizeof(bytes));
    } else if (zip) {
        struct archive *a = archive_read_new();
        if (!a)
            return NULL;
        archive_read_support_filter_all(a);
        archive_read_support_format_all(a);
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
        if (!*bytes) {
            return NULL;
        }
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
static GdkPixbuf *video(const char *file, int size, struct media_info *info, bool preview)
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
    fmt->format_whitelist =
        av_strdup("mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,wav,flac,ogg,mp3,aiff,aac");
    if (!fmt->format_whitelist || !fmt->protocol_whitelist)
        goto done;
    if (avformat_open_input(&fmt, file, NULL, NULL) < 0)
        goto done;
    fmt->io_open = deny_nested;
    if (avformat_find_stream_info(fmt, NULL) < 0)
        goto done;
    int stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (stream >= 0 && (fmt->streams[stream]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
        stream = -1;
    }
    int audio = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (preview) {
        static const char *const keys[] = {"title", "artist", "album", "album_artist", "track",
                                           "date", "genre", "composer", "comment", "copyright"};
        fact(info, "Container", fmt->iformat->long_name);
        if (fmt->duration > 0) {
            char duration[64];
            snprintf(duration, sizeof(duration), "%.2f s", (double)fmt->duration / AV_TIME_BASE);
            fact(info, "Duration", duration);
        }
        if (audio >= 0) {
            AVCodecParameters *par = fmt->streams[audio]->codecpar;
            char text[128];
            snprintf(text, sizeof(text), "%s, %d Hz", avcodec_get_name(par->codec_id),
                     par->sample_rate);
            fact(info, "Audio", text);
        }
        for (size_t i = 0; i < G_N_ELEMENTS(keys); i++) {
            const AVDictionaryEntry *e = av_dict_get(fmt->metadata, keys[i], NULL, 0);
            if (!e && audio >= 0) {
                e = av_dict_get(fmt->streams[audio]->metadata, keys[i], NULL, 0);
            }
            if (e) {
                fact(info, keys[i], e->value);
            }
        }
        if (stream < 0 && audio >= 0 && !info->position) {
            info->kind = "audio";
            pix = text_card(NULL, false, info->facts);
            goto done;
        }
    }
    if (stream < 0 || !(codec = avcodec_alloc_context3(decoder)))
        goto done;
    codec->thread_count = 1;
    codec->max_pixels = 64000000;
    if (avcodec_parameters_to_context(codec, fmt->streams[stream]->codecpar) < 0 ||
        avcodec_open2(codec, decoder, NULL) < 0)
        goto done;
    info->kind = "video";
    AVStream *track = fmt->streams[stream];
    if (fmt->duration > 0) {
        /* Interactive preview keeps its ten-second steps. Explicit review
         * spreads samples over the clip, including clips under ten seconds. */
        if (info->samples)
            info->count = track->nb_frames > 0 ? MIN(track->nb_frames, info->samples)
                                              : info->samples;
        else
            info->count = MIN(INT_MAX, 1 + (fmt->duration - 1) / (10 * AV_TIME_BASE));
    }
    int64_t seek = 0;
    if (info->position) {

        if (info->position >= info->count) {
            goto done;
        }
        int64_t usec = info->samples ? av_rescale(fmt->duration, info->position, info->count)
                                     : (int64_t)info->position * 10 * AV_TIME_BASE;
        seek = av_rescale_q(usec, AV_TIME_BASE_Q, track->time_base);
        if (seek < 0 || (track->start_time > 0 && seek > INT64_MAX - track->start_time)) {
            goto done;
        }
        if (track->start_time != AV_NOPTS_VALUE) {
            seek += track->start_time;
        }
        if (av_seek_frame(fmt, stream, seek, AVSEEK_FLAG_BACKWARD) < 0) {
            goto done;
        }
        avcodec_flush_buffers(codec);
    }
    for (int i = 0; i < 8192; i++) {
        int read_result = av_read_frame(fmt, packet);
        if (read_result < 0 && read_result != AVERROR_EOF) {
            break;
        }
        bool end = read_result == AVERROR_EOF;
        if (end || packet->stream_index == stream) {
            avcodec_send_packet(codec, end ? NULL : packet);
        }
        av_packet_unref(packet);
        if (avcodec_receive_frame(codec, frame) < 0) {
            if (end) {
                break;
            }
            continue;
        }
        if (info->position && (frame->best_effort_timestamp == AV_NOPTS_VALUE ||
                               frame->best_effort_timestamp < seek)) {
            continue;
        }
        char dimensions[96];
        snprintf(dimensions, sizeof(dimensions), "%s, %d × %d", decoder->name, frame->width,
                 frame->height);
        fact(info, "Video", dimensions);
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

static GdkPixbuf *sample(const char *file, int size, bool preview, struct media_info *info)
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
        return document(file, size, info);
    if (!memcmp(header, "PK\003\004", 4) || !memcmp(header, "7z\xbc\xaf\x27\x1c", 6) ||
        !memcmp(header, "Rar!", 4)) {
        info->kind = "archive";
        return preview && !info->position ? text_card(file, true, NULL) : NULL;
    }
    if (!memcmp(header + 4, "ftyp", 4) || !memcmp(header, "\032E\337\243", 4) ||
        !memcmp(header + 8, "AVI ", 4) || !memcmp(header + 8, "WAVE", 4) ||
        !memcmp(header, "fLaC", 4) || !memcmp(header, "OggS", 4) ||
        !memcmp(header, "ID3", 3) || !memcmp(header, "FORM", 4) ||
        (header[0] == 0xff && (header[1] & 0xe0) == 0xe0)) {
        return video(file, size, info, preview);
    }
    if (info->position) {
        return NULL;
    }
    int w = 0, h = 0;
    if (gdk_pixbuf_get_file_info(file, &w, &h) && w > 0 && h > 0 && (int64_t)w * h < 200000000) {
        g_autoptr(GdkPixbuf) raw = gdk_pixbuf_new_from_file_at_scale(file, size, size, TRUE, NULL);
        if (!raw) {
            return NULL;
        }
        info->kind = "image";
        snprintf(info->facts, sizeof(info->facts), "Original    %d × %d px\n", w, h);
        return gdk_pixbuf_apply_embedded_orientation(raw);
    }
    info->kind = "text";
    return preview ? text_card(file, false, NULL) : NULL;
}

GdkPixbuf *cc_review_image(const char *file, int position, unsigned limit, int *count)
{
    struct media_info info = {.kind = "file", .count = 1, .position = position, .samples = limit};
    GdkPixbuf *image = sample(file, 256, false, &info);
    *count = info.count;
    return image;
}

GdkPixbuf *thumbnail(const char *file, int size, bool preview)
{
    struct media_info info = {.kind = "file", .count = 1};
    return sample(file, size, preview, &info);
}

static void cancel(int sig)
{
    (void)sig;
    cc_cancelled = 1;
}
#ifdef __APPLE__
#include "../macos/bundle.h"
#endif

int main(int argc, char **argv)
{
#ifdef __linux__
    if (cc_media_descriptors(argc >= 5 && !strcmp(argv[3], "--progress-pipe")))
        return 1;
#endif
#ifdef __APPLE__
    cc_macos_resources();
#endif
    av_log_set_level(AV_LOG_ERROR);
    bool inspect = argc == 4 && !strcmp(argv[1], "inspect");
    if (inspect || (argc == 3 && !strcmp(argv[1], "preview"))) {
        struct rlimit cpu = {10, 12};
        setrlimit(RLIMIT_CPU, &cpu);
        alarm(18);
        g_autofree char *path = g_canonicalize_filename(argv[2], NULL);
        uint64_t position = 0;
        if (inspect && (!g_ascii_string_to_unsigned(argv[3], 10, 0, INT_MAX, &position, NULL))) {
            return 1;
        }
#ifdef __linux__
        struct cc_error err = {0};
        if (cc_media_sandbox(path, NULL, &err) < 0) {
            fprintf(stderr, "%s\n", err.message);
            return 1;
        }
#endif
        struct media_info info = {.kind = "file", .count = 1, .position = (int)position};
        g_autoptr(GdkPixbuf) pix = sample(path, 1024, true, &info);
        if (pix && inspect) {
            gboolean uncertain = FALSE;
            g_autofree char *type = g_content_type_guess(path, NULL, 0, &uncertain);
            g_autofree char *mime = type ? g_content_type_get_mime_type(type) : NULL;
            fact(&info, "MIME by name", mime);
            g_autofree char *encoded =
                g_base64_encode((const guchar *)info.facts, strlen(info.facts));
            if (printf("CCPV1\t%s\t%d\t%d\t%s\n", info.kind, info.position, info.count, encoded) < 0) {
                return 1;
            }
        }
        g_autofree char *data = NULL;
        gsize n = 0;
        return !pix || !gdk_pixbuf_save_to_buffer(pix, &data, &n, "png", NULL, NULL) ||
               fwrite(data, 1, n, stdout) != n || fflush(stdout);
    }
    if (argc >= 5 && (!strcmp(argv[1], "quality") || !strcmp(argv[1], "similarity"))) {
        signal(SIGINT, cancel);
        signal(SIGTERM, cancel);
        struct cc_error err = {0};
        int rc = analysis(argv[1], argv[2], argc - 3, argv + 3, &err);
        if (rc)
            fprintf(stderr, "%s\n", err.message);
        return rc ? 1 : 0;
    }
    return 1;
}
