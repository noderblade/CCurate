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

/* Display changes must preserve both pending filter input and the
 * destination draft. Check the keyboard and command routes separately. */
static void check_column_reset(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *table = p->table;
    GtkWidget *editor = g_object_get_data(G_OBJECT(p->header), "query");
    if (p->type == files) {
        focus_folder_filter(p);
        editor = gtk_widget_get_ancestor(gtk_root_get_focus(GTK_ROOT(d->window)), GTK_TYPE_ENTRY);
    }
    g_assert_true(GTK_IS_ENTRY(editor));
    gtk_editable_set_text(GTK_EDITABLE(editor), "unfinished filter");
    gtk_editable_set_text(GTK_EDITABLE(p->entry), "unsaved output");
    int width = p->widths[0];
    for (guint route = 0; route < 3; ++route) {
        p->widths[0] = 77;
        cc_scale_columns(d);
        gtk_widget_grab_focus(editor);
        GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(d->window));
        if (!route) {
            guint key = GDK_KEY_x;
            GdkModifierType modifiers = GDK_CONTROL_MASK;
            const char *command;
            g_assert_false(cc_shortcut_resolve(d, &key, &modifiers, TRUE, &command));
            g_assert_true(action_key(d->window, GDK_KEY_x, GDK_CONTROL_MASK | GDK_ALT_MASK));
            g_assert_true(gtk_root_get_focus(GTK_ROOT(d->window)) == focus);
        } else if (route == 1) {
            struct page *picker = choose_command(d, TRUE, "resetcolumns");
            g_assert_true(current(d, d->active) == p);
            close_tab(NULL, picker);
        } else {
            GtkMenuButton *menu = g_object_get_data(G_OBJECT(p->actions), "columns");
            gtk_menu_button_popup(menu);
            GtkWidget *popup = GTK_WIDGET(gtk_menu_button_get_popover(menu));
            GtkWidget *item = find_widget(popup, "Reset widths", TRUE);
            g_assert_nonnull(item);
            g_signal_emit_by_name(item, "clicked");
        }
        g_assert_true(p->table == table);
        g_assert_cmpint(p->widths[0], ==, width);
        g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(editor)), ==, "unfinished filter");
        g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(p->entry)), ==, "unsaved output");
    }
    gtk_editable_set_text(GTK_EDITABLE(editor), p->type == files ? "" : p->path);
}

/* Use the row's controller and activate real menu entries. Keep the
 * default application closed even when a file is already selected. */
static void check_row_context(struct desk *d, const char *id)
{
    struct page *p = show(d, files, id, main_group);
    settle();
    while (!p->table)
        pump("row menu table");
    first_paint(p->table);
    check_column_reset(p);
    GtkWidget *other = gtk_widget_get_next_sibling(gtk_widget_get_first_child(p->table));
    GtkWidget *name = g_object_get_data(G_OBJECT(other), "name-button");
    g_signal_emit_by_name(name, "clicked");
    struct page *view = current(d, lower_group);
    g_assert_cmpint(view->type, ==, preview);
    struct page *details = cc_new_tab(d, file_details, NULL, side_group);
    render(details);
    d->active = main_group;
    first_paint(p->table);
    g_autofree char *original = g_strdup(p->selection);
    g_assert_cmpstr(view->selection, ==, original);
    g_assert_cmpstr(details->selection, ==, original);
    GtkWidget *origin = gtk_widget_get_first_child(p->table);
    const char *path = g_object_get_data(G_OBJECT(origin), "mark-path");
    for (guint repeat = 0; repeat < 2; ++repeat) {
        GtkWidget *line = repeat ? other : origin;
        if (repeat)
            view->pinned = TRUE;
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
        g_assert_cmpstr(p->selection, ==, g_object_get_data(G_OBJECT(line), "mark-path"));
        g_assert_cmpstr(details->selection, ==, p->selection);
        g_assert_cmpstr(view->selection, ==, path);
        g_assert_cmpuint(g_hash_table_size(p->marks), ==, repeat);
        if (repeat) {
            line = origin;
            gtk_widget_grab_focus(g_object_get_data(G_OBJECT(line), "name-button"));
        }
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
    /* F9 temporarily covers the listing. Resolve the real visible item
     * in its tab, then dispatch the same mark toggle as the row menu. */
    gtk_widget_grab_focus(g_object_get_data(G_OBJECT(origin), "name-button"));
    first_paint(p->table);
    struct page *picker = choose_command(d, TRUE, "toggle-mark");
    g_assert_true(current(d, d->active) == p);
    g_assert_true(g_hash_table_contains(p->marks, path));
    close_tab(NULL, picker);
    gtk_widget_grab_focus(g_object_get_data(G_OBJECT(origin), "name-button"));
    g_assert_true(browser_key(p, GDK_KEY_space, 0));
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 0);
    struct page *inspectors[] = {view, details};
    for (guint i = 0; i < G_N_ELEMENTS(inspectors); ++i) {
        struct page *panel = inspectors[i];
        g_assert_true(cc_activate_tab(panel));
        cc_palette(d, i != 0);
        picker = current(d, d->active);
        char **src = lookup(d, panel->path);
        g_assert_nonnull(src);
        g_autofree char *title = g_strdup_printf("%s   %s   ", cc_view_name(panel->type), src[label]);
        g_assert_nonnull(find_widget(picker->header, title, FALSE));
        g_assert_true(cc_subject(picker, TRUE) == panel);
        close_tab(NULL, picker);
    }
    close_tab(NULL, details);
    close_tab(NULL, view);
    close_tab(NULL, p);
}

static void check_action_palette(struct page *source)
{
    struct desk *d = source->desk;
    check_row_context(d, source->id);
    /* Keyboard focus alone must never start a scan against the old tab.
     * Both palette modes should review the focused source, not that tab. */
    char **first = g_ptr_array_index(d->sources, 0);
    g_assert_cmpstr(first[uuid], !=, source->id);
    gboolean tree_visible = gtk_widget_get_visible(d->tree_scroll);
    gtk_widget_set_visible(d->tree_scroll, TRUE);
    for (guint i = 0; i < 2; ++i) {
        g_assert_true(cc_activate_tab(source));
        GtkWidget *open = gtk_widget_get_first_child(source_heading(d, first[uuid]));
        g_assert_true(gtk_widget_grab_focus(open));
        action_key(d->window, GDK_KEY_r, GDK_CONTROL_MASK | (i ? GDK_SHIFT_MASK : 0));
        g_assert_false(d->busy);
        g_assert_true(current(d, d->active) == source);
        g_assert_true(action_key(d->window, i ? GDK_KEY_F9 : GDK_KEY_F2, 0));
        struct page *actions = current(d, d->active);
        g_assert_cmpint(actions->type, ==, commands);
        g_autofree char *title = g_strdup_printf("Project Explorer   %s   %.8s", first[label],
                                                first[uuid]);
        g_assert_nonnull(find_widget(actions->header, title, FALSE));
        gtk_editable_set_text(GTK_EDITABLE(actions->entry), "verify");
        g_signal_emit_by_name(actions->entry, "activate");
        struct page *selected = current(d, d->active);
        g_assert_cmpint(selected->type, ==, scan);
        g_assert_cmpstr(selected->id, ==, first[uuid]);
        g_assert_false(d->busy);
        close_tab(NULL, actions);
    }
    gtk_widget_set_visible(d->tree_scroll, tree_visible);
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
