#ifndef CC_ROW_WINDOW_H
#define CC_ROW_WINDOW_H
#include "ui.h"

/* A helper can share a page with other scrolling lists. Its own offset
 * and nearest GtkScrolledWindow define the viewport. The fetch callback
 * submits one page-bound worker request and feeds cc_rows_update. */
typedef void (*cc_fetch_rows)(struct page *p, GtkWidget *list, guint64 offset);
void cc_rows_aux(struct page *p, GtkWidget *parent, GtkWidget *list, guint64 total, guint64 first,
                 guint length, cc_fetch_rows fetch);
void cc_rows_hex(struct page *p, GtkWidget *parent, GtkWidget *list, guint64 size,
                 cc_fetch_rows fetch);
guint64 cc_rows_requested(GtkWidget *list);
void cc_rows_update(GtkWidget *list, GtkWidget *more, guint64 offset, guint count);
void cc_rows_problem(GtkWidget *list, const char *reason);
void cc_rows_start(struct page *p, GtkWidget *list, guint64 total, guint length, response_fn reply);
void cc_rows_merge(struct page *p, GtkWidget *more, guint64 offset, guint count);
gboolean cc_rows_restore(GtkWidget *list, double position);
void cc_rows_finished(GtkWidget *list);
void cc_rows_error(struct page *p, const char *reason);
gboolean cc_row_visible(GtkWidget *row);
guint cc_screen_rows(struct page *p);
#endif
