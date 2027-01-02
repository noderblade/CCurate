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
    for (guint i = 0; i < 310; ++i) {
        g_autofree char *folder = g_strdup_printf("%s/child-%03u", group, i);
        g_assert_cmpint(g_mkdir(folder, 0700), ==, 0);
    }
    cc_browse_folder(queue->entry);
    g_autoptr(GtkWidget) dialog = folder_dialog();
    GtkEditable *field = g_object_get_data(G_OBJECT(dialog), "folder-path");
    gtk_editable_set_text(field, "relative");
    g_signal_emit_by_name(field, "activate");
    g_assert_nonnull(find_widget(dialog, "Enter an absolute path", FALSE));
    gtk_editable_set_text(field, group);
    g_signal_emit_by_name(field, "activate");
    GtkListView *list = g_object_get_data(G_OBJECT(dialog), "folder-list");
    while (!gtk_list_view_get_model(list))
        pump("folder listing");
    GListModel *model = G_LIST_MODEL(gtk_list_view_get_model(list));
    g_assert_cmpuint(g_list_model_get_n_items(model), ==, 311);
    g_assert_null(find_widget(dialog, "Next", TRUE));
    g_autoptr(GFileInfo) last = g_list_model_get_item(model, 310);
    g_assert_cmpstr(g_file_info_get_name(last), ==, "child-309");
    gtk_selection_model_select_item(GTK_SELECTION_MODEL(model), 310, TRUE);
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_list_view_scroll_to(list, 310, GTK_LIST_SCROLL_FOCUS, NULL);
    while (!find_widget(dialog, "child-309", FALSE))
        pump("scroll to last folder");
#endif
    g_signal_emit_by_name(list, "activate", 0u);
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
    g_assert_nonnull(find_widget(queue->content, "Target capabilities", FALSE));
    g_assert_nonnull(find_widget(queue->content, "Hard links", FALSE));
    g_assert_nonnull(find_widget(queue->content, "Extended attributes", FALSE));
    click(queue, "Release target");
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "checked-target"));
    g_assert_false(queue->desk->busy);
}

static void check_status_legend(struct page *source)
{
    GtkWidget *cell = find_widget(source->table, "Verified", FALSE);
    g_assert_nonnull(cell);
    g_assert_nonnull(strstr(gtk_widget_get_tooltip_text(cell), "SHA-512"));
    g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(cell);
    for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
        g_autoptr(GObject) item = g_list_model_get_item(controllers, i);
        if (GTK_IS_GESTURE_CLICK(item))
            g_signal_emit_by_name(item, "released", 1, 0., 0.);
    }
    GtkMenuButton *legend = g_object_get_data(G_OBJECT(source->actions), "legend-button");
    GtkPopover *menu = gtk_menu_button_get_popover(legend);
    g_assert_true(gtk_widget_get_visible(GTK_WIDGET(menu)));
    g_assert_nonnull(find_widget(GTK_WIDGET(menu), "Not scanned", FALSE));
    g_assert_nonnull(find_widget(GTK_WIDGET(menu), "*    Some original metadata", FALSE));
    g_assert_nonnull(find_widget(GTK_WIDGET(menu), "≥    A lower bound", FALSE));
    g_assert_nonnull(find_widget(GTK_WIDGET(menu), "Planned    Included", FALSE));
    gtk_popover_popdown(menu);
}

static void check_folder_jump(struct page *source)
{
    GtkMenuButton *location = g_object_get_data(G_OBJECT(source->header), "location");
    guint back = source->back->len;
    GtkWidget *table = source->table;
    gtk_menu_button_popup(location);
    GtkPopover *menu = gtk_menu_button_get_popover(location);
    GtkEditable *entry = g_object_get_data(G_OBJECT(menu), "folder-entry");
    gtk_editable_set_text(entry, "../outside");
    g_signal_emit_by_name(entry, "activate");
    g_assert_null(source->directory_request);
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, "../outside");
    gtk_editable_set_text(entry, "private-000");
    g_signal_emit_by_name(entry, "activate");
    while (source->directory_request)
        pump("folder check");
    g_assert_nonnull(find_widget(GTK_WIDGET(menu), "No such folder", FALSE));
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, "private-000");
    g_assert_true(gtk_widget_get_visible(GTK_WIDGET(menu)));
    gtk_editable_set_text(entry, "/");
    g_signal_emit_by_name(entry, "activate");
    g_assert_nonnull(source->directory_request);
    gtk_editable_set_text(entry, "");
    g_assert_null(source->directory_request);
    g_signal_emit_by_name(entry, "activate");
    gtk_popover_popdown(menu);
    g_assert_null(source->directory_request);
    g_assert_true(source->table == table);
    g_assert_cmpuint(source->back->len, ==, back);
    g_assert_cmpstr(source->path, ==, "");
}

