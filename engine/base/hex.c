/* Lowercase digest display shared by the engine and native readers. */
#include "ccurate/base.h"

void cc_hex(const uint8_t *in, size_t length, char *out)
{
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < length; ++i) {
        *out++ = digits[in[i] >> 4];
        *out++ = digits[in[i] & 15];
    }
    *out = 0;
}
