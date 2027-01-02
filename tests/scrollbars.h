/* Mapped controls in the actual workbench inherit its current GTK theme.
 * Exercise both orientations and the policy change when content fits. */
static void check_scroll_frame(GtkWidget *frame, int width, gboolean always, gboolean overflow)
{
    GtkScrolledWindow *window = GTK_SCROLLED_WINDOW(frame);
    GtkPolicyType x, y;
    gtk_scrolled_window_get_policy(window, &x, &y);
    g_assert_cmpint(x, ==, GTK_POLICY_AUTOMATIC);
    g_assert_cmpint(y, ==, always ? GTK_POLICY_ALWAYS : GTK_POLICY_AUTOMATIC);
    g_assert_false(gtk_scrolled_window_get_kinetic_scrolling(window));
    g_assert_false(gtk_scrolled_window_get_overlay_scrolling(window));
    GtkWidget *vertical = gtk_scrolled_window_get_vscrollbar(window);
    GtkWidget *horizontal = gtk_scrolled_window_get_hscrollbar(window);
    /* A CSS resize can reach the two tracks in consecutive frames. Wait
     * only while GTK is still allocating the advertised dimensions. */
    gint64 until = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < until &&
           (gtk_widget_get_mapped(vertical) != (always || overflow) ||
            gtk_widget_get_mapped(horizontal) != overflow ||
            ((always || overflow) && gtk_widget_get_width(vertical) != width) ||
            (overflow && gtk_widget_get_height(horizontal) != width)))
        pump("scrollbar allocation");
    g_assert_cmpint(gtk_widget_get_mapped(vertical), ==, always || overflow);
    g_assert_cmpint(gtk_widget_get_mapped(horizontal), ==, overflow);
    if (always || overflow)
        g_assert_cmpint(gtk_widget_get_width(vertical), ==, width);
    if (overflow)
        g_assert_cmpint(gtk_widget_get_height(horizontal), ==, width);
}

static void check_scrollbar_values(const struct desk *d, guint file_width, guint ui_width,
                                   gboolean file_always, gboolean ui_always)
{
    g_assert_cmpuint(d->file_scroll_width, ==, file_width);
    g_assert_cmpuint(d->ui_scroll_width, ==, ui_width);
    g_assert_cmpint(d->file_scroll_always, ==, file_always);
    g_assert_cmpint(d->ui_scroll_always, ==, ui_always);
}

/* A selector such as .top also matches the toolkit's top edge.
 * Snapshot real pixels, since checking for an undershoot rule alone
 * would miss another selector painting a rectangle over the first row. */
static void solid_list(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
    (void)area;
    (void)w;
    (void)h;
    (void)data;
    cairo_set_source_rgb(cr, 0.1, 0.8, 0.4);
    cairo_paint(cr);
}

static void check_edge_pixels(GtkWidget *frame)
{
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    g_autoptr(GdkPaintable) view = gtk_widget_paintable_new(frame);
    double positions[] = {200., -50., gtk_adjustment_get_upper(y) + 10., 0.};
    for (guint i = 0; i < G_N_ELEMENTS(positions); ++i) {
        gtk_adjustment_set_value(y, positions[i]);
        first_paint(frame);
        int height = (int)gtk_adjustment_get_page_size(y);
        int width = gtk_widget_get_width(frame);
        g_assert_cmpint(height, >, 80);
        GtkSnapshot *snapshot = gtk_snapshot_new();
        gdk_paintable_snapshot(view, GDK_SNAPSHOT(snapshot), width, gtk_widget_get_height(frame));
        g_autoptr(GskRenderNode) node = gtk_snapshot_free_to_node(snapshot);
        g_assert_nonnull(node);
        cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, height);
        cairo_t *cr = cairo_create(surface);
        cairo_translate(cr, -width / 2, 0);
        gsk_render_node_draw(node, cr);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        const guint32 *pixels = (const guint32 *)cairo_image_surface_get_data(surface);
        g_assert_cmpuint((pixels[height / 2] >> 8) & 255, >, 190);
        for (int j = 1; j < height - 1; ++j)
            g_assert_cmphex(pixels[j], ==, pixels[height / 2]);
        cairo_surface_destroy(surface);
    }
}

