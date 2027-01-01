#include "ui.h"

/* Watch the trailing marker, including inside nested viewports. Defer the
 * check until GTK has laid out new rows. Detaching a list cancels the
 * observation automatically, even if a different tab reuses its scroller. */
static gboolean near_end(gpointer data)
{
    GtkWidget *marker = data;
    if (!gtk_widget_get_mapped(marker) || !gtk_widget_get_root(marker)) {
        g_object_set_data(G_OBJECT(marker), "checking", NULL);
        return G_SOURCE_REMOVE;
    }
    if (gtk_widget_get_height(marker) <= 0)
        return G_SOURCE_CONTINUE;
    /* Only the nearest viewport controls when this list needs data.
     * A surrounding scroller can still be translating the entire panel. */
    gboolean checked = FALSE;
    for (GtkWidget *w = gtk_widget_get_parent(marker); w; w = gtk_widget_get_parent(w)) {
        if (g_object_get_data(G_OBJECT(w), "pending-read"))
            return G_SOURCE_CONTINUE;
        if (checked || !GTK_IS_SCROLLED_WINDOW(w))
            continue;
        checked = TRUE;
        GtkScrolledWindow *frame = GTK_SCROLLED_WINDOW(w);
        GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(frame);
        GtkWidget *child = gtk_scrolled_window_get_child(frame);
        GtkWidget *box = GTK_IS_VIEWPORT(child) ? gtk_viewport_get_child(GTK_VIEWPORT(child)) : NULL;
        graphene_rect_t area;
        double top = box ? gtk_adjustment_get_value(y) : 0;
        if (!gtk_widget_compute_bounds(marker, box ? box : w, &area) ||
            area.origin.y > top + gtk_adjustment_get_page_size(y) + 140 ||
            area.origin.y + area.size.height < top - 140) {
            /* A nested viewport can apply the new translation a frame
             * after signalling the adjustment. Check again after layout. */
            int left = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(marker), "checking")) - 1;
            g_object_set_data(G_OBJECT(marker), "checking", GINT_TO_POINTER(left));
            return left > 0;
        }
    }
    g_object_set_data(G_OBJECT(marker), "checking", NULL);
    GtkWidget *owner = gtk_widget_get_parent(marker);
    if (owner && gtk_widget_is_sensitive(marker)) {
        g_object_ref(marker);
        gtk_widget_set_sensitive(marker, FALSE);
        g_signal_emit_by_name(marker, "clicked");
        if (gtk_widget_get_parent(marker) == owner)
            gtk_box_remove(GTK_BOX(owner), marker);
        g_object_unref(marker);
    }
    return G_SOURCE_REMOVE;
}

static void schedule_check(GtkWidget *marker)
{
    if (!gtk_widget_get_mapped(marker))
        return;
    if (!g_object_get_data(G_OBJECT(marker), "checking"))
        g_timeout_add_full(G_PRIORITY_DEFAULT, 24, near_end, g_object_ref(marker), g_object_unref);
    g_object_set_data(G_OBJECT(marker), "checking", GINT_TO_POINTER(3));
}

static void sensitivity_changed(GtkWidget *marker, GtkStateFlags previous, gpointer data)
{
    (void)previous;
    (void)data;
    if (gtk_widget_is_sensitive(marker))
        schedule_check(marker);
}

static void observe(GtkWidget *marker, gpointer unused)
{
    (void)unused;
    if (!g_object_get_data(G_OBJECT(marker), "watching")) {
        g_object_set_data(G_OBJECT(marker), "watching", GINT_TO_POINTER(1));
        for (GtkWidget *w = gtk_widget_get_parent(marker); w; w = gtk_widget_get_parent(w)) {
            if (!GTK_IS_SCROLLED_WINDOW(w))
                continue;
            GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(w));
            g_signal_connect_object(y, "value-changed", G_CALLBACK(schedule_check), marker,
                                    G_CONNECT_SWAPPED);
            g_signal_connect_object(y, "changed", G_CALLBACK(schedule_check), marker,
                                    G_CONNECT_SWAPPED);
            break;
        }
    }
    schedule_check(marker);
}

void cc_scroll_more(GtkWidget *box, GCallback next, gpointer data)
{
    GtkWidget *marker = gtk_button_new_with_label("Loading…");
    gtk_widget_add_css_class(marker, "small");
    gtk_widget_set_can_target(marker, FALSE);
    gtk_widget_set_focusable(marker, FALSE);
    g_signal_connect(marker, "clicked", next, data);
    g_signal_connect(marker, "state-flags-changed", G_CALLBACK(sensitivity_changed), NULL);
    g_signal_connect(marker, "map", G_CALLBACK(observe), NULL);
    gtk_box_append(GTK_BOX(box), marker);
}
