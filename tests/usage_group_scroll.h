/* Expand a source in place. The chart stays at the combined project
 * root, so a reveal must use the location of the selected file. */
static void check_inline_usage_reveal(struct desk *d, const char *source_id)
{
    struct page *tab = cc_new_tab(d, usage, NULL, main_group);
    tab->usage_depth = 3;
    render(tab);
    GtkWidget *primary = await_widget(tab, "Primary/", TRUE);
    g_assert_true(gtk_widget_grab_focus(primary));
    g_assert_true(cc_usage_key(tab, GDK_KEY_space, 0));
    click(tab, "original");
    struct page *inspector = current(d, lower_group);
    g_assert_cmpint(inspector->type, ==, preview);
    g_assert_cmpstr(inspector->path, ==, source_id);
    g_assert_cmpstr(inspector->selection, ==, "original");
    close_tab(NULL, inspector);
    g_assert_cmpstr(cc_usage_source(tab), ==, "");
    g_assert_true(cc_usage_key(tab, GDK_KEY_F3, 0));
    struct page *revealed = current(d, main_group);
    g_assert_cmpint(revealed->type, ==, files);
    g_assert_cmpstr(revealed->id, ==, source_id);
    g_assert_cmpstr(revealed->selection, ==, "original");
    close_tab(NULL, revealed);
    g_assert_cmpstr(cc_usage_source(tab), ==, "");
    close_tab(NULL, tab);
}

static void check_usage_group_scroll(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *tab = cc_new_tab(d, usage, first[uuid], main_group);
    tab->usage_mode = 1;
    render(tab);
    await_widget(tab, "102 files", FALSE);
    g_assert_nonnull(find_widget(tab->content, "No extension", TRUE));
    g_assert_null(find_widget(tab->content, "Next", TRUE));
    guint measured = tab->serial;
    g_assert_true(cc_usage_key(tab, GDK_KEY_t, 0));
    g_assert_true(tab->usage_treemap);
    g_assert_nonnull(find_widget(tab->content, "Rings", TRUE));
    g_assert_true(cc_usage_key(tab, GDK_KEY_r, 0));
    g_assert_false(tab->usage_treemap);
    g_assert_nonnull(find_widget(tab->content, "Treemap", TRUE));
    g_assert_cmpuint(tab->serial, ==, measured);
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
    g_autofree char *request_id = g_strconcat(first[uuid], ":private-100", NULL);
    const guint keys[] = {GDK_KEY_Page_Down, GDK_KEY_Page_Up};
    for (guint i = 0; i < G_N_ELEMENTS(keys); ++i) {
        g_assert_true(cc_usage_key(tab, keys[i], GDK_CONTROL_MASK | GDK_ALT_MASK));
        g_assert_true(current(d, lower_group) == inspector);
        GObject *box = G_OBJECT(inspector->box);
        g_assert_cmpstr(g_object_get_data(box, "location-request"), ==, request_id);
        g_assert_cmpuint(GPOINTER_TO_UINT(g_object_get_data(box, "location-key")), ==, keys[i]);
    }
    g_assert_cmpuint(tab->serial, ==, serial);
    g_assert_cmpstr(tab->selection, ==, "No extension");
    close_tab(NULL, inspector);
    click(tab, "Back to groups");
    await_widget(tab, "No extension", TRUE);
    g_assert_null(g_object_get_data(G_OBJECT(tab->box), "location-id"));
    g_assert_null(g_object_get_data(G_OBJECT(tab->box), "location-path"));
    close_tab(NULL, tab);
    check_inline_usage_reveal(d, first[uuid]);
}
