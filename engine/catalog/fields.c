#include "fields.h"
#include "private.h"
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

/* Capture only structural fields from the verified byte stream. No decoders,
 * filename guesses, quality judgments or similarity work run here.
 * Untrusted lengths are checked before every field access. */
struct tags {
    uint8_t bytes[CC_TAG_BYTES];
    size_t size, count;
    enum cc_header_issue issue;
    bool complete;
};

static uint16_t word(const uint8_t *p, bool le)
{
    return le ? p[0] | p[1] << 8 : p[0] << 8 | p[1];
}

static uint32_t integer(const uint8_t *p, bool le)
{
    uint32_t a = word(p, le), b = word(p + 2, le);
    return le ? a | b << 16 : a << 16 | b;
}

static void record(struct tags *t, const char *name, enum cc_field_type type,
                   const uint8_t *data, size_t n)
{
    size_t length = strlen(name);
    if (!length || length > 64 || t->count >= CC_TAG_COUNT) {
        t->issue = CC_HEADER_LIMIT;
        return;
    }
    if (n > CC_TAG_BYTES || t->size + n + length + 9 > CC_TAG_BYTES) {
        /* When possible keep the field identity. Never present a shortened
         * value as the original, or discard earlier observations. */
        static const uint8_t reason[] = "Value exceeds the remaining catalog field budget";
        t->issue = CC_HEADER_LIMIT;
        type = CC_UNAVAILABLE;
        data = reason;
        n = sizeof(reason) - 1;
        if (t->size + n + length + 9 > CC_TAG_BYTES)
            return;
    }
    uint8_t *p = t->bytes + t->size;
    p[0] = (uint8_t)length;
    p[1] = (uint8_t)type;
    p[2] = (uint8_t)n;
    p[3] = (uint8_t)(n >> 8);
    memcpy(p + 4, name, length);
    memcpy(p + 4 + length, data, n);
    t->size += 4 + length + n;
    ++t->count;
}

static void missing(struct tags *t, const char *name, enum cc_header_issue code)
{
    t->issue = code;
    const char *reason = code == CC_HEADER_LIMIT        ? "Header limit reached"
                         : code == CC_HEADER_COMPRESSED ? "Compressed field"
                         : code == CC_HEADER_UNSUPPORTED ? "Unsupported encoding"
                                                         : "Invalid field";
    record(t, name, CC_UNAVAILABLE, (const uint8_t *)reason, strlen(reason));
}

static void number(struct tags *t, const char *name, uint32_t value)
{
    char text[16];
    int n = snprintf(text, sizeof(text), "%u", value);
    record(t, name, CC_NUMBER, (const uint8_t *)text, (size_t)n);
}

static const char *exif_name(unsigned id)
{
    switch (id) {
    case 0x100: return "Width";
    case 0x101: return "Height";
    case 0x10e: return "Description";
    case 0x10f: return "Make";
    case 0x110: return "Model";
    case 0x112: return "Orientation";
    case 0x11a: return "XResolution";
    case 0x11b: return "YResolution";
    case 0x128: return "ResolutionUnit";
    case 0x131: return "Software";
    case 0x132: return "DateTime";
    case 0x13b: return "Artist";
    case 0x2bc: return "XMP";
    case 0x8298: return "Copyright";
    case 0x829a: return "ExposureTime";
    case 0x829d: return "FNumber";
    case 0x83bb: return "IPTC";
    case 0x8822: return "ExposureProgram";
    case 0x8827: return "ISO";
    case 0x9003: return "DateTimeOriginal";
    case 0x9004: return "DateTimeDigitized";
    case 0x9010: return "OffsetTime";
    case 0x9011: return "OffsetTimeOriginal";
    case 0x9012: return "OffsetTimeDigitized";
    case 0x9201: return "ShutterSpeedValue";
    case 0x9202: return "ApertureValue";
    case 0x9204: return "ExposureBiasValue";
    case 0x9207: return "MeteringMode";
    case 0x9208: return "LightSource";
    case 0x9209: return "Flash";
    case 0x920a: return "FocalLength";
    case 0x9286: return "UserComment";
    case 0x9290: return "SubSecTime";
    case 0x9291: return "SubSecTimeOriginal";
    case 0x9292: return "SubSecTimeDigitized";
    case 0xa001: return "ColorSpace";
    case 0xa002: return "PixelXDimension";
    case 0xa003: return "PixelYDimension";
    case 0xa402: return "ExposureMode";
    case 0xa403: return "WhiteBalance";
    case 0xa405: return "FocalLengthIn35mmFilm";
    case 0xa420: return "ImageUniqueID";
    case 0xa430: return "CameraOwnerName";
    case 0xa431: return "BodySerialNumber";
    case 0xa433: return "LensMake";
    case 0xa434: return "LensModel";
    case 0xa435: return "LensSerialNumber";
    default: return NULL;
    }
}

