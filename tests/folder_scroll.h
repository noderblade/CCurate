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

    /* Open an actual child beyond the first batch. History must restore
     * the parent offset after GTK allocates the list's virtual gaps. */
    GtkAdjustment *files_y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    first_paint(p->table);
    gtk_adjustment_set_value(files_y, (gtk_adjustment_get_upper(files_y) -
                                       gtk_adjustment_get_page_size(files_y)) / 2);
    GtkWidget *folder = await_widget(p, "child-229", TRUE);
    first_paint(p->table);
    click(p, "child-229");
    gtk_widget_grab_focus(folder);
    first_paint(p->table);
    double position = gtk_adjustment_get_value(files_y);
    g_assert_cmpfloat(position, >, 0);
    g_assert_true(browser_key(p, GDK_KEY_Return, 0));
    await_widget(p, "This folder is empty.", FALSE);
    g_assert_cmpstr(p->path, ==, "child-229");
    g_assert_cmpuint(*(guint64 *)g_object_get_data(G_OBJECT(p->box), "result-count"), ==, 0);
    history(p, FALSE);
    await_widget(p, "child-229", TRUE);
    for (guint frame = 0; frame < 5; frame++)
        first_paint(p->table);
    g_assert_cmpstr(p->path, ==, "");
    g_assert_cmpuint(*(guint64 *)g_object_get_data(G_OBJECT(p->box), "result-count"), ==, 460);
    g_assert_cmpstr(p->selection, ==, "child-229");
    g_assert_cmpfloat_with_epsilon(gtk_adjustment_get_value(files_y), position, 1.);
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

/* A visible last row matters even when the query returned the right name.
 * At hundreds of millions of pixels, rounding in GTK's transforms can put
 * an already loaded last row entirely below the bottom of the viewport. */
static void check_large_folder(struct desk *d, guint rows, guint percent)
{
    zoom(d, percent - d->scale);
    char **src = g_ptr_array_index(d->sources, 0);
    struct page *p = show(d, files, src[uuid], main_group);
    while (!p->table || !gtk_widget_get_mapped(p->table))
        pump("large folder listing");
    GtkWidget *stable = p->table;
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    while (gtk_adjustment_get_upper(y) < 7000000)
        pump("large folder extent");
    GtkWidget *first = gtk_widget_get_first_child(stable);
    gtk_check_button_set_active(g_object_get_data(G_OBJECT(first), "mark-check"), TRUE);
    guint boundary = rows / (2 * CC_VISIBLE_ROWS) * CC_VISIBLE_ROWS;
    const double points[] = {1., .5, .008, (double)boundary / (rows - 1), .008, 1., 0.};
    for (guint i = 0; i < G_N_ELEMENTS(points); ++i) {
        guint index = (guint)round(points[i] * (rows - 1));
        g_autofree char *path = g_strdup_printf("DSC_%09u.ARW", index);
        double range = gtk_adjustment_get_upper(y) - gtk_adjustment_get_page_size(y);
        gtk_adjustment_set_value(y, range * points[i]);
        await_widget(p, path, TRUE);
        if (i == 3) {
            /* Drag away again before the previous rows finish loading. */
            while (!p->directory_request)
                pump("adjacent range request");
            continue;
        }
        first_paint(stable);
        first_paint(stable);
        settle();
        first_paint(stable);
        g_assert_true(p->table == stable);
        g_assert_cmpuint(g_hash_table_size(p->marks), ==, 1);
        guint count = 0;
        for (GtkWidget *row_widget = gtk_widget_get_first_child(stable); row_widget;
             row_widget = gtk_widget_get_next_sibling(row_widget))
            ++count;
        g_assert_cmpuint(count, <=, 3 * CC_VISIBLE_ROWS);
        GtkWidget *target = find_widget(stable, path, TRUE);
        g_assert_nonnull(target);
        graphene_rect_t area;
        g_assert_true(gtk_widget_compute_bounds(target, p->scroller, &area));
        g_assert_cmpfloat(area.origin.y, >=, -1.);
        g_assert_cmpfloat(area.origin.y + area.size.height, <=,
                          gtk_widget_get_height(p->scroller) + 1.);
    }
    first = gtk_widget_get_first_child(stable);
    g_assert_true(gtk_check_button_get_active(g_object_get_data(G_OBJECT(first), "mark-check")));
    g_print("Full-range scrolling and marks passed for %u entries at %u%%.\n", rows, percent);
}
