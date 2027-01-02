#include "reader.h"
#include "sandbox.h"
#include "ccurate/root.h"
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <poppler.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

/* Report the last operation even when a library never returns an error.
 * The signal path uses literals, one atomic stage, write() and _exit(). */
enum preview_step {
    step_start, step_sandbox, step_source, step_jpeg, step_png, step_pdf,
    step_archive, step_video, step_pixbuf, step_raster, step_text, step_encode, step_mime, step_send
};
static volatile sig_atomic_t preview_stage;

#define NOTICE(text) do {                                                                          \
    ssize_t written = write(STDERR_FILENO, text, sizeof(text) - 1);                                 \
    (void)written;                                                                                 \
} while (0)
static void preview_expired(int sig)
{
    if (sig == SIGXCPU)
        NOTICE("SIGXCPU    CPU budget reached (10 s)\n");
    else
        NOTICE("SIGALRM    Preview deadline reached (18 s)\n");
    switch (preview_stage) {
    case step_sandbox: NOTICE("Stage    Linux media sandbox\n"); break;
    case step_source: NOTICE("Stage    Source open and header read\n"); break;
    case step_jpeg: NOTICE("Stage    JPEG / libjpeg\n"); break;
    case step_png: NOTICE("Stage    PNG / libpng\n"); break;
    case step_pdf: NOTICE("Stage    PDF / Poppler and Cairo\n"); break;
    case step_archive: NOTICE("Stage    Archive / libarchive and Cairo\n"); break;
    case step_video: NOTICE("Stage    Audio or video / FFmpeg\n"); break;
    case step_pixbuf: NOTICE("Stage    GdkPixbuf image loader\n"); break;
    case step_raster: NOTICE("Stage    Still image / FFmpeg\n"); break;
    case step_text: NOTICE("Stage    Text / Cairo\n"); break;
    case step_encode: NOTICE("Stage    PNG output / libpng\n"); break;
    case step_mime: NOTICE("Stage    MIME lookup / GIO\n"); break;
    case step_send: NOTICE("Stage    Preview response write\n"); break;
    default: NOTICE("Stage    Preview initialization\n"); break;
    }
    _exit(128 + sig);
}
#undef NOTICE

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
    struct cc_error problem;
};

static GdkPixbuf *failed(struct media_info *info, const char *fmt, ...) G_GNUC_PRINTF(2, 3);

static GdkPixbuf *failed(struct media_info *info, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    g_vsnprintf(info->problem.message, sizeof(info->problem.message), fmt, args);
    va_end(args);
    return NULL;
}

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

