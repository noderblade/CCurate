/* Included by desktop_jobs.c, using the normal production window. */
static guint mounted_children(GtkWidget *box)
{
    guint count = 0;
    for (GtkWidget *child = gtk_widget_get_first_child(box); child;
         child = gtk_widget_get_next_sibling(child))
        ++count;
    return count;
}

/* Size requests can match while actual allocations drift by a whole
 * column. Measure the painted cells at the end of the horizontal range. */
static void check_heading_positions(struct page *p)
{
    first_paint(p->table);
    GtkAdjustment *x = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    gtk_adjustment_set_value(x, gtk_adjustment_get_upper(x));
    first_paint(p->table);
    GtkWidget *cell = gtk_widget_get_first_child(gtk_widget_get_first_child(p->table));
    for (GtkWidget *h = gtk_widget_get_first_child(p->headings); h;
         h = gtk_widget_get_next_sibling(h)) {
        graphene_rect_t head, body;
        g_assert_nonnull(cell);
        g_assert_true(gtk_widget_compute_bounds(h, p->box, &head));
        g_assert_true(gtk_widget_compute_bounds(cell, p->box, &body));
        g_assert_cmpfloat_with_epsilon(head.origin.x, body.origin.x, 0.5);
        g_assert_cmpfloat_with_epsilon(head.size.width, body.size.width, 0.5);
        cell = gtk_widget_get_next_sibling(cell);
    }
    g_assert_null(cell);
    gtk_adjustment_set_value(x, 0);
}

static void check_narrow_columns(struct page *p)
{
    struct desk *d = p->desk;
    int widths[file_column_count];
    memcpy(widths, p->widths, sizeof(widths));
    for (int i = 0; i < file_column_count; ++i) {
        p->widths[i] = 52;
    }
    cc_scale_columns(d);
    check_heading_positions(p);
    memcpy(p->widths, widths, sizeof(widths));
    zoom(d, 250 - (int)d->scale);
    check_heading_positions(p);
    zoom(d, 100 - (int)d->scale);
    d->compact = TRUE;
    theme(d);
    check_heading_positions(p);
    d->compact = FALSE;
    theme(d);
}

static void check_interrupted_jump(struct desk *d, const char *id)
{
    struct page *source = show(d, files, id, main_group);
    GtkWidget *first = await_widget(source, "same-001", TRUE);
    check_narrow_columns(source);
    gtk_widget_grab_focus(first);
    g_signal_emit_by_name(first, "clicked");
    struct page *view = current(d, lower_group);
    g_assert_cmpint(view->type, ==, preview);
    await_widget(view, "KNOWN LOCATIONS", FALSE);
    first_paint(source->table);

    /* A pending End targets row 31 of the last batch. Applying a filter
     * must not activate row 31 of the next listing. */
    g_assert_true(browser_key(source, GDK_KEY_End, 0));
    g_assert_null(source->table);
    filter_files(source, "same-0");
    first = await_widget(source, "same-000", TRUE);
    g_assert_false(cc_visible_selection(source));
    g_assert_cmpstr(d->selected, ==, "same-001");
    g_assert_cmpstr(view->selection, ==, "same-001");

    /* Let a valid response arrive after the user has switched tabs. */
    gtk_widget_grab_focus(first);
    g_assert_true(browser_key(source, GDK_KEY_End, 0));
    g_assert_null(source->table);
    struct page *results = show(d, search, NULL, main_group);
    GtkWidget *query = g_object_get_data(G_OBJECT(results->header), "query");
    gtk_widget_grab_focus(query);
    gtk_editable_set_text(GTK_EDITABLE(query), "same-");
    GtkRoot *window = gtk_widget_get_root(results->box);
    GtkWidget *editor = gtk_root_get_focus(window);
    await_widget(source, "same-099", TRUE);
    g_assert_true(editor == gtk_root_get_focus(window));
    g_assert_true(current(d, d->active) == results);
    g_assert_false(cc_visible_selection(source));
    g_assert_cmpstr(view->selection, ==, "same-001");

    /* Editing the Find query while results load also takes precedence. */
    g_signal_emit_by_name(query, "activate");
    first = await_widget(results, "same-000", TRUE);
    check_narrow_columns(results);
    gtk_widget_grab_focus(first);
    g_assert_true(browser_key(results, GDK_KEY_End, 0));
    g_assert_null(results->table);
    query = g_object_get_data(G_OBJECT(results->header), "query");
    gtk_widget_grab_focus(query);
    gtk_editable_set_text(GTK_EDITABLE(query), "next query");
    editor = gtk_root_get_focus(window);
    await_widget(results, "same-730", TRUE);
    g_assert_true(editor == gtk_root_get_focus(window));
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(query)), ==, "next query");
    g_assert_false(cc_visible_selection(results));
    g_assert_cmpstr(d->selected, ==, "same-001");

    /* Ordinary keyboard navigation still selects the requested result. */
    gtk_editable_set_text(GTK_EDITABLE(query), "same-");
    gtk_widget_grab_focus(await_widget(results, "same-730", TRUE));
    g_assert_true(browser_key(results, GDK_KEY_Home, 0));
    first = await_widget(results, "same-000", TRUE);
    g_assert_true(first == gtk_root_get_focus(window));
    g_assert_cmpstr(d->selected, ==, "same-000");
    g_assert_cmpstr(view->selection, ==, "same-000");
    gtk_widget_grab_focus(find_widget(results->headings, "NAME", TRUE));
    g_assert_false(browser_key(results, GDK_KEY_Right, 0));
    close_tab(NULL, results);
    close_tab(NULL, source);
    close_tab(NULL, view);
}

