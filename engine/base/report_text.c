#include "ccurate/report_text.h"
#include <string.h>

/* Keep readable UTF-8 on ordinary paths. For invalid byte sequences use
 * byte-for-codepoint escapes throughout this row and mark its encoding. */
bool cc_utf8(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned c = *p++;
        if (c < 128) {
            continue;
        }
        if (c < 0xc2 || c > 0xf4 || (c == 0xe0 && *p < 0xa0) || (c == 0xed && *p >= 0xa0) ||
            (c == 0xf0 && *p < 0x90) || (c == 0xf4 && *p >= 0x90)) {
            return false;
        }
        unsigned n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        while (n--) {
            if ((*p++ & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

void cc_json_string(FILE *out, const char *s, bool raw)
{
    const unsigned char *p = (const unsigned char *)s;
    fputc('"', out);
    while (*p) {
        if (*p == '"' || *p == '\\' || *p < ' ' || (!raw && *p >= 127)) {
            fprintf(out, "\\u%04x", (unsigned)*p);
        } else {
            fputc(*p, out);
        }
        p++;
    }
    fputc('"', out);
}

/* The tabular formats use reversible byte escapes. Escape leading formula
 * triggers even inside quoted CSV cells, including after leading spaces. */
void cc_table_field(FILE *out, const char *s, bool html, bool from_user)
{
    bool raw = cc_utf8(s);
    bool prefix = true;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned char c = *p++;
        bool formula = !html && from_user && prefix && strchr("=+-@", c);
        if (formula || c < ' ' || c == 127 || c == '\\' || (!raw && c >= 128)) {
            fprintf(out, "\\x%02X", (unsigned)c);
        } else if (html && c == '<') {
            fputs("&lt;", out);
        } else if (html && c == '>') {
            fputs("&gt;", out);
        } else if (html && c == '&') {
            fputs("&amp;", out);
        } else if (html && c == '\'') {
            fputs("&#39;", out);
        } else if (c == '"') {
            fputs(html ? "&quot;" : "\"\"", out);
        } else {
            fputc(c, out);
        }
        prefix = prefix && c == ' ';
    }
}
