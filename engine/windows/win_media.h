#ifndef CC_WIN_MEDIA_READER_H
#define CC_WIN_MEDIA_READER_H
#include "ccurate/catalog.h"

int cc_reader_media(struct cc_catalog *catalog, const char *verb, int n, char **args,
                    struct cc_error *err);
#endif
