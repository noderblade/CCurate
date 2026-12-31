/* Catalog codes are persistent. Append new codes, never renumber them.
 * These are conservative container hints. No filename or decoder is involved. */
#include "ccurate/base.h"
#include <string.h>

enum format {
    unobserved,
    unknown,
    jpeg,
    png,
    gif,
    webp,
    tiff,
    cr2,
    pdf,
    wav,
    avi,
    flac,
    ogg,
    mp4,
    mov,
    avif,
    heif,
    zip,
    gzip,
    xz,
    zstd,
    seven_zip,
    rar,
    ebml,
    bmp,
    psd,
    jxl,
    aiff,
    m4a,
    cr3,
    bzip2
};

static const char *const names[] = {
    "unobserved", "unknown", "jpeg", "png", "gif",  "webp", "tiff", "cr2",  "pdf",  "wav",  "avi",
    "flac",       "ogg",     "mp4",  "mov", "avif", "heif", "zip",  "gzip", "xz",   "zstd", "7z",
    "rar",        "ebml",    "bmp",  "psd", "jxl",  "aiff", "m4a",  "cr3",  "bzip2"};

_Static_assert(sizeof(names) / sizeof(*names) == bzip2 + 1 && bzip2 < 32,
               "Source catalog format code table");

const char *cc_format_name(unsigned int hint)
{
    return hint < sizeof(names) / sizeof(*names) ? names[hint] : NULL;
}

uint8_t cc_format_hint(const unsigned char *p, size_t n)
{
    if (!n)
        return unobserved;
#define at(offset, signature)                                                                      \
    (n >= (offset) + sizeof(signature) - 1 &&                                                      \
     !memcmp(p + (offset), signature, sizeof(signature) - 1))
    switch (p[0]) {
    case 0xff:
        if (at(0, "\xff\xd8\xff"))
            return jpeg;
        if (at(0, "\xff\x0a"))
            return jxl;
        break;
    case 0x89:
        if (at(0, "\x89PNG\r\n\x1a\n"))
            return png;
        break;
    case 'G':
        if (at(0, "GIF89a") || at(0, "GIF87a"))
            return gif;
        break;
    case 'R':
        if (at(0, "RIFF")) {
            if (at(8, "WEBP"))
                return webp;
            if (at(8, "WAVE"))
                return wav;
            if (at(8, "AVI "))
                return avi;
        }
        if (at(0, "Rar!\x1a\x07\x00") || at(0, "Rar!\x1a\x07\x01\x00"))
            return rar;
        break;
    case 'I':
    case 'M':
        if (at(0, "II*\0") || at(0, "MM\0*"))
            return at(8, "CR\2\0") ? cr2 : tiff;
        break;
    case '%':
        if (at(0, "%PDF-"))
            return pdf;
        break;
    case 'f':
        if (at(0, "fLaC"))
            return flac;
        break;
    case 'O':
        if (at(0, "OggS\0"))
            return ogg;
        break;
    case 'F':
        if (at(0, "FORM") && (at(8, "AIFF") || at(8, "AIFC")))
            return aiff;
        break;
    case 'B':
        if (at(0, "BM") && at(6, "\0\0\0\0") && n >= 14)
            return bmp;
        if (at(0, "BZh") && n >= 4 && p[3] >= '1' && p[3] <= '9')
            return bzip2;
        break;
    case '8':
        if (at(0, "8BPS\0\1") || at(0, "8BPS\0\2"))
            return psd;
        break;
    case 'P':
        if (at(0, "PK\3\4") || at(0, "PK\5\6"))
            return zip;
        break;
    case 0x1f:
        if (at(0, "\x1f\x8b\x08"))
            return gzip;
        break;
    case 0xfd:
        if (at(0, "\xfd"
                  "7zXZ\0"))
            return xz;
        break;
    case 0x28:
        if (at(0, "\x28\xb5\x2f\xfd"))
            return zstd;
        break;
    case '7':
        if (at(0, "7z\xbc\xaf\x27\x1c"))
            return seven_zip;
        break;
    case 0x1a:
        if (at(0, "\x1a\x45\xdf\xa3"))
            return ebml;
        break;
    case 0:
        if (at(0, "\0\0\0\x0cJXL \r\n\x87\n"))
            return jxl;
        if (!at(4, "ftyp") || n < 12)
            break;
        if (at(8, "avif") || at(8, "avis"))
            return avif;
        if (at(8, "heic") || at(8, "heix") || at(8, "hevc") || at(8, "hevx"))
            return heif;
        if (at(8, "crx "))
            return cr3;
        if (at(8, "qt  "))
            return mov;
        if (at(8, "M4A "))
            return m4a;
        if (at(8, "mp41") || at(8, "mp42") || at(8, "isom") || at(8, "M4V "))
            return mp4;
        break;
    }
#undef at
    return unknown;
}
