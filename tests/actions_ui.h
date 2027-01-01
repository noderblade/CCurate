/* Exercise real command dispatch without translating labels back to shortcuts. */
static struct page *choose_command(struct desk *d, gboolean typed, const char *query)
{
    cc_palette(d, typed);
    struct page *picker = current(d, d->active);
    g_assert_cmpint(picker->type, ==, commands);
    gtk_editable_set_text(GTK_EDITABLE(picker->entry), query);
    GtkListBox *list = g_object_get_data(G_OBJECT(picker->entry), "list");
    GtkListBoxRow *match = gtk_list_box_get_selected_row(list);
    g_assert_nonnull(match);
    GtkWidget *icon = gtk_widget_get_first_child(gtk_list_box_row_get_child(match));
    g_assert_true(gtk_widget_has_css_class(icon, "command-icon"));
    g_assert_true(GTK_IS_IMAGE(icon) || GTK_IS_DRAWING_AREA(icon));
    g_signal_emit_by_name(picker->entry, "activate");
    return picker;
}

static void check_action_palette(struct page *source)
{
    struct desk *d = source->desk;
    show(d, scan, source->id, main_group);
    const char *commands_to_check[] = {"scan", "fullscan", "verify"};
    const char *verbs[] = {"incremental", "refresh", "verify"};
    for (guint i = 0; i < G_N_ELEMENTS(verbs); ++i) {
        choose_command(d, TRUE, commands_to_check[i]);
        g_assert_true(current(d, d->active) == source);
        GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(d->window));
        g_assert_true(GTK_IS_BUTTON(focus));
        g_assert_cmpstr(g_object_get_data(G_OBJECT(focus), "cmd"), ==, verbs[i]);
        g_assert_false(d->busy);
    }
    struct page *picker = choose_command(d, FALSE, "Statistics");
    struct page *panel = current(d, d->active);
    g_assert_cmpint(panel->type, ==, statistics);
    g_assert_cmpuint(panel->usage_scope, ==, SOURCE);
    g_assert_cmpstr(panel->selection_id, ==, source->id);
    close_tab(NULL, panel);
    close_tab(NULL, picker);
    show(d, scan, source->id, main_group);
    settle();
}
