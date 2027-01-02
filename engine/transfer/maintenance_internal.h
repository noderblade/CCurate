#ifndef CC_MAINTENANCE_INTERNAL_H
#define CC_MAINTENANCE_INTERNAL_H
#include "ccurate/maintenance_reply.h"

static inline struct cc_maintenance_reply *cc_maintenance(void)
{
    return cc_active_job ? cc_active_job->maintenance : NULL;
}

void cc_management_result(const char *uuid, const char *token, size_t count);
bool cc_archive_detail_write(FILE *stream, enum cc_detail_kind kind,
                             const char *path, const char *destination, const char *subject,
                             uint64_t bytes, const struct cc_entry *entry, const char *availability,
                             const char *conflict, const char *metadata);
#endif
