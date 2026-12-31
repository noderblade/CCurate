/* Included by desktop_jobs.c after the common widget and event helpers. */
static GtkWidget *folder_dialog(void)
{
    GListModel *windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
        GtkWidget *item = g_list_model_get_item(windows, i);
        if (g_object_get_data(G_OBJECT(item), "picker") && gtk_widget_get_visible(item))
            return item;
        g_object_unref(item);
    }
    g_error("The mounted folder chooser did not open.");
}

static void check_folder_picker(struct page *queue, const char *target_path)
{
    GtkEditable *entry = GTK_EDITABLE(queue->entry);
    g_autofree char *group = g_strconcat(target_path, "-picker", NULL);
    g_autofree char *hidden = g_build_filename(group, ".hidden", NULL);
    g_assert_cmpint(g_mkdir_with_parents(hidden, 0700), ==, 0);
    cc_browse_folder(queue->entry);
    g_autoptr(GtkWidget) dialog = folder_dialog();
    GtkEditable *field = g_object_get_data(G_OBJECT(dialog), "folder-path");
    gtk_editable_set_text(field, "relative");
    g_signal_emit_by_name(field, "activate");
    g_assert_nonnull(find_widget(dialog, "Enter an absolute path", FALSE));
    gtk_editable_set_text(field, group);
    g_signal_emit_by_name(field, "activate");
    GtkWidget *child;
    while (!(child = find_widget(dialog, ".hidden", TRUE)))
        pump("hidden folder");
    g_signal_emit_by_name(child, "clicked");
    g_assert_cmpstr(gtk_editable_get_text(field), ==, hidden);
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, target_path);
    gboolean handled = FALSE;
    g_signal_emit_by_name(g_object_get_data(G_OBJECT(dialog), "folder-keys"), "key-pressed",
                          GDK_KEY_Return, 0, GDK_CONTROL_MASK, &handled);
    g_assert_true(handled);
    while (gtk_widget_get_visible(dialog))
        pump("folder confirmation");
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, hidden);
    g_assert_false(queue->desk->busy);
    gtk_editable_set_text(entry, target_path);
    cc_browse_folder(queue->entry);
    g_autoptr(GtkWidget) cancel = folder_dialog();
    g_signal_emit_by_name(g_object_get_data(G_OBJECT(cancel), "folder-keys"), "key-pressed",
                          GDK_KEY_Escape, 0, 0, &handled);
    g_assert_true(handled);
    g_assert_false(gtk_widget_get_visible(cancel));
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, target_path);
}

static void check_waiting_controls(struct page *queue)
{
    click(queue, "Affected outputs");
    await_widget(queue, "101 OUTPUTS    /    Primary", FALSE);
    g_assert_nonnull(find_widget(queue->content, "Locate", TRUE));
    g_assert_nonnull(g_object_get_data(G_OBJECT(queue->box), "follow-order"));
    click(queue, "Pause");
    await_widget(queue, "Paused. Reconnect", FALSE);
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "follow-order"));
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "checked-target"));
    g_assert_false(queue->desk->busy);
    click(queue, "Retry");
    await_widget(queue, "101 OUTPUTS    /    Primary", FALSE);
    g_assert_null(find_widget(queue->content, "Start or resume copy", TRUE));
    click(queue, "Work on available files");
    await_widget(queue, "Write the approved plan", FALSE);
    click(queue, "Release target");
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "checked-target"));
    g_assert_false(queue->desk->busy);
}

static void check_live_comparison(struct page *physical, const char *target_path)
{
    g_autofree char *item = g_build_filename(target_path, "Sorted", "result-000", NULL);
    g_autofree char *aside = g_strconcat(item, ".aside", NULL);
    g_assert_cmpint(rename(item, aside), ==, 0);
    click(physical, "Compare with live check");
    g_assert_true(gtk_widget_get_sensitive(physical->stop));
    await_widget(physical, "LIVE COMPARISON", FALSE);
    await_widget(physical, "Source content verified in archive", FALSE);
    await_widget(physical, "Archive    Sorted/result-000", FALSE);
    g_assert_cmpint(rename(aside, item), ==, 0);
    /* Navigation preserves the observation and cannot silently rehash. */
    click(physical, "Next");
    g_assert_false(physical->desk->busy);
    await_widget(physical, "DIFFERENCES    /    PAGE 2", FALSE);
    click(physical, "Previous");
    g_assert_false(physical->desk->busy);
    await_widget(physical, "Archive    Sorted/result-000", FALSE);
}

