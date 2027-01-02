static struct page *explorer_removal(struct desk *d, const char *id)
{
    GtkWidget *heading = source_heading(d, id);
    GtkMenuButton *menu = GTK_MENU_BUTTON(gtk_widget_get_last_child(heading));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(menu));
    GtkWidget *remove = find_widget(popover, "Remove from project", TRUE);
    g_assert_nonnull(remove);
    g_signal_emit_by_name(remove, "clicked");
    struct page *info = current(d, d->active);
    g_assert_cmpint(info->type, ==, source_details);
    g_assert_cmpstr(info->id, ==, id);
    return info;
}

static void check_remove_source(struct desk *d)
{
    if (d->sources->len == 1) {
        char **s = g_ptr_array_index(d->sources, 0);
        g_assert_cmpstr(s[field_count], ==, "missing");
        struct page *info = explorer_removal(d, s[uuid]);
        await_widget(info, "Project decisions removed    1", FALSE);
        click(info, "Confirm removal");
        settle();
        g_assert_cmpuint(d->sources->len, ==, 0);
        return;
    }
    g_assert_cmpuint(d->sources->len, ==, 2);
    char **first = g_ptr_array_index(d->sources, 0), **second = g_ptr_array_index(d->sources, 1);
    g_autofree char *a = g_strdup(first[uuid]), *b = g_strdup(second[uuid]);
    struct page *blocked = explorer_removal(d, a);
    await_widget(blocked, "Removal blocked", FALSE);
    g_assert_null(find_widget(blocked->content, "Confirm removal", TRUE));
    click(blocked, "Show in Virtual output");
    struct page *plan = current(d, d->active);
    g_assert_cmpint(plan->type, ==, output);
    g_assert_cmpstr(plan->path, ==, "nested");
    struct page *keep = show(d, files, a, main_group);
    click(keep, "same");
    g_hash_table_add(keep->marks, g_strdup("same"));
    struct page *from = show(d, files, b, main_group);
    click(from, "same");
    g_assert_cmpstr(d->selected_id, ==, b);
    struct page *info = explorer_removal(d, b);
    await_widget(info, "Project decisions removed    1", FALSE);
    await_widget(info, "Placements to review again    1", FALSE);
    GtkWidget *cancel = await_widget(info, "Cancel", TRUE);
    g_assert_true(gtk_root_get_focus(gtk_widget_get_root(info->box)) == cancel);
    g_assert_true(action_key(gtk_widget_get_parent(cancel), GDK_KEY_Escape, 0));
    g_assert_true(gtk_root_get_focus(gtk_widget_get_root(info->box)) == info->apply);
    g_assert_null(find_widget(info->content, "Confirm removal", TRUE));
    g_assert_true(d->approved);
    g_assert_nonnull(lookup(d, b));
    click(info, "Remove from project");
    close_tab(NULL, info); /* Never bind a pending response to a new tab. */
    struct page *management = show(d, scan, b, main_group);
    set_tab_pin(management, TRUE);
    click(management, "Remove from project");
    info = current(d, d->active);
    await_widget(info, "Confirm removal", TRUE);
    click(info, "Cancel");
    show(d, files, b, main_group);
    choose_command(d, TRUE, "unlink");
    info = current(d, d->active);
    g_assert_cmpint(info->type, ==, source_details);
    g_assert_cmpstr(info->id, ==, b);
    await_widget(info, "Confirm removal", TRUE);
    click(info, "Confirm removal");
    settle();
    g_assert_cmpuint(d->sources->len, ==, 1);
    g_assert_null(lookup(d, b));
    g_assert_false(g_hash_table_contains(d->expanded, b));
    g_assert_cmpstr(d->selected_id, !=, b);
    g_assert_true(g_hash_table_contains(keep->marks, "same"));
    g_assert_nonnull(find_widget(management->content, "Source unavailable", FALSE));
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *box = gtk_notebook_get_nth_page(book, j);
            struct page *tab = g_object_get_data(G_OBJECT(box), "page");
            g_assert_true(tab == management || g_strcmp0(tab->id, b));
        }
    }
    g_assert_false(d->approved);
    g_assert_cmpuint(d->placements, ==, 1);
}