/* Only the primary, EXIF and GPS directories are visited. Do not follow
 * arbitrary offset chains or index embedded thumbnail payloads. */
static bool directory(struct tags *t, const uint8_t *p, size_t n, size_t offset,
                      bool le, unsigned section)
{
    if (offset < 8 || offset > n || n - offset < 2)
        return false;
    size_t count = word(p + offset, le);
    if (count > (n - offset - 2) / 12)
        return false;
    static const unsigned units[] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8};
    for (size_t i = 0; i < count; ++i) {
        if (t->count >= CC_TAG_COUNT) {
            t->issue = CC_HEADER_LIMIT;
            return true;
        }
        const uint8_t *field = p + offset + 2 + i * 12;
        unsigned id = word(field, le), type = word(field + 2, le);
        uint32_t total = integer(field + 4, le), at = integer(field + 8, le);
        if (!section && (id == 0x8769 || id == 0x8825)) {
            if (type != 4 || total != 1 || !directory(t, p, n, at, le, id))
                missing(t, id == 0x8769 ? "EXIF" : "GPS", CC_HEADER_INVALID);
            continue;
        }
        char label[32];
        const char *name = section == 0x8825 ? NULL : exif_name(id);
        if (!name) {
            snprintf(label, sizeof(label), "%s 0x%04x", section == 0x8825 ? "GPS" : "EXIF", id);
            name = label;
        }
        if (!type || type >= sizeof(units) / sizeof(*units)) {
            missing(t, name, CC_HEADER_UNSUPPORTED);
            continue;
        }
        uint64_t bytes = (uint64_t)total * units[type];
        if (bytes > 4 && (at > n || bytes > n - at)) {
            missing(t, name, t->complete ? CC_HEADER_INVALID : CC_HEADER_LIMIT);
            continue;
        }
        const uint8_t *value = bytes <= 4 ? field + 8 : p + at;
        if (total == 1 && (type == 3 || type == 4)) {
            number(t, name, type == 3 ? word(value, le) : integer(value, le));
        } else if (total == 1 && type == 5) {
            char fraction[32];
            int len = snprintf(fraction, sizeof(fraction), "%u/%u", integer(value, le),
                               integer(value + 4, le));
            record(t, name, CC_NUMBER, (const uint8_t *)fraction, (size_t)len);
        } else {
            record(t, name, type == 2 || id == 0x2bc ? CC_TEXT : CC_BINARY, value, (size_t)bytes);
        }
    }
    return true;
}

static bool exif(struct tags *t, const uint8_t *p, size_t n)
{
    if (n >= 6 && !memcmp(p, "Exif\0\0", 6)) {
        p += 6;
        n -= 6;
    }
    if (n < 8 || (memcmp(p, "MM", 2) && memcmp(p, "II", 2)))
        return false;
    bool le = *p == 'I';
    return word(p + 2, le) == 42 && directory(t, p, n, integer(p + 4, le), le, 0);
}

static bool jpeg(struct tags *t, const uint8_t *p, size_t n)
{
    size_t at = 2;
    while (at < n && p[at++] == 0xff) {
        while (at < n && p[at] == 0xff)
            ++at;
        if (at == n)
            return false;
        uint8_t marker = p[at++];
        if (marker == 0xda || marker == 0xd9)
            return true;
        if (n - at < 2)
            return false;
        size_t length = word(p + at, false);
        if (length < 2 || length > n - at)
            return false;
        const uint8_t *value = p + at + 2;
        size_t size = length - 2;
        if (marker == 0xe0 && size >= 14 && !memcmp(value, "JFIF\0", 5)) {
            number(t, "JFIF density unit", value[7]);
            number(t, "JFIF X density", word(value + 8, false));
            number(t, "JFIF Y density", word(value + 10, false));
        } else if (marker == 0xe1 && size >= 6 && !memcmp(value, "Exif\0\0", 6)) {
            if (!exif(t, value, size))
                missing(t, "EXIF", CC_HEADER_INVALID);
        } else if (marker == 0xe1 && size >= 29 &&
                   !memcmp(value, "http://ns.adobe.com/xap/1.0/", 29)) {
            record(t, "XMP", CC_TEXT, value + 29, size - 29);
        } else if (marker == 0xed) {
            record(t, "APP13 (Photoshop / IPTC)", CC_BINARY, value, size);
        } else if (marker == 0xfe) {
            record(t, "Comment", CC_TEXT, value, size);
        } else if (marker >= 0xc0 && marker <= 0xc3 && size >= 5) {
            number(t, "Width", word(value + 3, false));
            number(t, "Height", word(value + 1, false));
            number(t, "Sample precision", value[0]);
            if (size >= 6)
                number(t, "Components", value[5]);
        }
        at += length;
    }
    return false;
}

