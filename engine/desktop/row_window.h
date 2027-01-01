#ifndef CC_ROW_WINDOW_H
#define CC_ROW_WINDOW_H
#include "ui.h"

void cc_rows_start(struct page *p, GtkWidget *list, guint64 total, guint length, response_fn reply);
void cc_rows_merge(struct page *p, GtkWidget *more, guint64 offset, guint count);
gboolean cc_rows_restore(GtkWidget *list, double position);
void cc_rows_finished(GtkWidget *list);
void cc_rows_error(struct page *p, const char *reason);
gboolean cc_row_visible(GtkWidget *row);
guint cc_screen_rows(struct page *p);
#endif
