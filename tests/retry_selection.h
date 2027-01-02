static GtkCheckButton *retry_check(GtkWidget *box, const char *path)
{
    if (!g_strcmp0(g_object_get_data(G_OBJECT(box), "pending-path"), path))
        return g_object_get_data(G_OBJECT(box), "pending-select");
    for (GtkWidget *child = gtk_widget_get_first_child(box); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkCheckButton *found = retry_check(child, path);
        if (found)
            return found;
    }
    return NULL;
}

static void check_retry_selection(struct page *tab)
{
    g_assert_null(find_widget(tab->table, "Next page", TRUE));
    g_assert_null(find_widget(tab->table, "First page", TRUE));
    g_assert_null(find_widget(tab->table, "Retry page", TRUE));
    g_assert_true(gtk_widget_has_css_class(tab->scroller, "file-scroll"));
    GtkWidget *retry = g_object_get_data(G_OBJECT(tab->table), "retry-selected");
    g_assert_nonnull(retry);
    g_assert_false(gtk_widget_get_sensitive(retry));
    GtkCheckButton *select = retry_check(tab->table, "refresh-test/arrival");
    g_assert_nonnull(select);
    gtk_check_button_set_active(select, TRUE);
    g_assert_true(gtk_widget_get_sensitive(retry));
    g_assert_true(find_widget(tab->table, "Retry selected (1)", TRUE) == retry);
    gtk_check_button_set_active(select, FALSE);
    g_assert_false(gtk_widget_get_sensitive(retry));
}

static GtkCheckButton *seek_retry(struct page *tab, const char *name, gboolean down)
{
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(tab->scroller));
    GtkCheckButton *item;
    while (!(item = retry_check(tab->table, name))) {
        gtk_adjustment_set_value(y, down ? gtk_adjustment_get_upper(y) : 0);
        pump(name);
    }
    return item;
}

static void check_retry_stream(struct desk *d)
{
    char **s = g_ptr_array_index(d->sources, 0);
    g_autofree char *id = g_strdup(s[uuid]);
    struct page *tab = show(d, scan, id, main_group);
    await_widget(tab, "Retry file", TRUE);
    g_assert_true(gtk_widget_has_css_class(tab->scroller, "file-scroll"));
    g_autofree char *order = NULL;
    g_assert_true(g_file_get_contents("paths", &order, NULL, NULL));
    g_auto(GStrv) names = g_strsplit(order, "\n", -1);
    guint n = g_strv_length(names);
    g_assert_cmpuint(n, >, 192);
    for (guint i = 0; i < 65; ++i)
        gtk_check_button_set_active(seek_retry(tab, names[i], TRUE), TRUE);
    gtk_check_button_set_active(seek_retry(tab, names[n - 1], TRUE), TRUE);
    g_assert_null(retry_check(tab->table, names[0]));
    g_assert_true(gtk_check_button_get_active(seek_retry(tab, names[0], FALSE)));
    g_assert_nonnull(find_widget(tab->table, "Retry selected (66)", TRUE));
    click(tab, "Retry selected (66)");
    settle();
    g_assert_cmpuint(g_ascii_strtoull(lookup(d, id)[pending], NULL, 10), ==, n - 66);
}
