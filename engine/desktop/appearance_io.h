#ifndef CC_APPEARANCE_IO_H
#define CC_APPEARANCE_IO_H

#include <gtk/gtk.h>

void cc_appearance_files(GtkWidget *box, GObject *form);
GKeyFile *cc_appearance_snapshot(GObject *form);
gboolean cc_appearance_preview(GObject *form, GKeyFile *key);

#endif