static bool png(struct tags *t, const uint8_t *p, size_t n)
{
    size_t off = 8;
    while (off <= n && n - off >= 12) {
        size_t length = integer(p + off, false);
        const uint8_t *kind = p + off + 4, *data = kind + 4;
        if (length > n - off - 12) {
            /* The declared scan scope ends at image data. */
            return !memcmp(kind, "IDAT", 4) && !t->complete;
        }
        if (!memcmp(kind, "IEND", 4))
            return true;
        if (!memcmp(kind, "IHDR", 4) && length == 13) {
            number(t, "Width", integer(data, false));
            number(t, "Height", integer(data + 4, false));
            number(t, "Bit depth", data[8]);
            number(t, "Color type", data[9]);
            number(t, "Interlace method", data[12]);
        } else if (!memcmp(kind, "pHYs", 4) && length == 9) {
            number(t, "Pixels per unit X", integer(data, false));
            number(t, "Pixels per unit Y", integer(data + 4, false));
            number(t, "Pixel unit", data[8]);
        } else if (!memcmp(kind, "gAMA", 4) && length == 4) {
            number(t, "Gamma × 100000", integer(data, false));
        } else if (!memcmp(kind, "sRGB", 4) && length == 1) {
            number(t, "Rendering intent", data[0]);
        } else if (!memcmp(kind, "eXIf", 4)) {
            if (!exif(t, data, length))
                missing(t, "EXIF", CC_HEADER_INVALID);
        } else if (!memcmp(kind, "tEXt", 4) || !memcmp(kind, "iTXt", 4) ||
                   !memcmp(kind, "zTXt", 4)) {
            const uint8_t *end = memchr(data, 0, length);
            if (!end || end == data || end - data > 64)
                return false;
            char key[65] = {0};
            memcpy(key, data, (size_t)(end - data));
            size_t start = (size_t)(end - data) + 1;
            if (*kind == 'z' || (*kind == 'i' && start < length && data[start])) {
                missing(t, key, CC_HEADER_COMPRESSED);
            } else {
                if (*kind == 'i') {
                    if (length - start < 2)
                        return false;
                    start += 2;
                    for (int i = 0; i < 2; ++i) {
                        end = memchr(data + start, 0, length - start);
                        if (!end)
                            return false;
                        start = (size_t)(end - data) + 1;
                    }
                }
                record(t, key, CC_TEXT, data + start, length - start);
            }
        }
        off += 12 + length;
    }
    return false;
}

/* FLAC, Vorbis and Opus all use little-endian lengths in their comments.
 * Preserve duplicate keys and original value bytes, including embedded NUL. */
static bool comments(struct tags *t, const uint8_t *tags, size_t length, bool framing)
{
    if (length < 8)
        return false;
    size_t vendor = integer(tags, true);
    if (vendor > length - 8)
        return false;
    record(t, "Vendor", CC_TEXT, tags + 4, vendor);
    size_t count = integer(tags + 4 + vendor, true), at = vendor + 8;
    for (size_t j = 0; j < count; ++j) {
        if (t->count >= CC_TAG_COUNT) {
            t->issue = CC_HEADER_LIMIT;
            return true;
        }
        if (length - at < 4)
            return false;
        size_t size = integer(tags + at, true);
        at += 4;
        if (size > length - at)
            return false;
        const uint8_t *end = memchr(tags + at, '=', size);
        size_t name = end ? (size_t)(end - (tags + at)) : 0;
        if (!name || memchr(tags + at, 0, name))
            return false;
        if (name > 64) {
            missing(t, "Comment name", CC_HEADER_LIMIT);
        } else {
            char key[65] = {0};
            memcpy(key, tags + at, name);
            record(t, key, CC_TEXT, end + 1, size - name - 1);
        }
        at += size;
    }
    return !framing || (at < length && (tags[at] & 1));
}

static bool flac(struct tags *t, const uint8_t *p, size_t n)
{
    for (size_t i = 4; i <= n && n - i >= 4;) {
        unsigned kind = p[i];
        size_t length = integer(p + i, false) & 0xffffff;
        i += 4;
        if (length > n - i)
            return false;
        if ((kind & 127) == 0) {
            if (length != 34)
                return false;
            uint32_t audio = integer(p + i + 10, false);
            number(t, "Sample rate", audio >> 12);
            number(t, "Channels", ((audio >> 9) & 7) + 1);
            number(t, "Bits per sample", ((audio >> 4) & 31) + 1);
        } else if ((kind & 127) == 4 && !comments(t, p + i, length, false)) {
            return false;
        }
        if (kind & 128)
            return true;
        i += length;
    }
    return false;
}

