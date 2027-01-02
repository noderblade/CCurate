#ifndef CC_CONTEXT_H
#define CC_CONTEXT_H

#include "ui.h"

/* Menus and the command palette invoke the same live controls. */
gboolean cc_activate_tab(struct page *p);
void cc_row_context(GtkWidget *line, struct page *p);
void cc_focus_listing_item(struct page *p, GtkWidget *line);
gboolean cc_listing_folder(struct page *p);
gboolean cc_listing_command(struct page *p, const char *name);
GtkMenuButton *cc_output_selection(struct page *p);

#endif
