/* APFS requires Unicode filenames. Newlines and tabs are valid on both systems. */
#ifdef __linux__
#define RAW_SUFFIX "\xff"
#else
#define RAW_SUFFIX ""
#endif

static void check_exclusion_picker(struct desk *d)
{
    g_autofree char *base = g_path_get_dirname(d->project);
    g_autofree char *tree = g_build_filename(base, "picker", NULL);
    g_autofree char *file = g_build_filename(base, "picked.cci", NULL);
    struct page *form = show(d, add_source, NULL, main_group);
    GtkWidget *start = prepare_source(form, tree, file, "Picker");
    GtkEditable *draft = g_object_get_data(G_OBJECT(start), "exclusion");
    click(form, "Browse paths");
    g_autoptr(GtkWidget) dialog = folder_dialog();
    GtkListView *list = g_object_get_data(G_OBJECT(dialog), "folder-list");
    while (!gtk_list_view_get_model(list))
        pump("exclusion picker listing");
    g_signal_emit_by_name(list, "activate", 0u);
    while (!gtk_list_view_get_model(list))
        pump("byte-exact exclusion folder");
    first_paint(dialog);
    GtkSelectionModel *rows = gtk_list_view_get_model(list);
    g_assert_cmpuint(g_list_model_get_n_items(G_LIST_MODEL(rows)), ==, 261);
    g_assert_null(find_widget(dialog, "Next", TRUE));
    g_autoptr(GFileInfo) last = g_list_model_get_item(G_LIST_MODEL(rows), 260);
    g_assert_cmpstr(g_file_info_get_name(last), ==, "zz\t" RAW_SUFFIX);
    gtk_selection_model_select_item(rows, 260, TRUE);
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_list_view_scroll_to(list, 260, GTK_LIST_SCROLL_FOCUS, NULL);
    while (!find_widget(dialog, "zz\\x09", FALSE))
        pump("last exclusion picker item");
#endif
    g_assert_true(action_key(dialog, GDK_KEY_Return, GDK_CONTROL_MASK));
    while (gtk_widget_get_visible(dialog))
        pump("confirm exclusion picker");
    g_autofree char *exact = g_build_filename(tree, "hidden\n" RAW_SUFFIX, "zz\t" RAW_SUFFIX, NULL);
    g_autofree char *display = cc_display_path(exact);
    g_assert_cmpstr(gtk_editable_get_text(draft), ==, display);
    g_assert_nonnull(find_widget(form->content, "No exclusions", FALSE));
    g_signal_emit_by_name(draft, "activate");
    g_assert_nonnull(find_widget(form->content, "hidden\\x0A", FALSE));
    click(form, "Scan with exclusions");
    settle();
    g_assert_cmpuint(d->sources->len, ==, 2);
}

static void check_exclusion_review(struct desk *d)
{
    char **s = g_ptr_array_index(d->sources, 0);
    g_autofree char *id = g_strdup(s[uuid]);
    const char *path = "clip\t%\n" RAW_SUFFIX;
    g_autofree char *display = cc_display_path(path);
    struct page *source = show(d, files, id, main_group);
    click(source, display);
    g_assert_cmpstr(d->selected, ==, path);
    struct page *tab = show(d, scan, id, main_group);
    click(tab, "Verify database");
    await_widget(tab, "No exclusions", FALSE);
    click(tab, "Use selected path");
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(tab->entry)), ==, display);

    /* Cancel both before and after the callback. A new review of the
     * same display text must still distinguish literal and raw bytes. */
    click(tab, "Review exclusion");
    g_autoptr(GtkWidget) prior = g_object_ref(gtk_widget_get_first_child(tab->summary));
    struct page *query = g_object_get_data(G_OBJECT(prior), "scan-query");
    g_assert_nonnull(query->directory_request);
    GtkWidget *cancel = find_widget(tab->summary, "Cancel", TRUE);
    g_assert_nonnull(cancel);
    g_assert_true(action_key(gtk_widget_get_parent(cancel), GDK_KEY_Escape, 0));
    g_assert_null(query->directory_request);
    g_assert_null(gtk_widget_get_first_child(tab->summary));
    click(tab, "Review exclusion");
    gtk_editable_set_text(GTK_EDITABLE(tab->entry), "");
    gtk_editable_set_text(GTK_EDITABLE(tab->entry), display);
    g_assert_null(gtk_widget_get_first_child(tab->summary));
    click(tab, "Review exclusion");
    await_widget(tab, "Confirm exclusion", TRUE);
    g_assert_nonnull(find_widget(tab->summary, "0 affected placements", FALSE));
    g_assert_nonnull(find_widget(tab->summary, "Other    /    0 affected placements", FALSE));
    click(tab, "Cancel");
    g_assert_null(gtk_widget_get_first_child(tab->summary));

    /* A completed review cannot be submitted after a workspace change. */
    click(tab, "Use selected path");
    click(tab, "Review exclusion");
    GtkWidget *confirm = await_widget(tab, "Confirm exclusion", TRUE);
    char original = d->snapshot[0];
    d->snapshot[0] = original == '0' ? '1' : '0';
    g_signal_emit_by_name(confirm, "clicked");
    g_assert_false(gtk_widget_is_sensitive(confirm));
    g_assert_false(d->busy);
    d->snapshot[0] = original;
    click(tab, "Cancel");

    /* Catalog verification cannot supersede the exclusion check. */
    click(tab, "Review exclusion");
    click(tab, "Verify database");
    await_widget(tab, "Confirm exclusion", TRUE);
    g_assert_nonnull(find_widget(tab->summary, "1 path    /    1 file    /", FALSE));
    g_assert_nonnull(find_widget(tab->summary, "1 affected placement in this project", FALSE));
    g_assert_nonnull(find_widget(tab->summary, "Other    /    1 affected placement    /", FALSE));
    g_assert_nonnull(find_widget(tab->summary, "Unavailable", FALSE));
    click(tab, "Confirm exclusion");
    settle();
    GtkWidget *remove = await_widget(tab, "Remove rule", TRUE);
    g_assert_cmpstr(d->selected, ==, "");
    g_assert_cmpstr(d->selected_id, ==, "");
    g_assert_cmpstr(g_object_get_data(G_OBJECT(remove), "rule"), ==, path);
    g_assert_nonnull(find_widget(gtk_widget_get_parent(remove), display, FALSE));
    g_signal_emit_by_name(remove, "clicked");
    click(tab, "Confirm removal");
    settle();
    await_widget(tab, "No exclusions", FALSE);
    g_assert_cmpstr(lookup(d, id)[scan_timestamp], ==, "0");
    gtk_editable_set_text(GTK_EDITABLE(tab->entry), display);
    click(tab, "Review exclusion");
    close_tab(NULL, tab);
    undo_layout(d);
    tab = show(d, scan, id, main_group);
    await_widget(tab, "No exclusions", FALSE);
    g_assert_null(gtk_widget_get_first_child(tab->summary));
    check_exclusion_picker(d);
}
#undef RAW_SUFFIX