/* Follow just the identification and comment packets of the first logical
 * Ogg stream. A continued packet can cross page boundaries. Its assembled
 * size can never exceed the sampled bytes, irrespective of tag lengths. */
static bool ogg_packets(struct tags *t, const uint8_t *p, size_t n, uint8_t *packet)
{
    if (n < 27 || !(p[5] & 2))
        return false;
    uint32_t stream = integer(p + 14, true), sequence = integer(p + 18, true);
    size_t at = 0, used = 0;
    bool identified = false, opus = false;
    while (n - at >= 27) {
        const uint8_t *page = p + at;
        size_t segments = page[26];
        at += 27;
        if (memcmp(page, "OggS\0", 5) || segments > n - at)
            return false;
        bool selected = stream == integer(page + 14, true);
        if (selected && (sequence++ != integer(page + 18, true) ||
                         (page[5] & 1) != (used != 0)))
            return false;
        at += segments;
        for (size_t i = 0; i < segments; ++i) {
            size_t length = page[27 + i];
            if (length > n - at)
                return false;
            if (selected) {
                memcpy(packet + used, p + at, length);
                used += length;
            }
            at += length;
            if (!selected || length == 255)
                continue;
            if (identified) {
                size_t skip = opus ? 8 : 7;
                if (used < skip || memcmp(packet, opus ? "OpusTags" : "\x03vorbis", skip))
                    return false;
                return comments(t, packet + skip, used - skip, !opus);
            }
            if (used >= 8 && !memcmp(packet, "OpusHead", 8)) {
                if (used < 19 || packet[8] >= 16 || !packet[9])
                    return false;
                opus = true;
                record(t, "Codec", CC_TEXT, packet, 4);
                number(t, "Channels", packet[9]);
                number(t, "Pre-skip", word(packet + 10, true));
                number(t, "Input sample rate", integer(packet + 12, true));
            } else if (used >= 7 && !memcmp(packet, "\x01vorbis", 7)) {
                if (used < 30 || integer(packet + 7, true) || !packet[11] ||
                    !integer(packet + 12, true) || !(packet[29] & 1))
                    return false;
                record(t, "Codec", CC_TEXT, packet + 1, 6);
                number(t, "Channels", packet[11]);
                number(t, "Sample rate", integer(packet + 12, true));
            } else {
                missing(t, "Ogg codec", CC_HEADER_UNSUPPORTED);
                return true;
            }
            identified = true;
            used = 0;
        }
    }
    return false;
}

static bool ogg(struct tags *t, const uint8_t *p, size_t n)
{
    uint8_t *packet = malloc(n);
    if (!packet) {
        t->issue = CC_HEADER_MEMORY;
        return false;
    }
    bool ok = ogg_packets(t, p, n, packet);
    free(packet);
    return ok;
}

/* Only read the file and DIB headers. Top-down rows use a negative signed
 * height, except in the 12-byte core header where both sizes are unsigned. */
static bool bmp(struct tags *t, const uint8_t *p, size_t n)
{
    if (n < 18)
        return false;
    uint32_t size = integer(p + 14, true);
    if (size > n - 14)
        return false;
    if (size == 12) {
        if (!word(p + 18, true) || !word(p + 20, true) || word(p + 22, true) != 1)
            return false;
        number(t, "Width", word(p + 18, true));
        number(t, "Height", word(p + 20, true));
        number(t, "Bits per pixel", word(p + 24, true));
        return true;
    }
    if (size != 40 && size != 52 && size != 56 && size != 108 && size != 124) {
        missing(t, "DIB header", CC_HEADER_UNSUPPORTED);
        return true;
    }
    uint32_t width = integer(p + 18, true), height = integer(p + 22, true);
    if (!width || width > INT32_MAX || !height || height == 0x80000000u || word(p + 26, true) != 1)
        return false;
    number(t, "Width", width);
    number(t, "Height", height > INT32_MAX ? 0u - height : height);
    number(t, "Top-down rows", height > INT32_MAX);
    number(t, "Bits per pixel", word(p + 28, true));
    number(t, "Compression", integer(p + 30, true));
    return true;
}

/* Photoshop image resources are length-delimited. Skip layers and raster
 * data entirely. Resource names and data each have independent even padding. */
