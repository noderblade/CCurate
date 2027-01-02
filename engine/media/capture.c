/* Explicit quality review reads only a bounded header. Corrupt, compressed
 * or incomplete tags are unavailable evidence, never proof of absence. */
#include "reader.h"
#include <string.h>

struct capture {
    void (*emit)(void *, const char *);
    void *context;
    char original[40], digitized[40], modified[40];
    bool unavailable, expected;
    unsigned orientation;
};

static uint16_t u16(const uint8_t *p, bool little)
{
    return little ? p[0] | p[1] << 8 : p[0] << 8 | p[1];
}

static uint32_t u32(const uint8_t *p, bool little)
{
    uint32_t a = u16(p, little), b = u16(p + 2, little);
    return little ? a | b << 16 : a << 16 | b;
}

static void record(struct capture *c, char *out, const uint8_t *value, size_t n)
{
    while (n && (!value[n - 1] || value[n - 1] == ' ')) {
        --n;
    }
    if (!n) {
        return;
    }
    if (n >= sizeof(c->original) || memchr(value, 0, n)) {
        c->unavailable = true;
        return;
    }
    char text[40] = {0};
    for (size_t i = 0; i < n; ++i) {
        text[i] = g_ascii_isprint(value[i]) ? value[i] : '?';
    }
    if (*out && strcmp(out, text)) {
        g_autofree char *reason =
            g_strdup_printf("Conflicting embedded dates  %s and %s", out, text);
        c->emit(c->context, reason);
    } else {
        memcpy(out, text, n + 1);
    }
}

static bool directory(struct capture *c, const uint8_t *data, size_t size, uint32_t offset,
                      bool little, bool nested)
{
    if (offset < 8 || offset > size || size - offset < 2) {
        return false;
    }
    size_t entries = u16(data + offset, little);
    if (entries > (size - offset - 2) / 12) {
        return false;
    }
    for (size_t i = 0; i < entries; ++i) {
        const uint8_t *field = data + offset + 2 + 12 * i;
        unsigned tag = u16(field, little);
        unsigned type = u16(field + 2, little);
        uint32_t len = u32(field + 4, little);
        uint32_t at = u32(field + 8, little);
        if (!c->emit) {
            if (tag == 0x0112 && type == 3 && len == 1) {
                c->orientation = u16(field + 8, little);
                return true;
            }
            continue;
        }
        if (!nested && tag == 0x8769) {
            if (type != 4 || len != 1 || !directory(c, data, size, at, little, true)) {
                return false;
            }
        }
        char *out = tag == 0x9003   ? c->original
                    : tag == 0x9004 ? c->digitized
                    : tag == 0x0132 ? c->modified
                                    : NULL;
        if (out) {
            if (type != 2 || (len > 4 && (at > size || len > size - at))) {
                return false;
            }
            record(c, out, len <= 4 ? field + 8 : data + at, len);
        }
    }
    return true;
}

static bool exif(struct capture *c, const uint8_t *p, size_t n)
{
    c->expected = true;
    if (n < 8 || (memcmp(p, "II", 2) && memcmp(p, "MM", 2))) {
        return false;
    }
    bool little = p[0] == 'I';
    return u16(p + 2, little) == 42 && directory(c, p, n, u32(p + 4, little), little, false);
}

unsigned cc_exif_orientation(const uint8_t *bytes, size_t length)
{
    struct capture c = {0};
    return exif(&c, bytes, length) && c.orientation <= 8 ? c.orientation : 0;
}

static bool jpeg(struct capture *c, const uint8_t *p, size_t n)
{
    c->expected = true;
    size_t pos = 2;
    while (pos < n && p[pos++] == 0xff) {
        while (pos < n && p[pos] == 0xff) {
            ++pos;
        }
        if (pos == n) {
            return false;
        }
        uint8_t marker = p[pos++];
        if (marker == 0xda || marker == 0xd9) {
            return true;
        }
        if (n - pos < 2) {
            return false;
        }
        size_t len = u16(p + pos, false);
        if (len < 2 || len > n - pos) {
            return false;
        }
        if (marker == 0xe1 && len >= 8 && !memcmp(p + pos + 2, "Exif\0\0", 6) &&
            !exif(c, p + pos + 8, len - 8)) {
            return false;
        }
        pos += len;
    }
    return false;
}