static void check_scrollbar_appearance(struct desk *d)
{
    check_scrollbar_values(d, 16, 12, FALSE, FALSE);
    GtkWidget *probe = row(d->body, 6);
    gtk_widget_set_size_request(probe, -1, 120);
    GtkWidget *list = stretch(put(probe, cc_file_scroll(cc_scrolled_window_new()), NULL));
    GtkWidget *panel = stretch(put(probe, cc_scrolled_window_new(), NULL));
    GtkWidget *a = gtk_drawing_area_new(), *b = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(a), solid_list, NULL, NULL);
    gtk_widget_set_size_request(a, 4096, 4096);
    gtk_widget_set_size_request(b, 4096, 4096);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(list), a);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(panel), b);
    g_assert_true(gtk_widget_has_css_class(list, "file-scroll"));
    g_assert_false(gtk_widget_has_css_class(d->tree_scroll, "file-scroll"));
    first_paint(probe);
    check_scroll_frame(list, 16, FALSE, TRUE);
    check_scroll_frame(panel, 12, FALSE, TRUE);

    check_edge_pixels(list);
    cc_open_appearance(d, "file-scroll-width");
    GObject *form = G_OBJECT(current(d, d->active)->box);
    GtkSpinButton *file_width = g_object_get_data(form, "file-scroll-width");
    GtkSpinButton *ui_width = g_object_get_data(form, "ui-scroll-width");
    GtkCheckButton *file_always = g_object_get_data(form, "file-scroll-always");
    GtkCheckButton *ui_always = g_object_get_data(form, "ui-scroll-always");
    gtk_spin_button_set_value(file_width, 36);
    gtk_spin_button_set_value(ui_width, 8);
    gtk_check_button_set_active(file_always, TRUE);
    first_paint(probe);
    check_scrollbar_values(d, 36, 8, TRUE, FALSE);
    check_scroll_frame(list, 36, TRUE, TRUE);
    check_scroll_frame(panel, 8, FALSE, TRUE);
    g_autoptr(GKeyFile) session = capture_layout(d, TRUE);
    g_assert_cmpint(g_key_file_get_integer(session, "ui", "file-scroll-width", NULL), ==, 16);
    g_assert_cmpint(g_key_file_get_integer(session, "ui", "ui-scroll-width", NULL), ==, 12);
    g_assert_false(g_key_file_get_boolean(session, "ui", "file-scroll-always", NULL));

    gtk_widget_set_size_request(a, 1, 1);
    gtk_widget_set_size_request(b, 1, 1);
    first_paint(probe);
    check_scroll_frame(list, 36, TRUE, FALSE);
    check_scroll_frame(panel, 8, FALSE, FALSE);
    gtk_widget_set_visible(panel, FALSE);
    gtk_check_button_set_active(file_always, FALSE);
    gtk_check_button_set_active(ui_always, TRUE);
    gtk_widget_set_visible(panel, TRUE);
    first_paint(probe);
    check_scroll_frame(list, 36, FALSE, FALSE);
    check_scroll_frame(panel, 8, TRUE, FALSE);
    g_assert_true(cc_appearance_escape(d));
    first_paint(probe);
    check_scrollbar_values(d, 16, 12, FALSE, FALSE);
    check_scroll_frame(panel, 12, FALSE, FALSE);
    gtk_widget_set_size_request(a, 4096, 4096);
    gtk_widget_set_size_request(b, 4096, 4096);
    first_paint(probe);
    check_scroll_frame(list, 16, FALSE, TRUE);
    check_scroll_frame(panel, 12, FALSE, TRUE);
    gtk_box_remove(GTK_BOX(d->body), probe);
}
