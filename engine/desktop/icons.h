#ifndef CC_DESKTOP_ICONS_H
#define CC_DESKTOP_ICONS_H

#include <gtk/gtk.h>

/* Unparented, decorative icon. Keep an accessible name on the owning control. */
GtkWidget *cc_icon(const char *name);
/* Pure filename hint. Never probes the file or determines its real contents. */
const char *cc_file_symbol(const char *path, gboolean folder);

#endif
