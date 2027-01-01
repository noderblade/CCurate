/* Shared query wire values and optional checked row masks. These helpers
 * never resolve a recorded source root or open a project destination. */
#include "directory.h"
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

void escaped(const char *s)
{
    while (*s) {
        unsigned char ch = *s++;
        if (ch < 32 || ch >= 127 || ch == '%')
            fprintf(cc_output(), "%%%02X", ch);
        else
            fputc(ch, cc_output());
    }
}

int cc_decimal(const char *s, uint64_t *v)
{
    char *end;
    errno = 0;
    *v = strtoull(s, &end, 10);
    return !*s || *s == '-' || *end || errno;
}

int cc_check_directory_mask(const struct cc_project *p, int id, struct cc_error *err)
{
    const struct cc_directory_mask *mask = cc_active_job ? cc_active_job->mask : NULL;
    if (!mask)
        return 0;
    const struct cc_source *s = id >= 0 && (size_t)id < p->count ? p->sources + id : NULL;
    if (!s || !s->info || strcmp(s->uuid, mask->uuid) || strcmp(s->info->token, mask->token) ||
        strcmp(p->snapshot, mask->snapshot) || s->info->rows != mask->rows)
        return cc_fail(err, "Unsecured folder changed. Refresh Files and select the scope again.");
    return 0;
}
