#include "bundle.h"

#include <errno.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>
#include <mach-o/dyld.h>
#include <stdlib.h>
#include <unistd.h>

/* GdkPixbuf expects an absolute path for every external loader. Register
 * the complete list eagerly, then discard the private temporary cache.
 * Never modify the installed bundle or rely on its original location. */
static void image_loaders(const char *resources, const char *frameworks)
{
    g_autofree char *source = g_build_filename(resources, "loaders.in", NULL);
    g_autofree char *pattern = NULL;
    if (!g_file_get_contents(source, &pattern, NULL, NULL))
        return;
    g_auto(GStrv) parts = g_strsplit(pattern, "@CCURATE_MODULES@", -1);
    g_autofree char *escaped = g_strescape(frameworks, NULL);
    g_autofree char *data = g_strjoinv(escaped, parts);
    g_autofree char *path = NULL;
    int fd = g_file_open_tmp("ccurate-images-XXXXXX", &path, NULL);
    if (fd < 0)
        return;
    size_t left = strlen(data);
    for (const char *p = data; left;) {
        ssize_t n = write(fd, p, left);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        p += n;
        left -= (size_t)n;
    }
    if (!close(fd) && !left) {
        g_setenv("GDK_PIXBUF_MODULE_FILE", path, TRUE);
        g_slist_free(gdk_pixbuf_get_formats());
        g_unsetenv("GDK_PIXBUF_MODULE_FILE");
    }
    g_unlink(path);
}

void cc_macos_resources(void)
{
    uint32_t length = 0;
    _NSGetExecutablePath(NULL, &length);
    g_autofree char *raw = g_malloc(length);
    if (!length || _NSGetExecutablePath(raw, &length))
        return;
    g_autofree char *path = realpath(raw, NULL);
    if (!path)
        return;
    g_autofree char *bin = g_path_get_dirname(path);
    if (!g_str_has_suffix(bin, ".app/Contents/MacOS"))
        return;
    g_autofree char *contents = g_path_get_dirname(bin);
    g_autofree char *frameworks = g_build_filename(contents, "Frameworks", NULL);
    g_autofree char *resources = g_build_filename(contents, "Resources", NULL);
    g_autofree char *share = g_build_filename(resources, "share", NULL);
    g_autofree char *schemas = g_build_filename(share, "glib-2.0", "schemas", NULL);
    g_autofree char *fonts = g_build_filename(resources, "fonts.conf", NULL);
    g_autofree char *poppler = g_build_filename(share, "poppler", NULL);
    g_setenv("XDG_DATA_DIRS", share, TRUE);
    g_setenv("GSETTINGS_SCHEMA_DIR", schemas, TRUE);
    g_setenv("FONTCONFIG_FILE", fonts, TRUE);
    g_setenv("POPPLER_DATADIR", poppler, TRUE);
    image_loaders(resources, frameworks);
}
