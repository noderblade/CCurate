#ifndef CC_READER_H
#define CC_READER_H
#include "ccurate/project.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
GdkPixbuf *thumbnail(const char *file, int size, bool preview);
GdkPixbuf *cc_review_image(const char *file, int position, unsigned limit, int *count);
void cc_capture_fields(const uint8_t *bytes, size_t length, bool complete,
                       void (*emit)(void *, const char *), void *context);
int analysis(const char *op, const char *project, int n, char **args, struct cc_error *err);
#endif
