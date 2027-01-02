#include "ui.h"

/* A second native viewport holds the headings. Only the body owns a
 * scrollbar. Share width requests, not adjustments: each viewport sets its
 * own page size during allocation, possibly in consecutive frames. */
static void align_strip(GtkAdjustment *body, GtkScrolledWindow *strip)
{
    GtkAdjustment *head = gtk_scrolled_window_get_hadjustment(strip);
    gtk_adjustment_set_value(head, gtk_adjustment_get_value(body));
}

static void align_body(GtkAdjustment *head, GtkAdjustment *body)
{
    gtk_adjustment_set_value(body, gtk_adjustment_get_value(head));
}

static void head_extent(GtkAdjustment *head, GtkAdjustment *body)
{
    gtk_adjustment_set_value(head, gtk_adjustment_get_value(body));
}

static void strip_extent(GtkAdjustment *body, GtkScrolledWindow *strip)
{
    GtkWidget *frame = g_object_get_data(G_OBJECT(strip), "body");
    int width = gtk_widget_get_width(frame);
    int visible = (int)gtk_adjustment_get_page_size(body);
    if (visible && width >= visible)
        gtk_widget_set_margin_end(GTK_WIDGET(strip), width - visible);
    align_strip(body, strip);
}

void cc_column_strip(GtkWidget *frame, GtkWidget *heading, int inset)
{
    GtkBox *parent = GTK_BOX(gtk_widget_get_parent(frame));
    GtkWidget *old = g_object_steal_data(G_OBJECT(frame), "column-strip");
    if (old)
        gtk_box_remove(parent, old);
    if (!heading)
        return;

    GtkWidget *strip = cc_scrolled_window_new();
    GtkScrolledWindow *window = GTK_SCROLLED_WINDOW(strip);
    gtk_scrolled_window_set_policy(window, GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_height(window, TRUE);
    GtkWidget *holder = column(NULL, 0);
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(frame));
    /* The body padding can change after creation, e.g. in Compact mode
     * or at high zoom. Use the same horizontal CSS on its header. */
    if (inset && GTK_IS_VIEWPORT(viewport) &&
        gtk_widget_has_css_class(gtk_viewport_get_child(GTK_VIEWPORT(viewport)), "pad")) {
        gtk_widget_add_css_class(holder, "pad");
    } else {
        gtk_widget_set_margin_start(heading, inset);
        gtk_widget_set_margin_end(heading, inset);
    }
    gtk_box_append(GTK_BOX(holder), heading);
    gtk_widget_add_css_class(strip, "column-strip");
    gtk_scrolled_window_set_child(window, holder);
    if (GTK_IS_VIEWPORT(viewport)) {
        g_autoptr(GtkSizeGroup) widths = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
        gtk_size_group_add_widget(widths, holder);
        gtk_size_group_add_widget(widths, gtk_viewport_get_child(GTK_VIEWPORT(viewport)));
    }
    gtk_box_insert_child_after(parent, strip, gtk_widget_get_prev_sibling(frame));
    g_object_set_data(G_OBJECT(frame), "column-strip", strip);
    g_object_set_data(G_OBJECT(strip), "body", frame);
    GtkAdjustment *body = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(frame));
    GtkAdjustment *head = gtk_scrolled_window_get_hadjustment(window);
    g_signal_connect_object(body, "changed", G_CALLBACK(strip_extent), strip, 0);
    g_signal_connect_object(body, "value-changed", G_CALLBACK(align_strip), strip, 0);
    g_signal_connect_object(head, "changed", G_CALLBACK(head_extent), body, 0);
    /* Focus navigation and horizontal touchpad motion on a heading
     * must pan the corresponding rows too. */
    g_signal_connect_object(head, "value-changed", G_CALLBACK(align_body), body, 0);
    strip_extent(body, window);
}

/* Split a small multi-column grid into a pinned header and a bounded
 * scrolling body. Each column has one sizing group across both grids.
 * Multi-column warnings keep their original span. */
void cc_grid_strip(GtkWidget *frame, GtkWidget *grid, guint columns)
{
    GtkWidget *head = gtk_grid_new();
    GtkGrid *table = GTK_GRID(grid);
    gtk_grid_set_column_spacing(GTK_GRID(head), gtk_grid_get_column_spacing(table));
    for (guint i = 0; i < columns; ++i) {
        GtkWidget *title = gtk_grid_get_child_at(table, i, 0);
        if (!title)
            continue;
        g_autoptr(GtkSizeGroup) width = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
        gboolean expand = gtk_widget_compute_expand(title, GTK_ORIENTATION_HORIZONTAL);
        for (GtkWidget *w = gtk_widget_get_first_child(grid); w; w = gtk_widget_get_next_sibling(w)) {
            int col, span;
            gtk_grid_query_child(table, w, &col, NULL, &span, NULL);
            if (col == (int)i && span == 1) {
                gtk_size_group_add_widget(width, w);
                gtk_widget_set_hexpand(w, expand);
            }
        }
        g_object_ref(title);
        gtk_grid_remove(table, title);
        gtk_grid_attach(GTK_GRID(head), title, i, 0, 1, 1);
        g_object_unref(title);
    }
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(frame), 360);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(frame), TRUE);
    cc_column_strip(frame, head, 0);
}
