/* browsing_case supplies an offline catalog. Name order puts 230 empty
 * folders before 230 files containing the decimal numbers 0 through 229. */
static void usage_scope_totals(struct page *p)
{
    g_assert_nonnull(find_widget(p->content, "580 logical bytes    =    580 distinct    +    "
                                             "0 repeated    +    0 unverified", FALSE));
    g_assert_nonnull(find_widget(p->content, "230 groups    ·    0 empty files", FALSE));
    g_assert_null(find_widget(p->content, "Next", TRUE));
    g_assert_null(find_widget(p->content, "Previous", TRUE));
}

static GtkScrolledWindow *usage_scroll_window(struct page *p)
{
    GtkWidget *frame;
    while (!(frame = g_object_get_data(G_OBJECT(p->content), "usage-scroll")) ||
           !gtk_widget_get_mapped(frame) || !gtk_widget_get_height(frame))
        pump("Disk Usage scrolling region");
    g_assert_true(GTK_IS_SCROLLED_WINDOW(frame));
    g_assert_true(GTK_IS_LIST_VIEW(gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(frame))));
    return GTK_SCROLLED_WINDOW(frame);
}

static void check_usage_scroll(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *tab = cc_new_tab(d, usage, first[uuid], main_group);
    tab->sort_key = 2;
    tab->usage_depth = 1;
    replace(&tab->selection, "child-000");
    render(tab);
    await_widget(tab, "child-000/", TRUE);
    GtkScrolledWindow *frame = usage_scroll_window(tab);
    GtkListView *list = GTK_LIST_VIEW(gtk_scrolled_window_get_child(frame));
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(frame);
    g_autoptr(GtkWidget) canvas = g_object_ref(g_object_get_data(G_OBJECT(tab->content),
                                                               "usage-canvas"));
    g_assert_true(GTK_IS_DRAWING_AREA(canvas));
    usage_scope_totals(tab);

    /* Each scroll reaches the current end. Lazy loading may enlarge the
     * adjustment in several steps before the last real row is bound. */
    GtkWidget *last = NULL;
    do {
        gtk_adjustment_set_value(vertical, gtk_adjustment_get_upper(vertical));
        pump("Disk Usage last file");
        g_assert_true(g_object_get_data(G_OBJECT(tab->content), "usage-canvas") == canvas);
        last = find_widget(GTK_WIDGET(list), "item-229", TRUE);
    } while (!last || !gtk_widget_get_mapped(last));
    g_assert_cmpfloat(gtk_adjustment_get_value(vertical), >, 0);
    GListModel *rows = G_LIST_MODEL(gtk_list_view_get_model(list));
    g_assert_cmpuint(g_list_model_get_n_items(rows), ==, 460);
    const char *description = gtk_widget_get_tooltip_text(last);
    g_assert_nonnull(description);
    g_assert_nonnull(strstr(description, "3 logical bytes"));
    g_autofree char *share = g_strdup_printf("%.2f%% of parent bytes", 300. / 580.);
    g_assert_nonnull(strstr(description, share));
    g_assert_cmpstr(tab->selection, ==, "child-000");
    usage_scope_totals(tab);

    gtk_adjustment_set_value(vertical, 0);
    await_widget(tab, "child-000/", TRUE);
    g_assert_cmpfloat(gtk_adjustment_get_value(vertical), ==, 0);
    g_assert_true(g_object_get_data(G_OBJECT(tab->content), "usage-canvas") == canvas);
    g_assert_cmpstr(tab->selection, ==, "child-000");
    usage_scope_totals(tab);

    /* Navigate well beyond the initial ranking and restore the selected
     * folder in the scrolled parent instead of returning to the top. */
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_list_view_scroll_to(list, 229, GTK_LIST_SCROLL_NONE, NULL);
#else
    gtk_adjustment_set_value(vertical, (gtk_adjustment_get_upper(vertical) -
                                        gtk_adjustment_get_page_size(vertical)) / 2);
#endif
    GtkWidget *folder = await_widget(tab, "child-229/", TRUE);
    while (!gtk_widget_get_mapped(folder) || !cc_usage_scroll(tab))
        pump("Disk Usage middle folder");
    double position = cc_usage_scroll(tab);
    g_signal_emit_by_name(folder, "clicked");
    await_widget(tab, "0 logical bytes", FALSE);
    g_assert_cmpstr(tab->path, ==, "child-229");
    g_assert_true(cc_usage_key(tab, GDK_KEY_Left, GDK_ALT_MASK));
    await_widget(tab, "580 logical bytes", FALSE);
    frame = usage_scroll_window(tab);
    vertical = gtk_scrolled_window_get_vadjustment(frame);
    while (!cc_usage_scroll(tab) || !find_widget(GTK_WIDGET(frame), "child-229/", TRUE))
        pump("Disk Usage restored scroll");
    g_assert_cmpfloat_with_epsilon(cc_usage_scroll(tab), position,
                                   gtk_adjustment_get_page_size(vertical));
    g_assert_cmpstr(tab->selection, ==, "child-229");
    g_assert_cmpstr(tab->path, ==, "");
    usage_scope_totals(tab);
    close_tab(NULL, tab);
    g_print("Disk Usage scrolled 460 entries, kept the chart and restored a deep folder.\n");
}
