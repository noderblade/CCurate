#ifndef CC_FOLDER_PICKER_H
#define CC_FOLDER_PICKER_H

#include "ui.h"

/* The displayed escape sequences are never parsed as filesystem bytes. */
const char *cc_picked_path(GtkWidget *entry);
void cc_set_picked_path(GtkWidget *entry, const char *path);
void cc_browse_folder(GtkWidget *entry);
void cc_show_picker(GtkWidget *entry, GCallback system_picker);
void cc_show_path_picker(GtkWidget *entry, GCallback system_picker, const char *initial_folder);
#endif
