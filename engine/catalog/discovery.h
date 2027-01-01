#ifndef CC_CATALOG_DISCOVERY_H
#define CC_CATALOG_DISCOVERY_H
#include "ccurate/base.h"
#include <dirent.h>

struct cc_discovery {
    uint64_t files, names, bytes;
    bool failed, size_failed;
};
void cc_discover_item(struct cc_discovery *count, const struct cc_info *info, int fd,
                      const char *prefix, const struct dirent *item,
                      void (*progress)(void *, const char *), void *context);
#endif