static bool png(struct capture *c, const uint8_t *p, size_t n, bool complete)
{
    for (size_t pos = 8; n - pos >= 12;) {
        size_t len = u32(p + pos, false);
        const uint8_t *kind = p + pos + 4, *data = kind + 4;
        if (len > n - pos - 12) {
            return !complete && !memcmp(kind, "IDAT", 4) && !c->expected;
        }
        if (!memcmp(kind, "IEND", 4)) {
            return true;
        }
        if (!memcmp(kind, "eXIf", 4) && !exif(c, data, len)) {
            return false;
        }
        if (!memcmp(kind, "tEXt", 4) && len >= 17 && !memcmp(data, "DateTimeOriginal\0", 17)) {
            c->expected = true;
            record(c, c->original, data + 17, len - 17);
        }
        pos += len + 12;
    }
    return false;
}

static gint64 date_value(struct capture *c, const char *name, const char *text)
{
    if (!*text) {
        return 0;
    }
    int year, month, day, h, m, s;
    g_autoptr(GDateTime) time = NULL;
    if (strlen(text) == 19 &&
        sscanf(text, "%4d:%2d:%2d %2d:%2d:%2d", &year, &month, &day, &h, &m, &s) == 6 &&
        year >= 1 && year <= 9999 && month >= 1 && month <= 12 && day > 0 && day <= 31 && h >= 0 &&
        h < 24 && m >= 0 && m < 60 && s >= 0 && s < 60) {
        time = g_date_time_new_utc(year, month, day, h, m, s);
    }
    gint64 stamp = time ? g_date_time_to_unix(time) : 0;
    if (!time || year < 1800 || stamp > g_get_real_time() / G_USEC_PER_SEC + 86400) {
        g_autofree char *reason = g_strdup_printf("Implausible %s  %s", name, text);
        c->emit(c->context, reason);
        return 0;
    }
    return stamp;
}

void cc_capture_fields(const uint8_t *bytes, size_t length, bool complete,
                       void (*emit)(void *, const char *), void *context)
{
    struct capture c = {.emit = emit, .context = context};
    bool ok = true;
    if (length >= 3 && !memcmp(bytes, "\xff\xd8\xff", 3)) {
        ok = jpeg(&c, bytes, length);
    } else if (length >= 8 && !memcmp(bytes, "\211PNG\r\n\032\n", 8)) {
        ok = png(&c, bytes, length, complete);
    } else if (length >= 4 && (!memcmp(bytes, "II\052\0", 4) || !memcmp(bytes, "MM\0\052", 4))) {
        ok = exif(&c, bytes, length);
    }
    if (!ok || c.unavailable) {
        emit(context, "Embedded dates unavailable. Header incomplete or unreadable");
    } else if (c.expected && !*c.original) {
        emit(context, "Missing capture date (DateTimeOriginal)");
    }
    gint64 captured = date_value(&c, "DateTimeOriginal", c.original);
    gint64 digitized = date_value(&c, "DateTimeDigitized", c.digitized);
    gint64 modified = date_value(&c, "DateTime", c.modified);
    if (captured && ((digitized && captured > digitized + 86400) ||
                     (modified && captured > modified + 86400))) {
        g_autofree char *reason = g_strdup_printf(
            "Conflicting dates. Capture %s is after %s %s", c.original,
            digitized && captured > digitized + 86400 ? "digitization" : "modification",
            digitized && captured > digitized + 86400 ? c.digitized : c.modified);
        emit(context, reason);
    }
}