static bool psd(struct tags *t, const uint8_t *p, size_t n)
{
    if (n < 26 || !word(p + 12, false) || !integer(p + 14, false) || !integer(p + 18, false))
        return false;
    number(t, "Channels", word(p + 12, false));
    number(t, "Height", integer(p + 14, false));
    number(t, "Width", integer(p + 18, false));
    number(t, "Bit depth", word(p + 22, false));
    number(t, "Color mode", word(p + 24, false));
    if (n < 34 || integer(p + 26, false) > n - 34)
        return false;
    size_t at = 30 + integer(p + 26, false), bytes = integer(p + at, false);
    at += 4;
    if (bytes > n - at)
        return false;
    size_t end = at + bytes;
    while (at < end) {
        if (end - at < 12 || memcmp(p + at, "8BIM", 4))
            return false;
        unsigned kind = word(p + at + 4, false);
        size_t name = 1u + p[at + 6];
        if (name + (name & 1) > end - at - 10)
            return false;
        at += 6 + name + (name & 1);
        size_t length = integer(p + at, false);
        at += 4;
        if (length > end - at || (length & 1) > end - at - length)
            return false;
        if (kind == 0x0424)
            record(t, "XMP", CC_TEXT, p + at, length);
        else if (kind == 0x0404)
            record(t, "IPTC", CC_BINARY, p + at, length);
        else if (kind == 0x0422 && !exif(t, p + at, length))
            missing(t, "EXIF", CC_HEADER_INVALID);
        at += length + (length & 1);
    }
    return true;
}

static bool riff(struct tags *t, const uint8_t *p, size_t n)
{
    size_t i = 12;
    while (i <= n && n - i >= 8) {
        const uint8_t *kind = p + i, *data = kind + 8;
        size_t length = integer(kind + 4, true);
        i += 8;
        if (i == 20 && !memcmp(p + 8, "WEBP", 4)) {
            size_t available = length > n - i ? n - i : length;
            if (!memcmp(kind, "VP8X", 4) && available >= 10) {
                number(t, "Width", 1 + (integer(data + 4, true) & 0xffffff));
                number(t, "Height", 1 + (integer(data + 6, true) >> 8));
                number(t, "Alpha", !!(data[0] & 16));
                number(t, "Animation", !!(data[0] & 2));
            } else if (!memcmp(kind, "VP8L", 4) && available >= 5 && data[0] == 0x2f) {
                uint32_t dims = integer(data + 1, true);
                number(t, "Width", 1 + (dims & 0x3fff));
                number(t, "Height", 1 + ((dims >> 14) & 0x3fff));
                number(t, "Alpha", (dims >> 28) & 1);
            } else if (!memcmp(kind, "VP8 ", 4) && available >= 10 &&
                       !memcmp(data + 3, "\x9d\x01\x2a", 3)) {
                number(t, "Width", word(data + 6, true) & 0x3fff);
                number(t, "Height", word(data + 8, true) & 0x3fff);
            }
        }
        if (length > n - i) {
            if (!t->complete && !memcmp(kind, "data", 4))
                return true;
            if (!t->complete && !memcmp(kind, "VP8", 3) && !(p[8] == 'W' && n >= 21 &&
                !memcmp(p + 12, "VP8X", 4) && (p[20] & 12)))
                return true;
            return false;
        }
        if (!memcmp(kind, "EXIF", 4) && !exif(t, data, length))
            missing(t, "EXIF", CC_HEADER_INVALID);
        if (!memcmp(kind, "XMP ", 4))
            record(t, "XMP", CC_TEXT, data, length);
        if (!memcmp(kind, "fmt ", 4) && length >= 16) {
            number(t, "Channels", word(data + 2, true));
            number(t, "Sample rate", integer(data + 4, true));
            number(t, "Bits per sample", word(data + 14, true));
        }
        if (!memcmp(kind, "LIST", 4) && length >= 4 && !memcmp(data, "INFO", 4)) {
            for (size_t j = 4; j <= length && length - j >= 8;) {
                size_t size = integer(data + j + 4, true);
                if (size > length - j - 8 || memchr(data + j, 0, 4))
                    return false;
                char name[5] = {0};
                memcpy(name, data + j, 4);
                record(t, name, CC_TEXT, data + j + 8, size);
                j += 8 + size + (size & 1);
            }
        }
        i += length + (length & 1);
    }
    return i == n && t->complete;
}

/* Skip raster data without decoding it. Comment extensions consist of
 * length-prefixed sub-blocks with one terminating zero per extension. */
