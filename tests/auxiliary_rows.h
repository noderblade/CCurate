#include "../engine/desktop/row_window.h"

/* Exercise changing record heights and backwards reads on a real mapped
 * viewport. Only the visited prefix is known for a sequential report. */
enum { auxiliary_batch = 32, auxiliary_count = 733 };

static GtkWidget *auxiliary_records(guint start, guint count)
{
    GtkWidget *batch = column(NULL, 4);
    for (guint i = start; i < start + count; ++i) {
        GtkWidget *item = column(batch, 1);
        g_object_set_data(G_OBJECT(item), "position", GUINT_TO_POINTER(i + 1));
        caption(item, "mono", "Report item %u", i);
        if (i % 3)
            caption(item, "sub", "Additional evidence");
    }
    return batch;
}

static void auxiliary_fetch(struct page *p, GtkWidget *list, guint64 first)
{
    (void)p;
    g_assert_cmpuint(first, <, auxiliary_count);
    guint n = MIN(auxiliary_batch, auxiliary_count - first);
    GtkWidget *more = auxiliary_records(first, n);
    if (g_object_get_data(G_OBJECT(list), "unknown"))
        cc_rows_extend(list, more, first, n, first + n < auxiliary_count);
    else
        cc_rows_update(list, more, first, n);
}

static void check_auxiliary_range(GtkWidget *list, GtkAdjustment *y, guint wanted)
{
    for (;;) {
        gtk_adjustment_set_value(y, wanted ? gtk_adjustment_get_upper(y) : 0);
        first_paint(list);
        guint count = 0, last = 0;
        gboolean found = FALSE;
        for (GtkWidget *row_widget = gtk_widget_get_first_child(list); row_widget;
             row_widget = gtk_widget_get_next_sibling(row_widget)) {
            guint pos = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(row_widget), "position"));
            if (count++)
                g_assert_cmpuint(pos, ==, last + 1);
            if (pos == wanted + 1 && cc_row_visible(row_widget))
                found = TRUE;
            last = pos;
        }
        g_assert_cmpuint(count, <=, 3 * auxiliary_batch);
        if (found)
            return;
        pump("bounded auxiliary report");
    }
}

static void test_auxiliary_rows(struct desk *d)
{
    struct page *p = current(d, d->active);
    for (guint stream = 0; stream < 2; ++stream) {
        GtkWidget *holder = column(NULL, 0);
        GtkWidget *frame = scroll(d->body, holder);
        gtk_widget_set_vexpand(frame, FALSE);
        gtk_widget_set_size_request(frame, -1, 200);
        GtkWidget *list = auxiliary_records(0, auxiliary_batch);
        if (stream) {
            g_object_set_data(G_OBJECT(list), "unknown", GINT_TO_POINTER(1));
            cc_rows_stream(p, holder, list, auxiliary_batch, TRUE, auxiliary_fetch);
        } else {
            cc_rows_aux(p, holder, list, auxiliary_count, 0, auxiliary_batch, auxiliary_fetch);
        }
        first_paint(list);
        GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
        check_auxiliary_range(list, y, auxiliary_count - 1);
        check_auxiliary_range(list, y, 0);
        check_auxiliary_range(list, y, auxiliary_count - 1);
        gtk_box_remove(GTK_BOX(d->body), frame);
    }
}
