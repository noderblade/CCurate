#include "ui.h"

/* Only the portable reader uses a growing GtkListView model. Observe
 * the final bound row directly. Unbinding it cancels pending work. */
struct tail {
    cc_tail_action next;
    gpointer data;
    guint attempts;
    gboolean observed;
};
static gboolean near_end(gpointer data)
{
    GtkWidget *marker = data;
    struct tail *watch = g_object_get_data(G_OBJECT(marker), "tail");
    if (!gtk_widget_get_mapped(marker) || !gtk_widget_get_root(marker)) {
        watch->attempts = 0;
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
            return --watch->attempts > 0;
        }
    }
    watch->attempts = 0;
    if (checked && gtk_widget_is_sensitive(marker)) {
        cc_tail_action next = watch->next;
        watch->next = NULL;
        next(marker, watch->data);
    }
    return G_SOURCE_REMOVE;
}

static void schedule_check(GtkWidget *marker)
{
    struct tail *watch = g_object_get_data(G_OBJECT(marker), "tail");
    if (!watch->next || !gtk_widget_get_mapped(marker))
        return;
    if (!watch->attempts)
        g_timeout_add_full(G_PRIORITY_DEFAULT, 24, near_end, g_object_ref(marker), g_object_unref);
    watch->attempts = 3;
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
    struct tail *watch = g_object_get_data(G_OBJECT(marker), "tail");
    if (!watch->observed) {
        watch->observed = TRUE;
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

void cc_watch_tail(GtkWidget *marker, cc_tail_action next, gpointer data)
{
    struct tail *watch = g_new0(struct tail, 1);
    watch->next = next;
    watch->data = data;
    g_object_set_data_full(G_OBJECT(marker), "tail", watch, g_free);
    g_signal_connect(marker, "state-flags-changed", G_CALLBACK(sensitivity_changed), NULL);
    g_signal_connect(marker, "map", G_CALLBACK(observe), NULL);
    if (gtk_widget_get_mapped(marker))
        observe(marker, NULL);
}
