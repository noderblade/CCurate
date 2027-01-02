/* Reproduce a system that delegates image formats to external processes.
 * Built-in pixbuf modules can survive an empty module cache, so explicitly
 * refuse input probes and reject any attempt to use the external saver. */
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <poppler.h>
#include <stdio.h>
#include <stdlib.h>

/* Let the parent change the file after Poppler has produced a valid page,
 * before the helper publishes it. Keep the actual sandbox in force. */
void __real_poppler_page_render(PopplerPage *page, cairo_t *cr);
void __wrap_poppler_page_render(PopplerPage *page, cairo_t *cr)
{
    __real_poppler_page_render(page, cr);
    if (g_getenv("CC_TEST_PAUSE_PDF")) {
        if (putchar('!') == EOF || fflush(stdout) || getchar() != 'x')
            exit(2);
    }
}

GdkPixbufFormat *__wrap_gdk_pixbuf_get_file_info(const char *file, int *width, int *height)
{
    (void)file;
    (void)width;
    (void)height;
    return NULL;
}

gboolean __wrap_gdk_pixbuf_save_to_buffer(GdkPixbuf *pixbuf, char **buffer, gsize *size,
                                           const char *type, GError **err, ...)
{
    (void)pixbuf;
    (void)buffer;
    (void)size;
    (void)type;
    (void)err;
    g_printerr("Preview output requires a pixbuf saver\n");
    exit(2);
}