static void check_integrity(struct page *schedule, const char *target)
{
    GtkWidget *scope_history = await_widget(schedule, "Last full-scope success", FALSE);
    g_assert_null(strstr(gtk_label_get_text(GTK_LABEL(scope_history)), "—"));
    g_assert_nonnull(find_widget(schedule->content, "Locate archive", TRUE));
    click(schedule, "Upcoming");
    await_widget(schedule, "Upcoming checks in deadline order", FALSE);
    await_widget(schedule, "Showing 1–100 of 101", FALSE);
    click(schedule, "Defer check");
    await_widget(schedule, "Check deferred. Deadlines and results stay unchanged.", FALSE);
    click(schedule, "Offline status");
    await_widget(schedule, "101 items", FALSE);
    click(schedule, "Needs attention");
    await_widget(schedule, "No matching items", FALSE);
    click(schedule, "Verified");
    click(schedule, "Next");
    await_widget(schedule, "Showing 101–101 of 101", FALSE);
    click(schedule, "Previous");
    await_widget(schedule, "Showing 1–100 of 101", FALSE);

    /* A missing archive item must lose its current verified status. Restoring
     * it externally and retrying just this row must leave its peers alone. */
    g_autofree char *item = g_build_filename(target, "Sorted", "result-000", NULL);
    g_autofree char *aside = g_strconcat(item, ".aside", NULL);
    g_assert_cmpint(rename(item, aside), ==, 0);
    click(schedule, "Recheck all");
    settle();
    await_widget(schedule, "Showing 1–100 of 100", FALSE);
    click(schedule, "Failed");
    await_widget(schedule, "Could not read the recorded object", FALSE);
    await_widget(schedule, "Sorted/result-000", FALSE);
    await_widget(schedule, "Last verified payload read", FALSE);
    g_assert_true(g_file_test(aside, G_FILE_TEST_IS_REGULAR));
    g_assert_cmpint(rename(aside, item), ==, 0);
    click(schedule, "Recheck item");
    settle();
    await_widget(schedule, "No matching items", FALSE);
    await_widget(schedule, "Last run (path)", FALSE);
    GtkWidget *summary = await_widget(schedule, "101 items", FALSE);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(summary)), "101 verified"));
}

static void check_location_proposal(struct page *queue, const char *source_root, const char *target)
{
#ifdef G_OS_UNIX
    /* The isolated source is offline in the project. A temporary second name
     * gives exact metadata without depending on timestamp copy precision. */
    g_autofree char *source = g_build_filename(source_root, "private-000", NULL);
    g_autofree char *other = g_build_filename(target, "found%", NULL);
    g_assert_cmpint(link(source, other), ==, 0);
    click(queue, "Check target");
    click(queue, "Cancel check");
    await_widget(queue, "Check cancelled.", FALSE);
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "checked-target"));
    g_assert_null(find_widget(queue->content, "Start or resume copy", TRUE));
    click(queue, "Check target");
    GtkWidget *notice = await_widget(queue, "Change the planned location", FALSE);
    GtkWidget *line = gtk_widget_get_next_sibling(notice);
    GtkMenuButton *menu = g_object_get_data(G_OBJECT(line), "output-edit");
    g_assert_true(GTK_IS_MENU_BUTTON(menu));
    g_assert_null(find_widget(queue->content, "Start or resume copy", TRUE));
    gtk_menu_button_popup(menu);
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(menu));
    GtkWidget *move = find_widget(popover, "Move or rename", TRUE);
    g_assert_nonnull(move);
    GtkEditable *entry = g_object_get_data(G_OBJECT(move), "entry");
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, "found%");
    g_signal_emit_by_name(move, "clicked");
    while (!find_widget(popover, "Confirm move", TRUE)) {
        pump("proposed reuse impact");
    }
    gtk_menu_button_popdown(menu);
    g_assert_true(queue->desk->approved);
    g_autofree char *control = g_build_filename(target, ".ccurate", NULL);
    g_assert_false(g_file_test(control, G_FILE_TEST_EXISTS));
    g_assert_cmpint(remove(other), ==, 0);
#else
    (void)queue;
    (void)source_root;
    (void)target;
#endif
}

static void press_choice(GtkWidget *cancel, guint key, GdkModifierType modifiers)
{
    gpointer keys = g_object_get_data(G_OBJECT(cancel), "review-keys");
    g_assert_nonnull(keys);
    gboolean handled = FALSE;
    g_signal_emit_by_name(keys, "key-pressed", key, 0, modifiers, &handled);
    g_assert_true(handled);
}

