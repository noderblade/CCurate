/* Some pixbuf installations delegate image input to external loaders.
 * For these four signatures decode a single bounded packet in the existing
 * worker if no pixbuf reader is available. Do not start a demuxer or probe
 * an arbitrary filename with FFmpeg. */
#include "reader.h"
#include "ccurate/root.h"
#include <errno.h>
#include <fcntl.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int read_packet(const char *file, AVPacket *packet, struct cc_error *err)
{
    int fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return cc_fail(err, "Image / open    %s", g_strerror(errno));
    struct stat st, after;
    int rc = -1;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        st.st_size > 128 * 1024 * 1024) {
        cc_fail(err, "Image fallback requires a nonempty regular file up to 128 MiB");
    } else if (av_new_packet(packet, (int)st.st_size) < 0) {
        cc_fail(err, "Image fallback cannot allocate %jd bytes", (intmax_t)st.st_size);
    } else {
        int at = 0;
        while (at < packet->size) {
            ssize_t n = read(fd, packet->data + at, packet->size - at);
            if (n < 0 && errno == EINTR && !cc_cancelled)
                continue;
            if (n <= 0 || cc_cancelled)
                break;
            at += (int)n;
        }
        if (at != packet->size)
            cc_fail(err, "Image / read    Stopped at byte %d of %d", at, packet->size);
        else if (fstat(fd, &after) || !cc_stat_unchanged(&st, &after) ||
                 lstat(file, &after) || !cc_stat_unchanged(&st, &after))
            cc_fail(err, "Image changed during the read. Refresh and retry.");
        else
            rc = 0;
    }
    close(fd);
    return rc;
}

GdkPixbuf *cc_raster_fallback(const char *file, const char *hint, int size, int *width,
                              int *height, struct cc_error *err)
{
    enum AVCodecID id = !strcmp(hint, "bmp") ? AV_CODEC_ID_BMP
                        : !strcmp(hint, "gif") ? AV_CODEC_ID_GIF
                        : !strcmp(hint, "webp") ? AV_CODEC_ID_WEBP
                        : !strcmp(hint, "tiff") ? AV_CODEC_ID_TIFF
                                               : AV_CODEC_ID_NONE;
    const AVCodec *decoder = avcodec_find_decoder(id);
    if (!decoder) {
        cc_fail(err, "FFmpeg / %s    No decoder available", hint);
        return NULL;
    }
    AVCodecContext *codec = avcodec_alloc_context3(decoder);
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    struct SwsContext *scale = NULL;
    GdkPixbuf *pix = NULL;
    if (!codec || !packet || !frame) {
        cc_fail(err, "FFmpeg / %s    Cannot allocate image decoder", hint);
        goto done;
    }
    if (read_packet(file, packet, err))
        goto done;
    codec->thread_count = 1;
    codec->max_pixels = 64000000;
    int status = avcodec_open2(codec, decoder, NULL);
    if (status >= 0)
        status = avcodec_send_packet(codec, packet);
    if (status >= 0)
        status = avcodec_receive_frame(codec, frame);
    if (status < 0) {
        cc_fail(err, "FFmpeg / %s (%d)    %s", hint, status, av_err2str(status));
        goto done;
    }
    int w = frame->width, h = frame->height;
    if (w <= 0 || h <= 0 || w > 65536 || h > 65536 || (int64_t)w * h > codec->max_pixels) {
        cc_fail(err, "FFmpeg / %s    Unsupported dimensions %d × %d", hint, w, h);
        goto done;
    }
    *width = w;
    *height = h;
    int tw = MAX(1, w * size / MAX(w, h)), th = MAX(1, h * size / MAX(w, h));
    scale = sws_getContext(w, h, frame->format, tw, th, AV_PIX_FMT_RGBA,
                           SWS_BILINEAR, NULL, NULL, NULL);
    if (!scale || !(pix = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, tw, th))) {
        cc_fail(err, "FFmpeg / %s    Cannot allocate %d × %d preview", hint, tw, th);
        goto done;
    }
    uint8_t *out[4] = {gdk_pixbuf_get_pixels(pix)};
    int stride[4] = {gdk_pixbuf_get_rowstride(pix)};
    if (sws_scale(scale, (const uint8_t *const *)frame->data, frame->linesize, 0, h, out,
                  stride) != th) {
        cc_fail(err, "FFmpeg / %s    Incomplete image", hint);
        g_clear_object(&pix);
    } else if (id == AV_CODEC_ID_TIFF) {
        unsigned orientation = cc_exif_orientation(packet->data, packet->size);
        if (orientation > 1) {
            char value[] = {(char)('0' + orientation), 0};
            gdk_pixbuf_set_option(pix, "orientation", value);
            GdkPixbuf *rotated = gdk_pixbuf_apply_embedded_orientation(pix);
            g_object_unref(pix);
            pix = rotated;
        }
    }
done:
    sws_freeContext(scale);
    avcodec_free_context(&codec);
    av_frame_free(&frame);
    av_packet_free(&packet);
    return pix;
}
