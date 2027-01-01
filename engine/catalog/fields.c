#include "fields.h"
#include "private.h"
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

/* Capture only structural fields from the prefix of the verified byte
 * stream. No decoders, filename guesses, quality judgments or similarity
 * work run here. Untrusted lengths are checked before every field access. */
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
    if (!length || length > 64 || n > CC_TAG_BYTES ||
        t->size + n + length + 9 > CC_TAG_BYTES || t->count >= CC_TAG_COUNT) {
        t->issue = CC_HEADER_LIMIT;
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
    case 0x131: return "Software";
    case 0x132: return "DateTime";
    case 0x13b: return "Artist";
    case 0x2bc: return "XMP";
    case 0x8298: return "Copyright";
    case 0x829a: return "ExposureTime";
    case 0x829d: return "FNumber";
    case 0x83bb: return "IPTC";
    case 0x8827: return "ISO";
    case 0x9003: return "DateTimeOriginal";
    case 0x9004: return "DateTimeDigitized";
    case 0x9010: return "OffsetTime";
    case 0x9011: return "OffsetTimeOriginal";
    case 0x9012: return "OffsetTimeDigitized";
    case 0x920a: return "FocalLength";
    case 0x9286: return "UserComment";
    case 0x9290: return "SubSecTime";
    case 0x9291: return "SubSecTimeOriginal";
    case 0x9292: return "SubSecTimeDigitized";
    case 0xa002: return "PixelXDimension";
    case 0xa003: return "PixelYDimension";
    case 0xa420: return "ImageUniqueID";
    case 0xa431: return "BodySerialNumber";
    case 0xa433: return "LensMake";
    case 0xa434: return "LensModel";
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
        if (marker == 0xe1 && size >= 6 && !memcmp(value, "Exif\0\0", 6)) {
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

static bool flac(struct tags *t, const uint8_t *p, size_t n)
{
    for (size_t i = 4; i <= n && n - i >= 4;) {
        unsigned kind = p[i];
        size_t length = integer(p + i, false) & 0xffffff;
        i += 4;
        if (length > n - i)
            return false;
        if ((kind & 127) == 4) {
            const uint8_t *tags = p + i;
            if (length < 8)
                return false;
            size_t vendor = integer(tags, true);
            if (vendor > length - 8)
                return false;
            record(t, "Vendor", CC_TEXT, tags + 4, vendor);
            size_t count = integer(tags + 4 + vendor, true), at = vendor + 8;
            for (size_t j = 0; j < count; ++j) {
                if (length - at < 4)
                    return false;
                size_t size = integer(tags + at, true);
                at += 4;
                if (size > length - at)
                    return false;
                const uint8_t *end = memchr(tags + at, '=', size);
                size_t name = end ? (size_t)(end - (tags + at)) : 0;
                if (!name || name > 64 || memchr(tags + at, 0, name))
                    return false;
                char key[65] = {0};
                memcpy(key, tags + at, name);
                record(t, key, CC_TEXT, end + 1, size - name - 1);
                at += size;
            }
        }
        if (kind & 128)
            return true;
        i += length;
    }
    return false;
}

static bool riff(struct tags *t, const uint8_t *p, size_t n)
{
    size_t i = 12;
    while (i <= n && n - i >= 8) {
        const uint8_t *kind = p + i, *data = kind + 8;
        size_t length = integer(kind + 4, true);
        i += 8;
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
    if (!strcmp(name, "tiff") || !strcmp(name, "cr2"))
        return exif;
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

void cc_sample_input(struct cc_sample *s, const uint8_t *bytes, size_t count)
{
    if (s->skipped || s->failed || s->kept == CC_HEADER_BYTES)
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
        if (!extractor(cc_format_hint(s->prefix, s->kept))) {
            s->skipped = true;
            return;
        }
        s->capacity = 8192;
        s->bytes = malloc(s->capacity);
        if (!s->bytes) {
            s->failed = true;
            return;
        }
        memcpy(s->bytes, s->prefix, s->kept);
    }
    if (count > CC_HEADER_BYTES - s->kept)
        count = CC_HEADER_BYTES - s->kept;
    if (s->kept + count > s->capacity) {
        size_t capacity = s->capacity;
        while (capacity < s->kept + count)
            capacity *= 2;
        uint8_t *next = realloc(s->bytes, capacity);
        if (!next) {
            s->failed = true;
            return;
        }
        s->capacity = capacity;
        s->bytes = next;
    }
    memcpy(s->bytes + s->kept, bytes, count);
    s->kept += count;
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
    struct tags t = {.complete = s->kept == e->key.size};
    if (s->failed)
        t.issue = CC_HEADER_MEMORY;
    else if (!parse(&t, s->bytes ? s->bytes : s->prefix, s->kept) && !t.issue)
        t.issue = t.complete ? CC_HEADER_INVALID : CC_HEADER_LIMIT;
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
    while (!cc_cancelled && sample.kept < CC_HEADER_BYTES && sample.kept < e->key.size &&
           !sample.skipped && !sample.failed) {
        ssize_t got = pread(fd, chunk, sizeof(chunk), (off_t)sample.kept);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0) {
            const uint8_t unavailable[5] = {CC_HEADER_READ, 5};
            append(e, unavailable, sizeof(unavailable));
            free(sample.bytes);
            return;
        }
        cc_sample_input(&sample, chunk, (size_t)got);
    }
    cc_sample_finish(&sample, e, prior->format_hint);
    free(sample.bytes);
#endif
}
