static void check_font_scroll(GtkListBox *list, guint count)
{
    GtkScrolledWindow *frame = g_object_get_data(G_OBJECT(list), "frame");
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(frame);
    g_assert_null(g_object_get_data(G_OBJECT(list), "next"));
    g_assert_null(g_object_get_data(G_OBJECT(list), "prev"));
    GtkListBoxRow *first = gtk_list_box_get_row_at_index(list, 0);
    g_assert_nonnull(first);
    g_assert_nonnull(gtk_list_box_get_row_at_index(list, 23));
    g_assert_null(gtk_list_box_get_row_at_index(list, 24));
    GtkListBoxRow *selected = gtk_list_box_get_selected_row(list);
    while (!gtk_list_box_get_row_at_index(list, count - 1)) {
        gtk_adjustment_set_value(vertical, gtk_adjustment_get_upper(vertical));
        pump("scrolling installed fonts");
    }
    g_assert_true(gtk_list_box_get_row_at_index(list, 0) == first);
    g_assert_true(gtk_list_box_get_selected_row(list) == selected);
    gtk_adjustment_set_value(vertical, 0);
    g_assert_null(gtk_list_box_get_row_at_index(list, count));
}
