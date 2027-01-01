static void check_retry_selection(struct page *tab)
{
    g_assert_null(find_widget(tab->table, "Next page", TRUE));
    g_assert_null(find_widget(tab->table, "First page", TRUE));
    g_assert_null(find_widget(tab->table, "Retry page", TRUE));
    GtkWidget *retry = g_object_get_data(G_OBJECT(tab->table), "retry-selected");
    g_assert_nonnull(retry);
    g_assert_false(gtk_widget_get_sensitive(retry));
    GtkCheckButton *select = NULL;
    for (GtkWidget *line = gtk_widget_get_first_child(tab->table); line;
         line = gtk_widget_get_next_sibling(line)) {
        const char *path = g_object_get_data(G_OBJECT(line), "pending-path");
        if (!g_strcmp0(path, "refresh-test/arrival")) {
            select = g_object_get_data(G_OBJECT(line), "pending-select");
            break;
        }
    }
    g_assert_nonnull(select);
    gtk_check_button_set_active(select, TRUE);
    g_assert_true(gtk_widget_get_sensitive(retry));
    g_assert_true(find_widget(tab->table, "Retry selected (1/64)", TRUE) == retry);
    gtk_check_button_set_active(select, FALSE);
    g_assert_false(gtk_widget_get_sensitive(retry));
}
