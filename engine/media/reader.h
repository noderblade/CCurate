#ifndef CC_READER_H
#define CC_READER_H
#include "ccurate/project.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
GdkPixbuf *thumbnail(const char *file, int size, bool preview);
GdkPixbuf *cc_review_image(const char *file, int position, unsigned limit, int *count);
#define CC_IMAGE_PIXELS 200000000
GdkPixbuf *cc_jpeg_image(FILE *input, int size, int *width, int *height, struct cc_error *err);
GdkPixbuf *cc_png_image(FILE *input, int size, int *width, int *height, struct cc_error *err);
int cc_png_output(GdkPixbuf *pix, guchar **data, gsize *length, struct cc_error *err);
GdkPixbuf *cc_raster_fallback(const char *file, const char *hint, int size, int *width,
                              int *height, struct cc_error *err);
unsigned cc_exif_orientation(const uint8_t *bytes, size_t length);
void cc_capture_fields(const uint8_t *bytes, size_t length, bool complete,
                       void (*emit)(void *, const char *), void *context);
int analysis(const char *op, const char *project, int n, char **args, struct cc_error *err);
#endif
