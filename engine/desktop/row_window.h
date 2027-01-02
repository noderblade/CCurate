#ifndef CC_ROW_WINDOW_H
#define CC_ROW_WINDOW_H
#include "ui.h"

/* A helper can share a page with other scrolling lists. Its own offset
 * and nearest GtkScrolledWindow define the viewport. The fetch callback
 * submits one page-bound worker request and feeds cc_rows_update. */
typedef void (*cc_fetch_rows)(struct page *p, GtkWidget *list, guint64 offset);
void cc_rows_aux(struct page *p, GtkWidget *parent, GtkWidget *list, guint64 total, guint64 first,
                 guint length, cc_fetch_rows fetch);
/* Unknown totals use a one-row lookahead. Rows behind the current window
 * can be reconstructed by calling fetch with an earlier offset. */
void cc_rows_stream(struct page *p, GtkWidget *parent, GtkWidget *list, guint length,
                    gboolean more, cc_fetch_rows fetch);
void cc_rows_extend(GtkWidget *list, GtkWidget *more, guint64 offset, guint count,
                    gboolean has_next);
/* During a worker reply, identify the originating list even on a seek to
 * row zero. cc_rows_present mounts or updates one box of record widgets. */
GtkWidget *cc_rows_fetched(struct page *p);
void cc_rows_present(struct page *p, GtkWidget *parent, GtkWidget *batch, guint64 total,
                     cc_fetch_rows fetch);
#ifdef G_OS_UNIX
/* Sequential evidence files use one byte position per visited batch.
 * Reads always start at a known boundary in the original result file. */
gboolean cc_rows_seek(GtkWidget *list, FILE *in, guint64 first, guint batch, off_t start);
gboolean cc_rows_record(struct page *p, GtkWidget *parent, GtkWidget *list, GtkWidget *rows,
                        FILE *in, guint64 first, guint count, gboolean more, cc_fetch_rows fetch);
#endif
void cc_rows_hex(struct page *p, GtkWidget *parent, GtkWidget *list, guint64 size,
                 cc_fetch_rows fetch);
guint64 cc_rows_requested(GtkWidget *list);
void cc_rows_span(GtkWidget *list, guint64 *first, guint64 *end);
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
