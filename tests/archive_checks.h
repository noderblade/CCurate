/* Included by desktop_jobs.c after the common widget and event helpers. */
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
    click(physical, "Cancel restore");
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
