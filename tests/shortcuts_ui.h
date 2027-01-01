/* Exercise the live settings form, real keyboard routing and preview fence.
 * The fixture owns a disposable project and starts with factory shortcuts. */
static void shortcut_press(struct desk *d, GtkWidget *box, guint key, GdkModifierType modifiers)
{
    GtkWidget *record = find_widget(box, "Record shortcut", TRUE);
    g_assert_nonnull(record);
    g_signal_emit_by_name(record, "clicked");
    g_assert_nonnull(g_object_get_data(G_OBJECT(record), "shortcut-recording"));
    GtkEventController *keys = gtk_event_controller_key_new();
    GtkWidget *window = GTK_WIDGET(gtk_widget_get_root(record));
    gtk_widget_add_controller(window, keys);
    g_assert_true(workspace_key(GTK_EVENT_CONTROLLER_KEY(keys), key, 0, modifiers, d));
    gtk_widget_remove_controller(window, keys);
    g_assert_null(g_object_get_data(G_OBJECT(record), "shortcut-recording"));
}

static void check_shortcuts(struct desk *d)
{
    g_autoptr(GtkWidget) add = g_object_ref_sink(gtk_button_new_with_label("Add to plan"));
    cc_shortcut_hint(d, add, "Add to plan", "F5", CC_HINT_PREFIX);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(add)), ==, "F5    Add to plan");
    g_autoptr(GKeyFile) original = g_key_file_new();
    cc_shortcuts_save(d, original);
    g_assert_true(cc_shortcuts_load(NULL, original));
    g_autoptr(GKeyFile) incoming = g_key_file_new();
    const char *invalid[] = {
        "help=F2;", "unknown=F4;",     "help=F4;help=F11;",      "help=Escape;",
        "help=k;",  "help=not-a-key;", "help=<Control>KP_Enter;"};
    for (guint i = 0; i < G_N_ELEMENTS(invalid); ++i) {
        g_key_file_set_value(incoming, "ui", "shortcuts", invalid[i]);
        g_assert_false(cc_shortcuts_load(d, incoming));
        g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F1");
    }
    g_key_file_set_value(incoming, "ui", "shortcuts",
                         "help=F2;actions=F1;preview=;file=<Control>j;add=F11;");
    g_assert_true(cc_shortcuts_load(d, incoming));
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F2");
    g_assert_cmpstr(cc_shortcut_label(d, "F2"), ==, "F1");
    g_assert_cmpstr(cc_shortcut_label(d, "F3"), ==, "");
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(add)), ==, "F11    Add to plan");
    g_assert_true(g_str_has_prefix(gtk_label_get_text(GTK_LABEL(d->destination_hint)), "F11"));
    const char *command = NULL;
    guint key = GDK_KEY_F11;
    GdkModifierType state = 0;
    g_assert_false(cc_shortcut_resolve(d, &key, &state, TRUE, &command));
    g_assert_true(cc_shortcut_resolve(d, &key, &state, FALSE, &command));
    g_assert_cmpuint(key, ==, GDK_KEY_F5);
    g_assert_false(cc_shortcut_resolve(d, &key, &state, FALSE, &command));
    key = GDK_KEY_j;
    state = GDK_CONTROL_MASK;
    g_assert_true(cc_shortcut_resolve(d, &key, &state, FALSE, &command));
    g_assert_cmpstr(command, ==, "file");
    key = GDK_KEY_x;
    state = GDK_CONTROL_MASK;
    g_assert_false(cc_shortcut_resolve(d, &key, &state, TRUE, &command));
    g_assert_true(cc_shortcuts_load(d, original));
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(add)), ==, "F5    Add to plan");
    key = GDK_KEY_S;
    state = GDK_CONTROL_MASK | GDK_SHIFT_MASK;
    g_assert_true(cc_shortcut_resolve(d, &key, &state, TRUE, &command));
    g_assert_cmpuint(key, ==, GDK_KEY_s);

    cc_open_appearance(d, "shortcuts");
    settle();
    struct page *p = current(d, d->active);
    g_assert_cmpint(p->type, ==, appearance_view);
    GObject *form = G_OBJECT(p->box);
    GtkWidget *box = g_object_get_data(form, "shortcuts-page");
    GtkEditable *filter = g_object_get_data(form, "shortcuts");
    g_assert_true(gtk_widget_get_mapped(box));
    GtkWidget *list_frame = g_object_get_data(G_OBJECT(box), "shortcut-frame");
    GtkScrolledWindow *frame = GTK_SCROLLED_WINDOW(list_frame);
    g_assert_false(gtk_scrolled_window_get_kinetic_scrolling(frame));
    g_assert_false(gtk_scrolled_window_get_overlay_scrolling(frame));
    g_autofree char *rules = gtk_css_provider_to_string(d->style);
    g_assert_nonnull(strstr(rules, "overshoot"));
    g_assert_nonnull(strstr(rules, "undershoot"));
    GtkWidget *list = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(list_frame));
    if (GTK_IS_VIEWPORT(list))
        list = gtk_viewport_get_child(GTK_VIEWPORT(list));
    g_assert_true(gtk_widget_has_css_class(list, "command-list"));
    g_assert_true(gtk_widget_get_vexpand(list_frame));
    g_assert_cmpint(gtk_widget_get_valign(box), ==, GTK_ALIGN_FILL);
    GtkWidget *bar = gtk_widget_get_parent(d->status);
    g_assert_true(gtk_widget_get_parent(bar) == d->body);
    g_assert_true(gtk_label_get_single_line_mode(GTK_LABEL(d->status)));
    g_assert_cmpint(gtk_label_get_ellipsize(GTK_LABEL(d->status)), ==, PANGO_ELLIPSIZE_END);
    if (g_getenv("CC_TEST_RESIZE")) {
        if (d->maximized < 0)
            maximize_group(d);
        int heights[] = {620, 960, 620};
        GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(list_frame));
        GtkWidget *last = gtk_widget_get_last_child(list);
        int previous = 0;
        for (guint i = 0; i < G_N_ELEMENTS(heights); ++i) {
            gtk_window_set_default_size(GTK_WINDOW(d->window), 1350, heights[i]);
            gint64 end = g_get_monotonic_time() + 350000;
            while (g_get_monotonic_time() < end)
                pump("settings allocation");
            int height = gtk_widget_get_height(list_frame);
            g_print("Window %d, shortcuts %d, status %d\n", gtk_widget_get_height(d->window),
                    height, gtk_widget_get_height(bar));
            if (i == 1) {
                g_assert_cmpint(height, >, previous + 150);
                gtk_list_box_select_row(GTK_LIST_BOX(list), GTK_LIST_BOX_ROW(last));
                g_assert_true(gtk_widget_grab_focus(last));
                gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
            }
            if (i == 2) {
                g_assert_cmpint(height, <, previous - 150);
                g_assert_true(gtk_widget_has_focus(last));
                graphene_rect_t area;
                g_assert_true(gtk_widget_compute_bounds(last, list_frame, &area));
                g_assert_cmpfloat(area.origin.y, >=, -1.0);
                g_assert_cmpfloat(area.origin.y + area.size.height, <=, height + 1.0);
            }
            previous = height;
        }
        int before = gtk_widget_get_height(bar);
        g_autofree char *long_text = g_strnfill(4096, 'z');
        message(d, long_text);
        gint64 end = g_get_monotonic_time() + 150000;
        while (g_get_monotonic_time() < end)
            pump("long status");
        g_assert_cmpint(gtk_widget_get_height(bar), ==, before);
        g_assert_cmpint(gtk_widget_get_width(bar), <=, gtk_widget_get_width(d->window));
        g_assert_true(pango_layout_is_ellipsized(gtk_label_get_layout(GTK_LABEL(d->status))));
        g_assert_cmpstr(gtk_widget_get_tooltip_text(d->status), ==, long_text);
    }
    gtk_editable_set_text(filter, "keyboard and safety");
    shortcut_press(d, box, GDK_KEY_Escape, 0);
    g_assert_true(current(d, d->active) == p);
    shortcut_press(d, box, GDK_KEY_F3, 0);
    g_assert_nonnull(find_widget(box, "F3 is already assigned", FALSE));
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F1");
    shortcut_press(d, box, GDK_KEY_F4, 0);
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F4");
    g_autoptr(GKeyFile) temporary_layout = capture_layout(d, TRUE);
    struct desk snapshot = {0};
    g_assert_true(cc_shortcuts_load(&snapshot, temporary_layout));
    g_assert_cmpstr(cc_shortcut_label(&snapshot, "F1"), ==, "F1");
    g_assert_true(cc_appearance_escape(d));
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F1");

    cc_open_appearance(d, "shortcuts");
    settle();
    p = current(d, d->active);
    form = G_OBJECT(p->box);
    box = g_object_get_data(form, "shortcuts-page");
    filter = g_object_get_data(form, "shortcuts");
    gtk_editable_set_text(filter, "keyboard and safety");
    GtkWidget *clear = find_widget(box, "Clear", TRUE);
    g_assert_nonnull(clear);
    g_signal_emit_by_name(clear, "clicked");
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "");
    GtkWidget *reset = find_widget(box, "Reset", TRUE);
    g_assert_nonnull(reset);
    g_signal_emit_by_name(reset, "clicked");
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F1");
    shortcut_press(d, box, GDK_KEY_F4, 0);
    g_signal_emit_by_name(g_object_get_data(form, "apply"), "clicked");
    settle();
    g_autoptr(GKeyFile) saved = capture_layout(d, TRUE);
    g_assert_true(cc_shortcuts_load(&snapshot, saved));
    g_assert_cmpstr(cc_shortcut_label(&snapshot, "F1"), ==, "F4");
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_widget_add_controller(d->window, keys);
    g_assert_false(key_pressed(GTK_EVENT_CONTROLLER_KEY(keys), GDK_KEY_F1, 0, 0, d));
    g_assert_true(workspace_key(GTK_EVENT_CONTROLLER_KEY(keys), GDK_KEY_F4, 0, 0, d));
    GtkStack *stack = GTK_STACK(gtk_widget_get_parent(d->body));
    g_assert_nonnull(gtk_stack_get_child_by_name(stack, "help"));
    g_assert_true(workspace_key(GTK_EVENT_CONTROLLER_KEY(keys), GDK_KEY_F4, 0, 0, d));
    g_assert_null(gtk_stack_get_child_by_name(stack, "help"));
    gtk_widget_remove_controller(d->window, keys);
    cc_palette(d, FALSE);
    struct page *palette = current(d, d->active);
    gtk_editable_set_text(GTK_EDITABLE(palette->entry), "help");
    g_assert_nonnull(find_widget(palette->content, "F4", FALSE));
    g_assert_true(cc_shortcuts_load(d, original));
    g_assert_nonnull(find_widget(palette->content, "F1", FALSE));
    close_tab(NULL, palette);
    settle();
}
