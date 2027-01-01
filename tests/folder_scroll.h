/* Included by desktop_jobs.c, using the normal production window. */
static void scroll_batch(struct page *p, double dy, guint offset, const char *leaf)
{
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    GtkEventController *wheel = g_object_get_data(G_OBJECT(p->scroller), "folder-wheel");
    g_assert_nonnull(wheel);
    gtk_adjustment_set_value(vertical, dy < 0 ? 0 : gtk_adjustment_get_upper(vertical));
    gboolean handled = FALSE;
    g_signal_emit_by_name(wheel, "scroll", 0.0, dy, &handled);
    g_assert_true(handled);
    while (p->offset != offset || !find_widget(p->content, leaf, TRUE))
        pump("scroll across a catalog batch");
    while (p->directory_request || !gtk_widget_get_mapped(p->content))
        pump("folder request and mapping");
    if (dy < 0) {
        while (gtk_adjustment_get_value(vertical) < 1)
            pump("previous folder batch anchored at the bottom");
    }
}

static void check_folder_scroll(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    GtkWidget *source = gtk_widget_get_first_child(d->tree);
    while (source && g_strcmp0(first[uuid], g_object_get_data(G_OBJECT(source), "source-id")))
        source = gtk_widget_get_next_sibling(source);
    g_assert_nonnull(source);
    gtk_expander_set_expanded(GTK_EXPANDER(source), TRUE);
    GtkWidget *details = gtk_expander_get_child(GTK_EXPANDER(source));
    GtkWidget *branch = gtk_widget_get_first_child(details);
    while (branch && !g_object_get_data(G_OBJECT(branch), "folder-branch"))
        branch = gtk_widget_get_next_sibling(branch);
    g_assert_nonnull(branch);
    gtk_expander_set_expanded(GTK_EXPANDER(branch), TRUE);
    GtkAdjustment *vertical =
        gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(d->tree_scroll));
    while (!find_widget(branch, "child-229", TRUE)) {
        GtkWidget *marker = find_widget(branch, "More folders", FALSE);
        if (marker && gtk_widget_get_height(marker)) {
            graphene_rect_t area;
            if (gtk_widget_compute_bounds(marker, d->tree, &area))
                gtk_adjustment_set_value(vertical, area.origin.y - 120);
        }
        pump("Explorer continuation");
    }
    g_assert_nonnull(find_widget(branch, "child-000", TRUE));
    g_assert_null(find_widget(branch, "Next folders", TRUE));
    gtk_expander_set_expanded(GTK_EXPANDER(branch), FALSE);
    struct page *p = show(d, files, first[uuid], main_group);
    while (!p->table || !gtk_widget_get_mapped(p->table))
        pump("initial folder");
    scroll_batch(p, 1, 100, "child-100");
    scroll_batch(p, 1, 200, "child-229");
    scroll_batch(p, -1, 100, "child-199");
    scroll_batch(p, -1, 0, "child-000");
    struct page *q = show(d, output, NULL, side_group);
    while (!find_widget(q->content, "item-001", TRUE))
        pump("first planned folder");
    scroll_batch(q, 1, 100, "item-100");
    scroll_batch(q, 1, 200, "item-229");
    scroll_batch(q, -1, 100, "item-199");
    g_print("Explorer, Files and Virtual output crossed multiple batches by scrolling.\n");
}