static void check_archive_roundtrip(struct page *physical, const char *target_path)
{
    struct desk *d = physical->desk;
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *source = cc_new_tab(d, files, first[uuid], main_group);
    source->tab_pinned = TRUE;
    render(source);
    while (!source->table)
        pump("opening source for original-name navigation");
    check_status_legend(source);
    check_folder_jump(source);
    guint serial = source->serial;
    cc_archive_history(source);
    await_widget(physical, "private-000 → Sorted/result-000", FALSE);
    cc_archive_history(physical);
    g_assert_true(current(d, d->active) == source);
    g_assert_cmpuint(source->serial, ==, serial);
    gtk_editable_set_text(GTK_EDITABLE(physical->entry), "");
    cc_archive_history(source);
    g_assert_nonnull(find_widget(physical->content, "Open archive", TRUE));
    gtk_editable_set_text(GTK_EDITABLE(physical->entry), target_path);
    click(physical, "Browse original names");
    await_widget(physical, "private-000 → Sorted/result-000", FALSE);
    click(physical, "Return to Files");
    g_assert_true(current(d, d->active) == source);
    source->tab_pinned = FALSE;
    close_tab(NULL, source);
    struct page *info = cc_new_tab(d, file_details, NULL, main_group);
    info->pinned = TRUE;
    replace(&info->path, first[uuid]);
    replace(&info->selection, "private-000");
    render(info);
    await_widget(info, "Indexed original    Primary    /    private-000", FALSE);
    await_widget(info, "Planned output    /Sorted/result-000", FALSE);
    await_widget(info, "Chosen original    Primary", FALSE);
    gtk_expander_set_expanded(g_object_get_data(G_OBJECT(info->header), "copy-evidence"), TRUE);
    GtkWidget *proof = g_object_get_data(G_OBJECT(info->header), "archive-proof");
    GtkEditable *entry = g_object_get_data(G_OBJECT(proof), "target");
    gtk_editable_set_text(entry, target_path);
    click(info, "Read archive history");
    await_widget(info, "Recorded history only. Archive copy unchecked.", FALSE);
    await_widget(info, "Actual byte supplier    Primary", FALSE);
    click(info, "Check archive copy");
    click(info, "Cancel archive check");
    g_assert_null(find_widget(proof, "Verified archive copy", FALSE));
    click(info, "Check archive copy");
    await_widget(info, "Verified archive copy", FALSE);
    gtk_editable_set_text(entry, "/a/different/target");
    g_assert_null(find_widget(proof, "Verified archive copy", FALSE));
    close_tab(NULL, info);
    g_assert_true(show(d, archive, NULL, main_group) == physical);
}

static void check_live_comparison(struct page *physical, const char *target_path)
{
    check_archive_roundtrip(physical, target_path);
    g_autofree char *item = g_build_filename(target_path, "Sorted", "result-000", NULL);
    g_autofree char *aside = g_strconcat(item, ".aside", NULL);
    g_assert_cmpint(rename(item, aside), ==, 0);
    click(physical, "Compare with live check");
    g_assert_true(gtk_widget_get_sensitive(physical->stop));
    await_widget(physical, "LIVE COMPARISON", FALSE);
    await_widget(physical, "Source content verified in archive", FALSE);
    await_widget(physical, "Archive    Sorted/result-000", FALSE);
    g_assert_cmpint(rename(aside, item), ==, 0);
    /* The original fault remains visible after the payload is restored.
     * Browsing must not start another live read. */
    g_assert_null(find_widget(physical->content, "Next differences", TRUE));
    GtkWidget *first = await_widget(physical, "Archive    Sorted/result-000", FALSE);
    GtkWidget *list = gtk_widget_get_ancestor(first, GTK_TYPE_LIST_VIEW);
    g_assert_nonnull(list);
    GListModel *entries = G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(list)));
    g_assert_cmpuint(g_list_model_get_n_items(entries), >, 100);
    GtkWidget *frame = gtk_widget_get_ancestor(list, GTK_TYPE_SCROLLED_WINDOW);
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    do {
        gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
        pump("archive differences scrolling");
    } while (!gtk_adjustment_get_value(y));
    gtk_adjustment_set_value(y, 0);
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
    await_widget(schedule, "101 matching items", FALSE);
    click(schedule, "Defer check");
    await_widget(schedule, "Check deferred. Deadlines and results stay unchanged.", FALSE);
    click(schedule, "Offline status");
    await_widget(schedule, "101 items", FALSE);
    click(schedule, "Needs attention");
    await_widget(schedule, "No matching items", FALSE);
    click(schedule, "Verified");
    await_widget(schedule, "101 matching items", FALSE);
    scroll_to_widget(schedule, "Sorted/result-100", FALSE);
    g_assert_nonnull(find_widget(schedule->content, "Sorted/result-000", FALSE));
    g_assert_null(find_widget(schedule->content, "Next", TRUE));

    /* A missing archive item must lose its current verified status. Restoring
     * it externally and retrying just this row must leave its peers alone. */
    g_autofree char *item = g_build_filename(target, "Sorted", "result-000", NULL);
    g_autofree char *aside = g_strconcat(item, ".aside", NULL);
    g_assert_cmpint(rename(item, aside), ==, 0);
    click(schedule, "Recheck all");
    settle();
    await_widget(schedule, "100 matching items", FALSE);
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

