static void check_usage_group_scroll(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *tab = cc_new_tab(d, usage, first[uuid], main_group);
    tab->usage_mode = 1;
    render(tab);
    await_widget(tab, "102 files", FALSE);
    g_assert_nonnull(find_widget(tab->content, "No extension", TRUE));
    g_assert_null(find_widget(tab->content, "Next", TRUE));
    click(tab, "No extension");
    GtkWidget *file = await_widget(tab, "original", TRUE);
    GtkWidget *list = gtk_widget_get_ancestor(file, GTK_TYPE_LIST_VIEW);
    g_assert_nonnull(list);
    GListModel *items = G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(list)));
    g_assert_cmpuint(g_list_model_get_n_items(items), ==, 102);
    g_autoptr(GObject) held = g_list_model_get_item(items, 101);
    g_autoptr(GObject) again = g_list_model_get_item(items, 101);
    g_assert_true(held == again);
    GtkWidget *frame = gtk_widget_get_ancestor(list, GTK_TYPE_SCROLLED_WINDOW);
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    guint serial = tab->serial;
    do {
        gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
        pump("group member scrolling");
    } while (!gtk_adjustment_get_value(y) || !find_widget(list, "private-100", TRUE));
    g_assert_cmpuint(tab->serial, ==, serial);
    g_assert_null(find_widget(tab->content, "Next", TRUE));
    click(tab, "private-100");
    struct page *inspector = current(d, lower_group);
    g_assert_cmpstr(inspector->selection, ==, "private-100");
    close_tab(NULL, inspector);
    click(tab, "Back to groups");
    await_widget(tab, "No extension", TRUE);
    close_tab(NULL, tab);
}
