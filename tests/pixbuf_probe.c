/* Reproduce a system that delegates image formats to external processes.
 * Built-in pixbuf modules can survive an empty module cache, so explicitly
 * refuse input probes and reject any attempt to use the external saver. */
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdlib.h>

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