static bool gif(struct tags *t, const uint8_t *p, size_t n)
{
    if (n < 13)
        return false;
    number(t, "Width", word(p + 6, true));
    number(t, "Height", word(p + 8, true));
    size_t at = 13 + ((p[10] & 128) ? 6u << (p[10] & 7) : 0);
    while (at < n) {
        uint8_t code = p[at++];
        if (code == 0x3b)
            return true;
        bool comment = false;
        if (code == 0x2c) {
            if (n - at < 9)
                return false;
            uint8_t flags = p[at + 8];
            at += 10 + ((flags & 128) ? 6u << (flags & 7) : 0);
        } else if (code == 0x21 && at < n) {
            comment = p[at++] == 0xfe;
        } else {
            return false;
        }
        for (;;) {
            if (at >= n)
                return false;
            size_t length = p[at++];
            if (!length)
                break;
            if (length > n - at)
                return false;
            if (comment)
                record(t, "Comment", CC_TEXT, p + at, length);
            at += length;
        }
    }
    return false;
}

static bool aiff(struct tags *t, const uint8_t *p, size_t n)
{
    size_t off = 12;
    while (off <= n && n - off >= 8) {
        const uint8_t *kind = p + off, *data = kind + 8;
        size_t len = integer(kind + 4, false);
        if (len > n - off - 8)
            return false;
        if (!memcmp(kind, "COMM", 4) && len >= 18) {
            number(t, "Channels", word(data, false));
            number(t, "Sample frames", integer(data + 2, false));
            number(t, "Bits per sample", word(data + 6, false));
        } else if (!memcmp(kind, "NAME", 4) || !memcmp(kind, "AUTH", 4) ||
                   !memcmp(kind, "ANNO", 4) || !memcmp(kind, "(c) ", 4)) {
            char key[5] = {0};
            memcpy(key, kind, 4);
            record(t, key, CC_TEXT, data, len);
        }
        off += len + 8 + (len & 1);
    }
    return off == n && t->complete;
}

/* Follow only known QuickTime containers. Preserve uninterpreted binary
 * values and reject truncated extended lengths before narrowing to size_t. */
static bool movie_boxes(struct tags *t, const uint8_t *p, size_t n, unsigned depth,
                        const char *tag, bool whole, bool *found)
{
    if (depth > 6)
        return false;
    while (n) {
        if (n < 8)
            return false;
        const uint8_t *kind = p + 4;
        uint64_t size = integer(p, false);
        size_t head = 8;
        if (size == 1) {
            if (n < 16)
                return false;
            size = ((uint64_t)integer(p + 8, false) << 32) | integer(p + 12, false);
            head = 16;
        } else if (!size) {
            if (!whole)
                return false;
            size = n;
        }
        if (size < head || size > n)
            return false;
        const uint8_t *data = p + head;
        size_t len = (size_t)size - head;
        if (!memcmp(kind, "ftyp", 4) && len >= 4) {
            record(t, "Brand", CC_TEXT, data, 4);
        } else if (!memcmp(kind, "mvhd", 4)) {
            if (!len || data[0] > 1 || len < (data[0] ? 32u : 20u))
                return false;
            size_t offset = data[0] ? 20 : 12;
            number(t, "Time scale", integer(data + offset, false));
            record(t, "Creation time (1904)", CC_BINARY, data + 4, data[0] ? 8 : 4);
            record(t, "Duration (ticks)", CC_BINARY, data + offset + 4, data[0] ? 8 : 4);
        } else if (tag && !memcmp(kind, "data", 4)) {
            if (len < 8)
                return false;
            record(t, tag, integer(data, false) == 1 ? CC_TEXT : CC_BINARY, data + 8, len - 8);
        } else {
            static const struct { const char *id, *key; } names[] = {
                {"\251nam", "Title"}, {"\251ART", "Artist"}, {"\251alb", "Album"},
                {"\251day", "Date"}, {"\251cmt", "Comment"}, {"\251gen", "Genre"},
                {"\251too", "Encoder"}, {"aART", "Album artist"}, {"cprt", "Copyright"}
            };
            const char *name = NULL;
            for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i) {
                if (!memcmp(kind, names[i].id, 4))
                    name = names[i].key;
            }
            bool meta = !memcmp(kind, "meta", 4);
            if (name || meta || !memcmp(kind, "moov", 4) || !memcmp(kind, "udta", 4) ||
                !memcmp(kind, "ilst", 4)) {
                size_t skip = meta ? 4 : 0;
                if (len < skip || !movie_boxes(t, data + skip, len - skip, depth + 1, name,
                                               true, found))
                    return false;
                if (!depth && !memcmp(kind, "moov", 4))
                    *found = true;
            }
        }
        p += (size_t)size;
        n -= (size_t)size;
    }
    return whole;
}

