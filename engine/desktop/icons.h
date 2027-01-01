#ifndef CC_DESKTOP_ICONS_H
#define CC_DESKTOP_ICONS_H

#include <gtk/gtk.h>

/* Unparented, decorative icon. Keep an accessible name on the owning control. */
GtkWidget *cc_icon(const char *name);

#endif