/* Bring nested preview rows into both the dialog viewport and the
 * surrounding archive tab without activating a confirmation button. */
static void scroll_mappings(GtkWidget *box)
{
    GtkWidget *title = find_widget(box, "AFFECTED ORIGINALS", FALSE);
    if (!title)
        title = find_widget(box, "RESTORE PATHS", FALSE);
    g_assert_nonnull(title);
    GtkWidget *body = gtk_widget_get_parent(title);
    GtkWidget *inner = gtk_widget_get_ancestor(body, GTK_TYPE_SCROLLED_WINDOW);
    GtkWidget *outer = gtk_widget_get_ancestor(inner, GTK_TYPE_SCROLLED_WINDOW);
    g_assert_nonnull(outer);
    GtkAdjustment *surround = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(outer));
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(inner));
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(outer));
    while (!g_object_get_data(G_OBJECT(body), "mapping-end")) {
        graphene_rect_t area;
        if (gtk_widget_compute_bounds(inner, gtk_viewport_get_child(GTK_VIEWPORT(viewport)), &area))
            gtk_adjustment_set_value(surround, area.origin.y - 60.);
        gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
        pump("scrolling archive mappings");
    }
    GtkWidget *rows = g_object_get_data(G_OBJECT(body), "mapping-rows");
    g_autoptr(GListModel) items = gtk_widget_observe_children(rows);
    g_assert_cmpuint(g_list_model_get_n_items(items), <=, 150);
}

static void check_mapping_pages(struct page *physical)
{
    GObject *obj = G_OBJECT(physical->box);
    GtkWidget *guard = g_object_get_data(obj, "maintenance-review");
    GtkWidget *action_button = g_object_get_data(obj, "relocate-action");
    GtkExpander *panel = g_object_get_data(obj, "manage");
    gtk_expander_set_expanded(panel, TRUE);
    /* A recovery request reads the bound archive, never the editable paths. */
    gtk_editable_set_text(g_object_get_data(obj, "recorded"), "");
    gtk_editable_set_text(g_object_get_data(obj, "actual"), "");
    click(physical, "Review interrupted move");
    settle();
    g_assert_nonnull(find_widget(guard, "No interrupted empty move", FALSE));
    g_assert_null(g_object_get_data(obj, "maintenance-action"));
    gtk_editable_set_text(g_object_get_data(obj, "actual"), "new-folder");
    gtk_editable_set_text(g_object_get_data(obj, "recorded"), "missing-item");
    g_signal_emit_by_name(action_button, "clicked");
    settle();
    g_assert_null(g_object_get_data(obj, "management-links"));
    g_assert_null(g_object_get_data(obj, "maintenance-action"));
    gtk_editable_set_text(g_object_get_data(obj, "recorded"), "Sorted");
    g_signal_emit_by_name(action_button, "clicked");
    g_assert_true(gtk_widget_get_sensitive(physical->stop));
    g_signal_emit_by_name(physical->stop, "clicked");
    settle();
    g_assert_null(g_object_get_data(obj, "management-links"));
    g_assert_null(g_object_get_data(obj, "maintenance-action"));
    g_signal_emit_by_name(action_button, "clicked");
    settle();
    g_assert_nonnull(find_widget(guard, "AFFECTED ORIGINALS", FALSE));
    g_assert_nonnull(g_object_get_data(obj, "management-links"));
    gpointer apply = g_object_get_data(obj, "maintenance-action");
    g_assert_nonnull(apply);
    scroll_mappings(guard);
    g_assert_null(find_widget(guard, "Next originals", TRUE));
    g_assert_nonnull(find_widget(guard, "AFFECTED ORIGINALS", FALSE));
    g_assert_true(g_object_get_data(obj, "maintenance-action") == apply);
    g_assert_false(physical->desk->busy);
    gtk_expander_set_expanded(panel, FALSE);
    g_assert_null(g_object_get_data(obj, "management-links"));
    g_assert_null(g_object_get_data(obj, "maintenance-action"));
}