static bool movie(struct tags *t, const uint8_t *p, size_t n)
{
    bool found = false;
    bool ok = movie_boxes(t, p, n, 0, NULL, t->complete, &found);
    return ok && found;
}

typedef bool (*parser)(struct tags *, const uint8_t *, size_t);
static parser extractor(uint8_t hint)
{
    const char *name = cc_format_name(hint);
    if (!name)
        return NULL;
    if (!strcmp(name, "jpeg"))
        return jpeg;
    if (!strcmp(name, "png"))
        return png;
    if (!strcmp(name, "bmp"))
        return bmp;
    if (!strcmp(name, "psd"))
        return psd;
    if (!strcmp(name, "tiff") || !strcmp(name, "cr2"))
        return exif;
    if (!strcmp(name, "ogg"))
        return ogg;
    if (!strcmp(name, "flac"))
        return flac;
    if (!strcmp(name, "gif"))
        return gif;
    if (!strcmp(name, "aiff"))
        return aiff;
    if (!strcmp(name, "mp4") || !strcmp(name, "mov") || !strcmp(name, "m4a"))
        return movie;
    if (!strcmp(name, "webp") || !strcmp(name, "wav") || !strcmp(name, "avi"))
        return riff;
    return NULL;
}

static bool keep_bytes(struct cc_sample *s, const uint8_t *bytes, size_t count)
{
    if (count > CC_HEADER_BYTES - s->omitted - s->kept) {
        s->issue = CC_HEADER_LIMIT;
        return false;
    }
    if (s->kept + count > s->capacity) {
        size_t capacity = s->capacity ? s->capacity : 8192;
        while (capacity < s->kept + count)
            capacity *= 2;
        uint8_t *next = realloc(s->bytes, capacity);
        if (!next) {
            s->issue = CC_HEADER_MEMORY;
            return false;
        }
        s->capacity = capacity;
        s->bytes = next;
    }
    if (count)
        memcpy(s->bytes + s->kept, bytes, count);
    s->kept += count;
    return true;
}

/* Once the first eight bytes are present, only an extended length can
 * still be outstanding. Never search media bytes for a plausible tag. */
static size_t header_needed(const struct cc_sample *s)
{
    return (s->header < 8 ? 8 : 16) - s->header;
}

/* Media may precede or follow the movie metadata. Keep complete structural
 * boxes together for the bounded nested parser. Charge even discarded box
 * headers to the same budget, and never allocate based on a declared size. */
static void movie_input(struct cc_sample *s, const uint8_t *bytes, size_t count)
{
    while (count && !s->issue) {
        if (s->remaining || s->to_end) {
            size_t take = !s->to_end && s->remaining < count ? (size_t)s->remaining : count;
            if (s->retain && !keep_bytes(s, bytes, take))
                return;
            if (!s->to_end)
                s->remaining -= take;
            bytes += take;
            count -= take;
            continue;
        }
        size_t need = header_needed(s);
        size_t take = count < need ? count : need;
        if (!keep_bytes(s, bytes, take))
            return;
        s->header += take;
        if (take < need)
            return;
        bytes += take;
        count -= take;
        const uint8_t *p = s->bytes + s->kept - s->header;
        uint64_t size = integer(p, false);
        s->to_end = size == 0;
        if (size == 1) {
            if (s->header == 8)
                continue;
            size = ((uint64_t)integer(p + 8, false) << 32) | integer(p + 12, false);
        }
        if (!s->to_end && size < s->header) {
            s->issue = CC_HEADER_INVALID;
            return;
        }
        s->remaining = s->to_end ? 0 : size - s->header;
        const uint8_t *kind = p + 4;
        s->retain = !memcmp(kind, "ftyp", 4) || !memcmp(kind, "moov", 4) ||
                    !memcmp(kind, "meta", 4) || !memcmp(kind, "udta", 4) ||
                    !memcmp(kind, "ilst", 4) || !memcmp(kind, "mvhd", 4);
        if (!s->retain) {
            s->kept -= s->header;
            s->omitted += s->header;
        }
        s->header = 0;
    }
}

