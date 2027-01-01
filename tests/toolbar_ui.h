/* Exercise the same controls used by pointer and keyboard activation. */
static void check_toolbar(struct desk *d)
{
    g_autoptr(GKeyFile) original = g_key_file_new();
    save_appearance(d, original);
    g_autoptr(GKeyFile) invalid = g_key_file_new();
    g_key_file_set_string(invalid, "ui", "toolbar", "find unlisted");
    g_assert_false(cc_toolbar_load(NULL, invalid));
    g_key_file_set_string(invalid, "ui", "toolbar", "sort find sort");
    g_assert_false(cc_toolbar_load(NULL, invalid));
    g_key_file_set_string(invalid, "ui", "toolbar", "");
    g_assert_true(cc_toolbar_load(NULL, invalid));

    GtkWidget *handle = gtk_window_get_titlebar(GTK_WINDOW(d->window));
    g_assert_true(GTK_IS_WINDOW_HANDLE(handle));
    GtkWidget *host = gtk_window_is_fullscreen(GTK_WINDOW(d->window)) ? d->body : handle;
    GObject *win = G_OBJECT(d->window);
    GtkWidget *tools = g_object_get_data(win, "tools");
    GtkWidget *file = g_object_get_data(win, "file-button");
    GtkWidget *actions = g_object_get_data(win, "actions-button");
    GtkWidget *find = g_object_get_data(win, "find-button");
    GtkWidget *more = g_object_get_data(win, "more-tools");
    GtkWidget *layout = g_object_get_data(win, "layout-button");
    GtkWidget *usage_button = g_object_get_data(win, "tool-usage");
    GtkWidget *actions_label = gtk_widget_get_last_child(gtk_button_get_child(GTK_BUTTON(actions)));
    g_assert_true(gtk_widget_is_ancestor(file, host));
    g_assert_true(gtk_widget_get_mapped(file));
    g_assert_true(gtk_widget_is_ancestor(usage_button, more));
    g_assert_true(gtk_widget_get_parent(find) == tools);
    GtkWidget *before = current(d, d->active)->box;
    cc_open_appearance(d, "toolbar");
    GObject *form = G_OBJECT(current(d, d->active)->box);
    GtkCheckButton *integration = g_object_get_data(form, "toolbar");
    gtk_check_button_set_active(integration, FALSE);
    gtk_check_button_set_active(g_object_get_data(form, "toolbar-labels"), FALSE);
    g_signal_emit_by_name(g_object_get_data(form, "earlier-find"), "clicked");
    g_signal_emit_by_name(g_object_get_data(form, "pin-usage"), "clicked");
    g_signal_emit_by_name(g_object_get_data(form, "pin-layout"), "clicked");
    first_paint(GTK_WIDGET(form));
    g_assert_true(gtk_widget_is_ancestor(file, d->body));
    g_assert_true(gtk_widget_get_next_sibling(actions) == find);
    g_assert_true(gtk_widget_get_parent(usage_button) == tools);
    g_assert_false(gtk_widget_get_visible(actions_label));
    g_assert_true(gtk_widget_is_ancestor(layout, more));
    g_autoptr(GKeyFile) preview_state = capture_layout(d, TRUE);
    g_assert_true(g_key_file_get_boolean(preview_state, "ui", "integrated-title", NULL));
    g_assert_true(g_key_file_get_boolean(preview_state, "ui", "toolbar-labels", NULL));
    g_assert_true(cc_appearance_escape(d));
    g_assert_true(gtk_widget_is_ancestor(file, host));
    g_assert_true(gtk_widget_get_visible(actions_label));
    g_assert_true(gtk_widget_get_parent(layout) == tools);
    g_assert_true(current(d, d->active)->box == before);
    cc_open_appearance(d, "toolbar");
    form = G_OBJECT(current(d, d->active)->box);
    gtk_check_button_set_active(g_object_get_data(form, "toolbar"), FALSE);
    g_signal_emit_by_name(g_object_get_data(form, "pin-layout"), "clicked");
    g_signal_emit_by_name(g_object_get_data(form, "apply"), "clicked");
    first_paint(file);
    g_autoptr(GKeyFile) saved = capture_layout(d, TRUE);
    g_assert_false(g_key_file_get_boolean(saved, "ui", "integrated-title", NULL));
    g_autofree char *ids = g_key_file_get_string(saved, "ui", "toolbar", NULL);
    g_assert_cmpstr(ids, ==, "actions find activity project sort");
    restore_appearance(d, original);
    restore_appearance(d, saved);
    g_assert_true(gtk_widget_is_ancestor(file, d->body));
    g_assert_true(gtk_widget_is_ancestor(layout, more));
    /* A headless compositor with no input seat cannot grant a popup
     * grab. Both X11 and the pointer-driven Weston test exercise it. */
    if (gdk_display_get_default_seat(gtk_widget_get_display(file))) {
        cc_toolbar_popup(GTK_MENU_BUTTON(layout));
        GtkPopover *menu = gtk_menu_button_get_popover(GTK_MENU_BUTTON(layout));
        first_paint(GTK_WIDGET(menu));
        g_assert_true(gtk_widget_get_mapped(GTK_WIDGET(menu)));
        gtk_menu_button_popdown(GTK_MENU_BUTTON(layout));
        gtk_menu_button_popdown(GTK_MENU_BUTTON(more));
        settle();
    }
    cc_open_appearance(d, "toolbar");
    form = G_OBJECT(current(d, d->active)->box);
    g_signal_emit_by_name(g_object_get_data(form, "toolbar-reset"), "clicked");
    g_assert_true(gtk_widget_is_ancestor(file, host));
    g_signal_emit_by_name(g_object_get_data(form, "apply"), "clicked");
    restore_appearance(d, original);
    first_paint(file);
    g_assert_true(gtk_widget_get_parent(layout) == tools);
    g_assert_true(gtk_window_get_titlebar(GTK_WINDOW(d->window)) == handle);
}