static void check_restore(struct page *physical, const char *target_path)
{
    GObject *page_box = G_OBJECT(physical->box);
    click(physical, "Verify names 1–100");
    click(physical, "Cancel name check");
    await_widget(physical, "Name check cancelled", FALSE);
    click(physical, "Show original names");
    g_autofree char *physical_file = g_build_filename(target_path, "Sorted", "result-000", NULL);
    g_autofree char *aside = g_strconcat(physical_file, ".aside", NULL);
    g_assert_cmpint(rename(physical_file, aside), ==, 0);
    click(physical, "Verify names 1–100");
    await_widget(physical, "Visible file mappings    /    100 checked    /    1 need attention", FALSE);
    await_widget(physical, "Missing or inaccessible copy", FALSE);
    g_assert_cmpint(rename(aside, physical_file), ==, 0);
    click(physical, "Verify names 1–100");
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
    /* Switch from the selected original to the whole recorded source. */
    gtk_editable_set_text(g_object_get_data(page_box, "subtree"), "");
    click(physical, "Check restore");
    GtkWidget *cancel = await_widget(physical, "Cancel restore", TRUE);
    g_assert_nonnull(find_widget(physical->content, "Restore preview    /    Files 101", FALSE));
    g_assert_true(gtk_root_get_focus(gtk_widget_get_root(cancel)) == cancel);
    GtkWidget *title = find_widget(physical->content, "Review restore paths and metadata", FALSE);
    g_assert_nonnull(title);
    GtkWidget *expander = gtk_widget_get_ancestor(title, GTK_TYPE_EXPANDER);
    gtk_expander_set_expanded(GTK_EXPANDER(expander), TRUE);
    scroll_mappings(expander);
    g_assert_nonnull(find_widget(expander, "file    Sorted/result-100", FALSE));
    GtkWidget *list = find_widget(physical->content, "file    Sorted/result-025", FALSE);
    g_assert_nonnull(list);
    const char *details = gtk_label_get_text(GTK_LABEL(list));
    g_assert_nonnull(strstr(details, "private-025"));
    g_assert_nonnull(strstr(details, "Mode "));
    g_assert_nonnull(strstr(details, "UID "));
    g_assert_null(find_widget(physical->content, "Next restore paths", TRUE));
    g_assert_nonnull(g_object_get_data(page_box, "checked-target"));
    g_assert_false(g_file_test(leaf, G_FILE_TEST_EXISTS));
    gtk_widget_grab_focus(cancel);
    press_choice(cancel, GDK_KEY_Right, 0);
    press_choice(cancel, GDK_KEY_Escape, 0);
    g_assert_null(g_object_get_data(page_box, "checked-target"));
    click(physical, "Check restore");
    await_widget(physical, "Write original paths", TRUE);
    GtkCheckButton *all_names = g_object_get_data(page_box, "all-originals");
    g_assert_false(gtk_check_button_get_active(all_names));
    gtk_check_button_set_active(all_names, TRUE);
    g_assert_null(g_object_get_data(page_box, "checked-target"));
    g_assert_null(find_widget(physical->content, "Write original paths", TRUE));
    click(physical, "Check restore");
    await_widget(physical, "Write original paths", TRUE);
    g_assert_nonnull(find_widget(physical->content, "All original names    /    101 files", FALSE));
    gtk_check_button_set_active(all_names, FALSE);
    g_assert_null(g_object_get_data(page_box, "checked-target"));
    click(physical, "Check restore");
    await_widget(physical, "Write original paths", TRUE);
    gtk_editable_set_text(g_object_get_data(page_box, "subtree"), "private-000");
    g_assert_null(g_object_get_data(page_box, "checked-target"));
    g_assert_null(find_widget(physical->content, "Write original paths", TRUE));
    click(physical, "Check restore");
    gtk_editable_set_text(g_object_get_data(page_box, "to"), saved);
    g_assert_null(physical->directory_request);
    g_assert_null(find_widget(physical->content, "Cancel check", TRUE));
    gtk_editable_set_text(g_object_get_data(page_box, "to"), folder);
    click(physical, "Check restore");
    await_widget(physical, "Write original paths", TRUE);
    g_assert_nonnull(find_widget(physical->content, "Restore preview    /    Files 1    /", FALSE));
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
    check_mapping_pages(physical);
}
