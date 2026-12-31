#ifndef CC_FOLDER_PICKER_H
#define CC_FOLDER_PICKER_H

#include "ui.h"

void cc_browse_folder(GtkWidget *entry);
void cc_show_picker(GtkWidget *entry, GCallback system_picker);
#endif
