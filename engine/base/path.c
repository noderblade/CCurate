/* Shared catalog path grammar for the engine and the native GTK browser. */
#include "ccurate/base.h"
#include <string.h>

bool cc_valid_path(const char *rel)
{
    if (!rel || !*rel || *rel == '/') {
        return false;
    }
    for (;;) {
        const char *end = strchr(rel, '/');
        size_t n = end ? (size_t)(end - rel) : strlen(rel);
        if (!n || (n == 1 && *rel == '.') || (n == 2 && !memcmp(rel, "..", 2))) {
            return false;
        }
        if (!end) {
            return true;
        }
        rel = end + 1;
    }
}