void cc_sample_input(struct cc_sample *s, const uint8_t *bytes, size_t count)
{
    if (s->skipped || s->issue || (!s->movie && s->kept == CC_HEADER_BYTES))
        return;
    if (!s->bytes) {
        size_t n = sizeof(s->prefix) - s->kept;
        if (n > count)
            n = count;
        memcpy(s->prefix + s->kept, bytes, n);
        s->kept += n;
        if (s->kept < sizeof(s->prefix))
            return;
        bytes += n;
        count -= n;
        parser parse = extractor(cc_format_hint(s->prefix, s->kept));
        if (!parse) {
            s->skipped = true;
            return;
        }
        s->movie = parse == movie;
        s->kept = 0;
        if (s->movie) {
            movie_input(s, s->prefix, sizeof(s->prefix));
            /* Charge the full signature read even if it ended inside mdat. */
            s->omitted = sizeof(s->prefix) - s->kept;
        } else if (!keep_bytes(s, s->prefix, sizeof(s->prefix))) {
            return;
        }
    }
    if (s->movie) {
        movie_input(s, bytes, count);
        return;
    }
    if (count > CC_HEADER_BYTES - s->kept)
        count = CC_HEADER_BYTES - s->kept;
    keep_bytes(s, bytes, count);
}

static void append(struct cc_entry *e, const uint8_t *data, size_t size)
{
    uint8_t *next = size <= CC_FRAME_MAX - e->metadata_size
                        ? realloc(e->metadata, e->metadata_size + size) : NULL;
    if (!next) {
        e->meta_flags |= CC_META_HEADER_PARTIAL;
        return;
    }
    e->metadata = next;
    memcpy(next + e->metadata_size, data, size);
    e->metadata_size += size;
    e->meta_flags |= CC_META_EMBEDDED;
    if (data[size - 5])
        e->meta_flags |= CC_META_HEADER_PARTIAL;
}

void cc_sample_finish(struct cc_sample *s, struct cc_entry *e, uint8_t hint)
{
    parser parse = extractor(hint);
    if (!parse)
        return;
    struct tags t = {.complete = s->movie || s->kept == e->key.size};
    if (s->issue == CC_HEADER_MEMORY)
        t.issue = CC_HEADER_MEMORY;
    else {
        bool ok = parse(&t, s->bytes ? s->bytes : s->prefix, s->kept);
        if (s->issue)
            t.issue = s->issue;
        else if (s->movie && (s->header || s->remaining))
            t.issue = CC_HEADER_INVALID;
        else if (!ok && !t.issue)
            t.issue = t.complete ? CC_HEADER_INVALID : CC_HEADER_LIMIT;
    }
    t.bytes[t.size] = (uint8_t)t.issue;
    cc_put32(t.bytes + t.size + 1, (uint32_t)t.size + 5);
    append(e, t.bytes, t.size + 5);
}

void cc_reuse_fields(const struct cc_entry *prior, struct cc_entry *e, int fd)
{
    if (!extractor(prior->format_hint))
        return;
    if ((prior->meta_flags & CC_META_EMBEDDED) && !(prior->meta_flags & CC_META_HEADER_PARTIAL)) {
        size_t at = cc_attribute_size(prior);
        append(e, prior->metadata + at, prior->metadata_size - at);
        return;
    }
#ifdef _WIN32
    /* Windows retries incomplete fields during a fresh primary-stream read. */
    (void)fd;
#else
    /* Retry optional header work without hashing a stable file again. */
    struct cc_sample sample = {0};
    uint8_t chunk[8192];
    uint64_t offset = 0;
    bool is_movie = extractor(prior->format_hint) == movie;
    while (!cc_cancelled && offset < e->key.size && !sample.skipped && !sample.issue) {
        size_t want = sizeof(chunk);
        if (sample.movie) {
            /* The digest is already verified. Advance over skipped payloads
             * without reading them or seeking beyond the observed file. */
            if (!sample.retain && (sample.remaining || sample.to_end)) {
                if (sample.to_end || sample.remaining > e->key.size - offset)
                    break;
                offset += sample.remaining;
                sample.remaining = 0;
                continue;
            }
            if (!sample.remaining && !sample.to_end)
                want = header_needed(&sample);
            else if (!sample.to_end && sample.remaining < want)
                want = (size_t)sample.remaining;
        } else if (is_movie && offset < sizeof(sample.prefix)) {
            want = sizeof(sample.prefix) - (size_t)offset;
        }
        size_t budget = CC_HEADER_BYTES - sample.kept - sample.omitted;
        if (!budget) {
            if (sample.movie)
                sample.issue = CC_HEADER_LIMIT;
            break;
        }
        if (want > budget)
            want = budget;
        if (want > e->key.size - offset)
            want = (size_t)(e->key.size - offset);
        ssize_t got = pread(fd, chunk, want, (off_t)offset);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0) {
            const uint8_t unavailable[5] = {CC_HEADER_READ, 5};
            append(e, unavailable, sizeof(unavailable));
            free(sample.bytes);
            return;
        }
        cc_sample_input(&sample, chunk, (size_t)got);
        offset += (size_t)got;
    }
    cc_sample_finish(&sample, e, prior->format_hint);
    free(sample.bytes);
#endif
}
