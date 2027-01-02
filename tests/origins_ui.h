static void check_origin_pages(struct desk *d)
{
    const char *raw = g_getenv("CC_TEST_ORIGINS");
    g_autofree char *display = cc_display_path(raw);
    g_autofree char *last = g_strconcat("/", display, NULL);
    char **second = g_ptr_array_index(d->sources, 1);
    g_autofree char *rule = g_strconcat(second[uuid], ",name", NULL);
    struct page *p = show(d, originals, NULL, main_group);
    replace(&p->path, raw);
    replace(&p->selection, rule);
    render(p);
    g_assert_nonnull(p->directory_request);
    stop_directory(p);
    while (g_object_get_data(G_OBJECT(p->box), "pending-read"))
        pump("cancel original ranking");
    g_assert_null(find_widget(p->content, "Review choice", TRUE));
    g_assert_null(g_object_get_data(G_OBJECT(p->header), "origin-snapshot"));
    render(p);
    GtkWidget *offer = await_widget(p, "Review choice", TRUE);
    g_assert_cmpstr(g_object_get_data(G_OBJECT(offer), "path"), ==, raw);
    g_assert_nonnull(find_widget(p->header, last, FALSE));
    g_signal_emit_by_name(offer, "clicked");
    g_autofree char *prompt = g_strconcat("Take metadata from Secondary    /    ", display, NULL);
    await_widget(p, prompt, FALSE);
    char prior = d->snapshot[0];
    d->snapshot[0] = '!';
    click(p, "Use this original");
    g_assert_false(d->busy);
    d->snapshot[0] = prior;
    scroll_to_widget(p, "Primary    /    selected", FALSE);
    g_assert_false(d->busy);
    g_assert_null(find_widget(p->content, "Secondary    /    z-", FALSE));

    GtkWidget *batch = find_widget(p->actions, "Review plan", TRUE);
    g_assert_nonnull(batch);
    g_signal_emit_by_name(batch, "clicked");
    await_widget(p, "/empty-000", FALSE);
    g_assert_null(original_offer(p->content));
    scroll_to_widget(p, last, FALSE);
    GtkCheckButton *item = original_offer(p->content);
    g_assert_nonnull(item);
    gtk_check_button_set_active(item, TRUE);
    GtkWidget *apply = await_widget(p, "Use checked originals", TRUE);
    GHashTable *choices = g_object_get_data(G_OBJECT(apply), "choices");
    g_assert_true(g_hash_table_contains(choices, raw));
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    while (!find_widget(p->content, "/empty-000", FALSE)) {
        gtk_adjustment_set_value(y, 0);
        pump("back to first empty placement");
    }
    g_assert_null(original_offer(p->content));
    g_assert_true(g_hash_table_contains(choices, raw));
    scroll_to_widget(p, last, FALSE);
    item = original_offer(p->content);
    g_assert_nonnull(item);
    g_assert_true(gtk_check_button_get_active(item));
    g_assert_false(d->busy);
    d->snapshot[0] = '!';
    g_signal_emit_by_name(apply, "clicked");
    g_assert_false(d->busy);
    d->snapshot[0] = prior;
    g_signal_emit_by_name(apply, "clicked");
    settle();
    click(p, "Cancel");
    g_autofree char *chosen = g_strconcat("Selected    /    Secondary    /    ", display, NULL);
    await_widget(p, chosen, FALSE);
    request(d, NULL, changed, "undo", d->project, NULL);
    settle();
    await_widget(p, "Selected    /    Primary    /    selected", FALSE);
    render(p);
    g_assert_nonnull(p->directory_request);
    g_autoptr(GtkWidget) closed = g_object_ref(p->box);
    close_tab(NULL, p);
    while (d->operations)
        pump("close ranking during read");
    g_assert_null(gtk_widget_get_root(closed));
    g_assert_null(g_object_get_data(G_OBJECT(p->header), "origin-snapshot"));
}