static void check_removal_choices(GtkWidget *guard)
{
    GtkWidget *cancel = find_widget(guard, "Cancel", TRUE);
    GtkWidget *remove_btn = find_widget(guard, "Remove physical copy", TRUE);
    g_assert_nonnull(cancel);
    g_assert_nonnull(remove_btn);
    GtkRoot *window = gtk_widget_get_root(cancel);
    g_assert_true(gtk_root_get_focus(window) == cancel);
    press_choice(cancel, GDK_KEY_Right, 0);
    g_assert_true(gtk_root_get_focus(window) == remove_btn);
    press_choice(cancel, GDK_KEY_Left, 0);
    g_assert_true(gtk_root_get_focus(window) == cancel);
    press_choice(cancel, GDK_KEY_Tab, 0);
    g_assert_true(gtk_root_get_focus(window) == remove_btn);
    press_choice(cancel, GDK_KEY_ISO_Left_Tab, GDK_SHIFT_MASK);
    g_assert_true(gtk_root_get_focus(window) == cancel);
    press_choice(cancel, GDK_KEY_space, 0);
    g_assert_null(find_widget(guard, "Remove physical copy", TRUE));
}

static void check_restore(struct page *physical, const char *target_path)
{
    GObject *page_box = G_OBJECT(physical->box);
    click(physical, "Verify this page");
    click(physical, "Cancel page check");
    await_widget(physical, "Page check cancelled", FALSE);
    click(physical, "Show original names");
    g_autofree char *physical_file = g_build_filename(target_path, "Sorted", "result-000", NULL);
    g_autofree char *aside = g_strconcat(physical_file, ".aside", NULL);
    g_assert_cmpint(rename(physical_file, aside), ==, 0);
    click(physical, "Verify this page");
    await_widget(physical, "Visible file mappings    /    100 checked    /    1 need attention", FALSE);
    await_widget(physical, "Missing or inaccessible copy", FALSE);
    g_assert_cmpint(rename(aside, physical_file), ==, 0);
    click(physical, "Verify this page");
    await_widget(physical, "Visible file mappings    /    100 checked    /    0 need attention", FALSE);
    await_widget(physical, "Matches recorded facts", FALSE);
    g_autofree char *folder = g_strconcat(target_path, "-restore-test", NULL);
    g_autofree char *leaf = g_build_filename(folder, "private-000", NULL);
    g_autofree char *saved = g_strconcat(folder, "-saved", NULL);
    g_autofree char *source_id = g_strdup(
        gtk_editable_get_text(g_object_get_data(page_box, "source")));
    g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
    gtk_editable_set_text(g_object_get_data(page_box, "to"), folder);
    click(physical, "Check restore");
    click(physical, "Cancel check");
    await_widget(physical, "Check cancelled.", FALSE);
    g_assert_null(g_object_get_data(page_box, "checked-target"));
    g_assert_null(find_widget(physical->content, "Write original paths", TRUE));
    g_assert_true(g_file_set_contents(leaf, "existing", -1, NULL));
    click(physical, "Check restore");
    await_widget(physical, "Existing or unsafe restore path", FALSE);
    g_assert_null(find_widget(physical->content, "Write original paths", TRUE));
    g_assert_null(g_object_get_data(page_box, "checked-target"));
    g_assert_cmpint(remove(leaf), ==, 0);
    click(physical, "Check restore");
    await_widget(physical, "Restore preview    /    Files 1", FALSE);
    GtkWidget *cancel = await_widget(physical, "Cancel restore", TRUE);
    g_assert_true(gtk_root_get_focus(gtk_widget_get_root(cancel)) == cancel);
    press_choice(cancel, GDK_KEY_Right, 0);
    press_choice(cancel, GDK_KEY_Escape, 0);
    g_assert_null(g_object_get_data(page_box, "checked-target"));
    click(physical, "Check restore");
    await_widget(physical, "Write original paths", TRUE);
    g_assert_cmpint(rename(folder, saved), ==, 0);
    g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
    click(physical, "Write original paths");
    settle();
    g_assert_false(g_file_test(leaf, G_FILE_TEST_EXISTS));
    gtk_editable_set_text(g_object_get_data(page_box, "source"), source_id);
    gtk_editable_set_text(g_object_get_data(page_box, "subtree"), "private-000");
    gtk_editable_set_text(g_object_get_data(page_box, "to"), folder);
    click(physical, "Check restore");
    await_widget(physical, "Write original paths", TRUE);
    click(physical, "Write original paths");
    settle();
    g_assert_true(g_file_test(leaf, G_FILE_TEST_IS_REGULAR));
}
