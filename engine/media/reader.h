#ifndef CC_READER_H
#define CC_READER_H
#include "ccurate/project.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
GdkPixbuf *thumbnail(const char *file, int size, bool preview);
int analysis(const char *op, const char *project, const char *uuid, const char *scope,
             struct cc_error *err);
#endif