/* Start the archive action in the same GTK turn that exposed it. The
 * initial live-path or hex reply has not reached the panel yet. */
static void check_parallel_proof(struct page *p, gboolean cancel)
{
    await_widget(p, "KNOWN LOCATIONS", FALSE);
    GtkWidget *panel = g_object_get_data(G_OBJECT(p->box), "preview-panel");
    g_assert_nonnull(find_widget(panel, "Checking the live file…", FALSE));
    gtk_expander_set_expanded(g_object_get_data(G_OBJECT(p->header), "copy-evidence"), TRUE);
    GtkWidget *proof = g_object_get_data(G_OBJECT(p->header), "archive-proof");
    GtkEditable *entry = g_object_get_data(G_OBJECT(proof), "target");
    g_autofree char *missing = g_canonicalize_filename("absent-archive", NULL);
    gtk_editable_set_text(entry, missing);
    click(p, cancel ? "Check archive copy" : "Read archive history");
    g_assert_nonnull(g_object_get_data(G_OBJECT(proof), "running"));
    if (cancel) {
        click(p, "Cancel archive check");
        g_assert_nonnull(find_widget(proof, "Archive copy unchecked.", FALSE));
    }
    while (g_object_get_data(G_OBJECT(proof), "running") ||
           g_object_get_data(G_OBJECT(panel), "pending-read") ||
           g_object_get_data(G_OBJECT(p->box), "pending-read")) {
        pump("concurrent preview and archive request");
    }
    g_assert_null(find_widget(panel, "Checking the live file…", FALSE));
    if (!cancel) {
        g_assert_true(gtk_widget_has_css_class(gtk_widget_get_first_child(proof), "gold"));
        await_widget(p, "MIME by name", FALSE);
        g_assert_true(GTK_IS_PICTURE(gtk_widget_get_first_child(panel)));
    }
}

static void check_inspector_scroll(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    check_interrupted_jump(d, first[uuid]);
    replace(&d->selected_id, first[uuid]);
    replace(&d->selected, "same-000");
    struct page *p = show_preview(d, TRUE);
    p->sort_key = 1;
    render(p);
    check_parallel_proof(p, FALSE);
    GtkWidget *head = await_widget(p, "KNOWN LOCATIONS", FALSE);
    GtkWidget *list = g_object_get_data(G_OBJECT(p->header), "location-rows");
    first_paint(p->box);
    scroll_edge(p, TRUE, "same-730");
    g_assert_true(head == find_widget(p->content, "KNOWN LOCATIONS", FALSE));
    g_assert_cmpuint(mounted_children(list), <=, 300);
    g_assert_null(find_widget(list, "same-000", TRUE));
    scroll_edge(p, FALSE, "same-000");
    g_assert_cmpuint(mounted_children(list), <=, 300);
    g_assert_null(find_widget(list, "same-730", TRUE));
    scroll_edge(p, TRUE, "same-730");
    click(p, "same-730");
    await_widget(p, "KNOWN LOCATIONS", FALSE);
    g_assert_true(p->pinned);
    g_assert_cmpstr(p->selection, ==, "same-730");
    g_assert_cmpstr(d->selected, ==, "same-000");
    close_tab(NULL, p);

    replace(&d->selected, "bytes");
    p = show_preview(d, TRUE);
    click(p, "Show hex");
    check_parallel_proof(p, TRUE);
    GtkWidget *bytes = await_widget(p, "00000000  61 62 63", FALSE);
    GtkWidget *frame = gtk_widget_get_ancestor(bytes, GTK_TYPE_SCROLLED_WINDOW);
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    list = gtk_widget_get_parent(bytes);
    for (int i = 0; i < 2; ++i) {
        while (!find_widget(list, "00800000  78 79 7a", FALSE)) {
            gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
            pump("last partial block");
        }
        g_assert_cmpuint(mounted_children(list), <=, 12);
        g_assert_null(find_widget(list, "00000000  61 62 63", FALSE));
        while (!find_widget(list, "00000000  61 62 63", FALSE)) {
            gtk_adjustment_set_value(y, 0);
            pump("start of hex file");
        }
        g_assert_cmpuint(mounted_children(list), <=, 12);
    }
    GtkWidget *jump = await_widget(p, "Jump to byte", FALSE);
    GtkWidget *entry = gtk_widget_get_next_sibling(jump);
    gtk_editable_set_text(GTK_EDITABLE(entry), "0x4000f1");
    g_signal_emit_by_name(entry, "activate");
    bytes = await_widget(p, "00400000  00", FALSE);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(bytes)), "004000f0  00 64"));
    await_widget(p, "003fff00  00", FALSE);
    await_widget(p, "00400100  00", FALSE);
    g_assert_cmpuint(p->byte_offset, ==, 0x4000f1);
    g_assert_cmpuint(mounted_children(gtk_widget_get_parent(bytes)), <=, 12);
    g_assert_nonnull(gtk_label_get_attributes(GTK_LABEL(bytes)));
    g_print("Bounded inspector scrolled 731 locations and 8 MiB of live bytes in both directions.\n");
}
