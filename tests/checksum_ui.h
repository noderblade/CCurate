/* Included by desktop_jobs.c. Read the actual clipboard provider, including
 * after switching from a nonempty file to an independent empty marker. */
static void check_checksum_value(struct page *p, const char *title, const char *contents)
{
    g_autofree char *expected = g_compute_checksum_for_string(G_CHECKSUM_SHA512, contents, -1);
    GtkWidget *digest = find_widget(p->content, expected, FALSE);
    g_assert_nonnull(digest);
    if (p->type != archive) {
        g_assert_null(gtk_widget_get_ancestor(digest, GTK_TYPE_EXPANDER));
    }
    g_assert_nonnull(find_widget(p->content, title, FALSE));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(digest)), ==, expected);
    g_assert_true(gtk_label_get_selectable(GTK_LABEL(digest)));
    g_assert_true(gtk_label_get_wrap(GTK_LABEL(digest)));
    first_paint(GTK_WIDGET(gtk_widget_get_root(digest)));
    g_assert_true(gtk_widget_get_mapped(digest));
    g_assert_false(pango_layout_is_ellipsized(gtk_label_get_layout(GTK_LABEL(digest))));
    GtkWidget *copy = find_widget(p->content, "Copy SHA-512", TRUE);
    g_assert_nonnull(copy);
    g_signal_emit_by_name(copy, "clicked");
    GdkClipboard *clipboard = gtk_widget_get_clipboard(copy);
    GdkContentProvider *provider = gdk_clipboard_get_content(clipboard);
    g_assert_nonnull(provider);
    GValue value = G_VALUE_INIT;
    g_value_init(&value, G_TYPE_STRING);
    g_assert_true(gdk_content_provider_get_value(provider, &value, NULL));
    g_assert_cmpstr(g_value_get_string(&value), ==, expected);
    g_value_unset(&value);
}

static void check_file_checksums(struct desk *d)
{
    char **offline = g_ptr_array_index(d->sources, 1);
    g_assert_false(*offline[root]);
    replace(&d->selected_id, offline[uuid]);
    replace(&d->selected, "payload");
    struct page *view = show_preview(d, TRUE);
    await_widget(view, "KNOWN LOCATIONS", FALSE);
    check_checksum_value(view, "Indexed SHA-512", "abc");
    GtkWidget *details = find_widget(view->header, "Details", TRUE);
    g_assert_nonnull(details);
    /* A laptop may have less room than the stored horizontal split. */
    GtkPaned *splitter = GTK_PANED(d->panes[side_group]);
    int span = gtk_widget_get_width(GTK_WIDGET(splitter));
    g_assert_cmpint(span, >, 0);
    gtk_paned_set_position(splitter, span + 20);
    g_signal_emit_by_name(details, "clicked");
    struct page *info = current(d, d->active);
    g_assert_cmpint(info->type, ==, file_details);
    await_widget(info, "KNOWN LOCATIONS", FALSE);
    check_checksum_value(info, "Indexed SHA-512", "abc");
    g_assert_cmpint(gtk_paned_get_position(splitter), <, span);
    gtk_paned_set_position(splitter, MAX(1, span - 320));
    first_paint(info->box);
    const char *fields[] = {"Modified    ", "Metadata changed    ", "Mode ", "Indexed original    "};
    for (guint i = 0; i < G_N_ELEMENTS(fields); ++i) {
        GtkLabel *field = GTK_LABEL(find_widget(info->content, fields[i], FALSE));
        g_assert_nonnull(field);
        g_assert_true(gtk_label_get_selectable(field));
        g_assert_true(gtk_label_get_wrap(field));
        g_assert_false(pango_layout_is_ellipsized(gtk_label_get_layout(field)));
        GtkWidget *viewport = gtk_widget_get_ancestor(GTK_WIDGET(field), GTK_TYPE_VIEWPORT);
        g_assert_cmpint(gtk_widget_get_width(GTK_WIDGET(field)), <=, gtk_widget_get_width(viewport));
    }
    replace(&d->selected, "empty");
    render(info);
    await_widget(info, "KNOWN LOCATIONS", FALSE);
    check_checksum_value(info, "Indexed SHA-512", "");
    replace(&d->selected, "locked");
    render(info);
    await_widget(info, "KNOWN LOCATIONS", FALSE);
    g_assert_nonnull(find_widget(info->content, "Indexed SHA-512 unavailable", FALSE));
    g_assert_nonnull(find_widget(info->content, "File read    Locked", FALSE));
    g_assert_null(find_widget(info->content, "Copy SHA-512", TRUE));
    replace(&d->selected, "payload");
    render(info);
    replace(&d->selected, "link");
    render(info);
    await_widget(info, "KNOWN LOCATIONS", FALSE);
    g_assert_nonnull(find_widget(info->content, "SHA-512 does not apply", FALSE));
    g_assert_null(find_widget(info->content, "Copy SHA-512", TRUE));
    close_tab(NULL, info);
    close_tab(NULL, view);
    struct page *stats = cc_new_tab(d, statistics, NULL, main_group);
    stats->pinned = TRUE;
    stats->usage_scope = ENTRY;
    replace(&stats->selection_id, offline[uuid]);
    replace(&stats->path, "payload");
    render(stats);
    await_widget(stats, "Verify live file", TRUE);
    check_checksum_value(stats, "Indexed SHA-512", "abc");
    close_tab(NULL, stats);
    g_print("Offline SHA-512 display, clipboard, empty markers and unresolved entries passed.\n");
}