static GdkPixbuf *document(const char *file, int fd, int size, struct media_info *info)
{
    g_autoptr(GError) error = NULL;
#if !defined(G_OS_WIN32) && POPPLER_CHECK_VERSION(21, 12, 0)
    (void)file;
    /* Poppler takes ownership, even on failure. Keep the original descriptor
     * open for the post-render check against the name and initial snapshot. */
    int copy = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (copy < 0)
        return failed(info, "PDF / duplicate descriptor    %s", g_strerror(errno));
    PopplerDocument *doc = poppler_document_new_from_fd(copy, NULL, &error);
#else
    (void)fd;
    g_autofree char *uri = g_filename_to_uri(file, NULL, &error);
    if (!uri)
        return failed(info, "PDF / URI    %s", error->message);
    PopplerDocument *doc = poppler_document_new_from_file(uri, NULL, &error);
#endif
    if (!doc)
        return failed(info, "PDF / Poppler    %s", error ? error->message : "Cannot open document");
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
        return failed(info, "PDF / Poppler    Cannot read page %u of %d",
                      (unsigned)info->position + 1, info->count);
    double w, h;
    poppler_page_get_size(page, &w, &h);
    if (!(w > 0 && h > 0 && w < 1000000 && h < 1000000)) {
        g_object_unref(page);
        return failed(info, "PDF / Poppler    Invalid page dimensions %.2f × %.2f", w, h);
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
    if (!pix)
        failed(info, "PDF / Cairo    %s", cairo_status(cr) == CAIRO_STATUS_SUCCESS
                                               ? "Cannot allocate page image"
                                               : cairo_status_to_string(cairo_status(cr)));
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    g_object_unref(page);
    return pix;
}

static GdkPixbuf *text_card(const char *file, bool zip, const char *tags, struct media_info *info)
{
    char bytes[4097] = {0};
    g_auto(GStrv) lines = NULL;
    if (tags) {
        g_strlcpy(bytes, tags, sizeof(bytes));
    } else if (zip) {
        struct archive *a = archive_read_new();
        if (!a)
            return failed(info, "Archive / libarchive    Cannot allocate reader");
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
        if (!*bytes)
            failed(info, "Archive / libarchive    %s", archive_error_string(a)
                                                          ? archive_error_string(a)
                                                          : "No readable entries");
        archive_read_free(a);
        if (!*bytes)
            return NULL;
    } else {
        int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
        if (fd < 0)
            return failed(info, "Text / open    %s", g_strerror(errno));
        ssize_t got = read(fd, bytes, sizeof(bytes) - 1);
        int saved = errno;
        close(fd);
        if (got < 1)
            return failed(info, "Text / read    %s", got ? g_strerror(saved) : "Empty file");
        if (memchr(bytes, 0, got))
            return failed(info, "No supported decoder matched this binary file. "
                                "Text probe found a NUL in the first %zd bytes.", got);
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
    GdkPixbuf *pix = cairo_status(cr) == CAIRO_STATUS_SUCCESS ? raster(surface) : NULL;
    if (!pix)
        failed(info, "Text / Cairo    Cannot render the preview card");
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
    int status = avformat_open_input(&fmt, file, NULL, NULL);
    if (status < 0) {
        failed(info, "FFmpeg / open (%d)    %s", status, av_err2str(status));
        goto done;
    }
    fmt->io_open = deny_nested;
    status = avformat_find_stream_info(fmt, NULL);
    if (status < 0) {
        failed(info, "FFmpeg / stream info (%d)    %s", status, av_err2str(status));
        goto done;
    }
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
            pix = text_card(NULL, false, info->facts, info);
            goto done;
        }
    }
    if (stream < 0) {
        failed(info, "FFmpeg    No playable video stream at index %d (%d)", info->position, stream);
        goto done;
    }
    if (!(codec = avcodec_alloc_context3(decoder)))
        goto done;
    codec->thread_count = 1;
    codec->max_pixels = 64000000;
    status = avcodec_parameters_to_context(codec, fmt->streams[stream]->codecpar);
    if (status >= 0)
        status = avcodec_open2(codec, decoder, NULL);
    if (status < 0) {
        failed(info, "FFmpeg / %s (%d)    %s", decoder->name, status, av_err2str(status));
        goto done;
    }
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
            failed(info, "Video    Index %d outside the available %d steps",
                   info->position, info->count);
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
        status = av_seek_frame(fmt, stream, seek, AVSEEK_FLAG_BACKWARD);
        if (status < 0) {
            failed(info, "FFmpeg / seek (%d)    %s", status, av_err2str(status));
            goto done;
        }
        avcodec_flush_buffers(codec);
    }
    for (int i = 0; i < 8192; i++) {
        int read_result = av_read_frame(fmt, packet);
        if (read_result < 0 && read_result != AVERROR_EOF) {
            failed(info, "FFmpeg / read (%d)    %s", read_result, av_err2str(read_result));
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
    if (!pix && !info->problem.message[0])
        failed(info, "FFmpeg / %s    No renderable frame at index %d",
               decoder ? decoder->name : "initialization", info->position);
    avcodec_free_context(&codec);
    av_packet_free(&packet);
    av_frame_free(&frame);
    avformat_close_input(&fmt);
    return pix;
}

static bool source_unchanged(int fd, const char *file, const struct stat *before)
{
    struct stat after;
    return !fstat(fd, &after) && cc_stat_unchanged(before, &after) &&
           !lstat(file, &after) && cc_stat_unchanged(before, &after);
}

static GdkPixbuf *sample(const char *file, int size, bool preview, struct media_info *info)
{
    preview_stage = step_source;
    uint8_t header[16] = {0};
    struct stat st;
    int fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return failed(info, "Source / open (%d)    %s", errno, g_strerror(errno));
    if (fstat(fd, &st)) {
        int saved = errno;
        close(fd);
        return failed(info, "Source / fstat (%d)    %s", saved, g_strerror(saved));
    }
    if (!S_ISREG(st.st_mode)) {
        close(fd);
        return failed(info, "Source    Preview requires a regular file");
    }
    ssize_t length = pread(fd, header, sizeof(header), 0);
    if (length <= 0) {
        int saved = errno;
        close(fd);
        return length ? failed(info, "Source / read (%d)    %s", saved, g_strerror(saved))
                      : failed(info, "Source    Empty file (0 bytes)");
    }
    int w = 0, h = 0;
    /* A JPEG comment or profile can contain an apparent video signature.
     * Recognize the start marker first and reuse the probed descriptor. */
    bool png = !memcmp(header, "\211PNG\r\n\032\n", 8);
    if (png || !memcmp(header, "\xff\xd8\xff", 3)) {
        preview_stage = png ? step_png : step_jpeg;
        const char *format = png ? "PNG" : "JPEG";
        FILE *input = fdopen(fd, "rb");
        if (!input) {
            int saved = errno;
            close(fd);
            return failed(info, "%s / fdopen (%d)    %s", format, saved, g_strerror(saved));
        }
        info->kind = "image";
        g_autoptr(GdkPixbuf) pix = NULL;
        if (info->position)
            failed(info, "%s    Only index 0 is available", format);
        else if (png)
            pix = cc_png_image(input, size, &w, &h, &info->problem);
        else
            pix = cc_jpeg_image(input, size, &w, &h, &info->problem);
        bool stable = source_unchanged(fd, file, &st);
        fclose(input);
        if (!stable)
            return failed(info, "%s    Source changed during decoding. Refresh and retry.", format);
        snprintf(info->facts, sizeof(info->facts), "Original    %d × %d px\nDecoder    %s\n",
                 w, h, png ? "libpng" : "libjpeg");
        return g_steal_pointer(&pix);
    }
    if (!memcmp(header, "%PDF-", 5)) {
        preview_stage = step_pdf;
        g_autoptr(GdkPixbuf) pix = document(file, fd, size, info);
        bool stable = source_unchanged(fd, file, &st);
        close(fd);
        if (!stable)
            return failed(info, "PDF    Source changed during decoding. Refresh and retry.");
        return g_steal_pointer(&pix);
    }
    close(fd);
    if (!memcmp(header, "PK\003\004", 4) || !memcmp(header, "7z\xbc\xaf\x27\x1c", 6) ||
        !memcmp(header, "Rar!", 4)) {
        preview_stage = step_archive;
        info->kind = "archive";
        return preview && !info->position ? text_card(file, true, NULL, info)
                                         : failed(info, "Archive    Only index 0 is available");
    }
    if (!memcmp(header + 4, "ftyp", 4) || !memcmp(header, "\032E\337\243", 4) ||
        !memcmp(header + 8, "AVI ", 4) || !memcmp(header + 8, "WAVE", 4) ||
        !memcmp(header, "fLaC", 4) || !memcmp(header, "OggS", 4) ||
        !memcmp(header, "ID3", 3) || !memcmp(header, "FORM", 4) ||
        (header[0] == 0xff && (header[1] & 0xe0) == 0xe0)) {
        preview_stage = step_video;
        return video(file, size, info, preview);
    }
    if (info->position) {
        return failed(info, "Still image or text    Only index 0 is available");
    }
    preview_stage = step_pixbuf;
    g_autoptr(GError) load_error = NULL;
    const char *why = NULL;
    if (gdk_pixbuf_get_file_info(file, &w, &h)) {
        if (w <= 0 || h <= 0 || (int64_t)w * h >= CC_IMAGE_PIXELS)
            return failed(info, "GdkPixbuf    Invalid dimensions %d × %d px (limit < %d pixels)",
                          w, h, CC_IMAGE_PIXELS);
        g_autoptr(GdkPixbuf) raw =
            gdk_pixbuf_new_from_file_at_scale(file, size, size, TRUE, &load_error);
        if (raw) {
            info->kind = "image";
            snprintf(info->facts, sizeof(info->facts), "Original    %d × %d px\n", w, h);
            return gdk_pixbuf_apply_embedded_orientation(raw);
        }
        /* A reader can recognize a header but fail to start its decoder. */
        why = load_error ? load_error->message : "Image load failed";
    }
    const char *hint = cc_format_name(cc_format_hint(header, length));
    if (!strcmp(hint, "gif") || !strcmp(hint, "webp") || !strcmp(hint, "tiff") ||
        !strcmp(hint, "bmp")) {
        preview_stage = step_raster;
        struct cc_error fallback = {0};
        GdkPixbuf *pix = cc_raster_fallback(file, hint, size, &w, &h, &fallback);
        if (!pix) {
            if (why)
                return failed(info, "GdkPixbuf    %.384s\n%s", why, fallback.message);
            return failed(info, "%s", fallback.message);
        }
        info->kind = "image";
        snprintf(info->facts, sizeof(info->facts),
                 "Original    %d × %d px\nDecoder    FFmpeg / %s\n", w, h, hint);
        return pix;
    }
    if (why)
        return failed(info, "GdkPixbuf    %s", why);
    if (strcmp(hint, "unknown"))
        return failed(info, "Header    %s\nGdkPixbuf    No loader recognized a readable image "
                            "(%jd bytes)", hint, (intmax_t)st.st_size);
    preview_stage = step_text;
    info->kind = "text";
    return preview ? text_card(file, false, NULL, info) : NULL;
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
    if (cc_media_descriptors(argc >= 5 && !strcmp(argv[3], "--progress-pipe"))) {
        fprintf(stderr, "Cannot close inherited media descriptors\n");
        return 1;
    }
#endif
#ifdef __APPLE__
    cc_macos_resources();
#endif
    av_log_set_level(AV_LOG_ERROR);
    bool inspect = argc == 4 && !strcmp(argv[1], "inspect");
    if (inspect || (argc == 3 && !strcmp(argv[1], "preview"))) {
        struct sigaction expired = {.sa_handler = preview_expired};
        sigemptyset(&expired.sa_mask);
        if (sigaction(SIGXCPU, &expired, NULL) || sigaction(SIGALRM, &expired, NULL)) {
            fprintf(stderr, "Cannot install preview timeout diagnostics    %s\n", g_strerror(errno));
            return 1;
        }
        struct rlimit cpu = {10, 12};
        setrlimit(RLIMIT_CPU, &cpu);
        alarm(18);
        g_autofree char *path = g_canonicalize_filename(argv[2], NULL);
        uint64_t position = 0;
        if (inspect && (!g_ascii_string_to_unsigned(argv[3], 10, 0, INT_MAX, &position, NULL))) {
            fprintf(stderr, "Invalid page or frame index (expected 0 to %d)\n", INT_MAX);
            return 1;
        }
#ifdef __linux__
        preview_stage = step_sandbox;
        struct cc_error err = {0};
        if (cc_media_sandbox(path, NULL, &err) < 0) {
            fprintf(stderr, "%s\n", err.message);
            return 1;
        }
#endif
        struct media_info info = {.kind = "file", .count = 1, .position = (int)position};
        g_autoptr(GdkPixbuf) pix = sample(path, 1024, true, &info);
        if (!pix) {
            fprintf(stderr, "%s\n", *info.problem.message ? info.problem.message
                                                           : "Cannot allocate the preview image");
            return 1;
        }
        preview_stage = step_encode;
        g_autofree guchar *data = NULL;
        gsize n = 0;
        if (cc_png_output(pix, &data, &n, &info.problem)) {
            fprintf(stderr, "%s\n", info.problem.message);
            return 1;
        }
        if (inspect) {
            preview_stage = step_mime;
            gboolean uncertain = FALSE;
            g_autofree char *type = g_content_type_guess(path, NULL, 0, &uncertain);
            g_autofree char *mime = type ? g_content_type_get_mime_type(type) : NULL;
            fact(&info, "MIME by name", mime);
            preview_stage = step_send;
            g_autofree char *encoded =
                g_base64_encode((const guchar *)info.facts, strlen(info.facts));
            if (printf("CCPV1\t%s\t%d\t%d\t%s\n", info.kind, info.position, info.count, encoded) < 0) {
                return 1;
            }
        }
        preview_stage = step_send;
        if (fwrite(data, 1, n, stdout) != n || fflush(stdout)) {
            fprintf(stderr, "Preview output    %s\n", g_strerror(errno));
            return 1;
        }
        return 0;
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
