#ifndef CC_FILE_LEGEND_H
#define CC_FILE_LEGEND_H
#include "ui.h"

void cc_file_legend(GtkWidget *box);
void cc_legend_menu(struct page *p);
GtkWidget *cc_file_status(struct page *p, GtkWidget *line, const char *type, gboolean verified,
                          gboolean empty, gboolean partial);

#endif
