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

static gboolean action_key(GtkWidget *widget, guint key, GdkModifierType state)
{
    g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(widget);
    gboolean handled = FALSE;
    for (guint i = 0; !handled && i < g_list_model_get_n_items(controllers); ++i) {
        g_autoptr(GObject) controller = g_list_model_get_item(controllers, i);
        if (GTK_IS_EVENT_CONTROLLER_KEY(controller))
            g_signal_emit_by_name(controller, "key-pressed", key, 0, state, &handled);
    }
    return handled;
}

/* Use the row's controller and activate real menu entries. Keep the
 * default application closed even when a file is already selected. */
static void check_row_context(struct desk *d, const char *id)
{
    struct page *p = show(d, files, id, main_group);
    settle();
    for (guint repeat = 0; repeat < 2; ++repeat) {
        while (!p->table)
            pump("row menu table");
        GtkWidget *line = gtk_widget_get_first_child(p->table);
        GtkWidget *button = g_object_get_data(G_OBJECT(line), "name-button");
        g_assert_true(gtk_widget_grab_focus(button));
        while (!gtk_widget_get_mapped(line))
            pump("visible menu origin");
        g_assert_true(action_key(line, repeat ? GDK_KEY_Menu : GDK_KEY_F10,
                                 repeat ? 0 : GDK_SHIFT_MASK));
        GtkWidget *popup = gtk_widget_get_last_child(line);
        g_assert_true(GTK_IS_POPOVER(popup));
        g_assert_nonnull(find_widget(popup, "Copy displayed path", TRUE));
        g_assert_nonnull(find_widget(popup, "Inspect decisions", TRUE));
        g_assert_nonnull(find_widget(popup, "Toggle reviewed    Ctrl+P", TRUE));
        g_assert_nonnull(find_widget(popup, "Reject in project    F8", TRUE));
        g_assert_nonnull(find_widget(popup, "Restore eligibility    Shift+F8", TRUE));
        GtkRoot *window = gtk_widget_get_root(line);
        g_assert_true(action_key(popup, GDK_KEY_Home, 0));
        GtkWidget *first = gtk_root_get_focus(window);
        g_assert_true(GTK_IS_BUTTON(first));
        g_assert_true(action_key(popup, GDK_KEY_End, 0));
        GtkWidget *last = gtk_root_get_focus(window);
        g_assert_true(last != first);
        g_assert_true(action_key(popup, GDK_KEY_Down, 0));
        g_assert_true(gtk_root_get_focus(window) == first);
        g_assert_true(action_key(popup, GDK_KEY_Up, 0));
        g_assert_true(gtk_root_get_focus(window) == last);
        g_assert_true(action_key(popup, GDK_KEY_Escape, 0));
        g_assert_true(gtk_root_get_focus(window) == button);
        g_assert_cmpuint(g_hash_table_size(p->marks), ==, repeat);
        g_assert_true(action_key(line, GDK_KEY_Menu, 0));
        popup = gtk_widget_get_last_child(line);
        g_assert_true(GTK_IS_POPOVER(popup));
        GtkWidget *toggle = find_widget(popup, "Toggle mark", TRUE);
        g_assert_nonnull(toggle);
        g_assert_cmpstr(p->selection, ==, g_object_get_data(G_OBJECT(line), "mark-path"));
        g_signal_emit_by_name(toggle, "clicked");
        settle();
        g_assert_cmpuint(g_hash_table_size(p->marks), ==, !repeat);
    }
    close_tab(NULL, p);
}

static void check_action_palette(struct page *source)
{
    struct desk *d = source->desk;
    check_row_context(d, source->id);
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
