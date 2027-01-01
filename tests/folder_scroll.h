/* Included by desktop_jobs.c, using the normal production window. */
static void scroll_edge(struct page *p, gboolean end, const char *leaf)
{
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    GtkWidget *original = gtk_widget_get_first_child(p->content);
    do {
        gtk_adjustment_set_value(vertical, end ? gtk_adjustment_get_upper(vertical) : 0);
        pump(leaf);
        g_assert_true(gtk_widget_get_first_child(p->content) == original);
    } while (p->directory_request || !find_widget(p->content, leaf, TRUE));
    g_assert_null(find_widget(p->content, "Previous", TRUE));
    g_assert_null(find_widget(p->content, "Next", TRUE));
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
    GtkWidget *stable = p->table;
    GtkWidget *first_row = gtk_widget_get_first_child(p->table);
    gtk_check_button_set_active(g_object_get_data(G_OBJECT(first_row), "mark-check"), TRUE);
    scroll_edge(p, TRUE, "item-229");
    g_assert_true(p->table == stable);
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 1);
    scroll_edge(p, FALSE, "child-000");
    first_row = gtk_widget_get_first_child(p->table);
    GtkCheckButton *mark = g_object_get_data(G_OBJECT(first_row), "mark-check");
    g_assert_true(gtk_check_button_get_active(mark));
    gtk_check_button_set_active(mark, FALSE);
    struct page *q = show(d, output, NULL, side_group);
    while (!find_widget(q->content, "item-001", TRUE))
        pump("first planned folder");
    scroll_edge(q, TRUE, "item-229");
    scroll_edge(q, FALSE, "item-000");
    struct page *results = show(d, search, NULL, main_group);
    GtkEditable *entry = g_object_get_data(G_OBJECT(results->header), "query");
    gtk_editable_set_text(entry, "item-");
    g_signal_emit_by_name(entry, "activate");
    await_widget(results, "item-000", TRUE);
    stable = results->table;
    scroll_edge(results, TRUE, "item-229");
    scroll_edge(results, FALSE, "item-000");
    g_assert_true(results->table == stable);
    g_print("Explorer, Files, Find and Virtual output scrolled continuously and preserved marks.\n");
}
