/* Included by desktop_jobs.c. Exercise real scroll and close callbacks with
 * requests in flight, before the next worker completion reaches GTK. */
#include <sys/stat.h>

#ifdef __linux__
/* Never launch a real application against this disposable archive. Verify
 * the URI and exercise both success and failure of the asynchronous open. */
static unsigned open_calls;

void __wrap_g_app_info_launch_default_for_uri_async(const char *uri, GAppLaunchContext *context,
                                                   GCancellable *cancel, GAsyncReadyCallback done,
                                                   gpointer data)
{
    (void)context;
    g_autofree char *file = g_canonicalize_filename("archive/out/item-000", NULL);
    g_autofree char *expected = g_filename_to_uri(file, NULL, NULL);
    g_assert_cmpstr(uri, ==, expected);
    g_autoptr(GTask) task = g_task_new(NULL, cancel, done, data);
    if (++open_calls == 1)
        g_task_return_boolean(task, TRUE);
    else
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Test viewer unavailable");
}

static void check_archive_open(struct page *p)
{
    click(p, "Page ›");
    await_widget(p, "2 / 2", FALSE);
    g_assert_cmpuint(open_calls, ==, 0);
    for (unsigned pass = 1; pass <= 2; ++pass) {
        if (pass == 1)
            click(p, "Open archived copy");
        else
            g_assert_true(cc_archive_key(p, GDK_KEY_Return, GDK_CONTROL_MASK));
        g_assert_null(g_object_get_data(G_OBJECT(p->box), "archive-verified"));
        await_widget(p, "Verified archived copy    /    out/item-000", FALSE);
        g_assert_cmpuint(open_calls, ==, pass);
        await_widget(p, "2 / 2", FALSE);
        g_assert_cmpuint(p->media_position, ==, 1);
    }
    while (!strstr(p->desk->log->str, "Test viewer unavailable"))
        pump("viewer error after archive revalidation");
    click(p, "‹ Page");
    await_widget(p, "1 / 2", FALSE);
    g_assert_cmpuint(open_calls, ==, 2);
}
#endif

static void check_archive_lifecycle(struct desk *d)
{
    struct page *p = show(d, archive, NULL, main_group);
    GObject *box = G_OBJECT(p->box);
    g_autofree char *archive_root = g_canonicalize_filename("archive", NULL);
    g_autofree char *dest = g_canonicalize_filename("restore", NULL);
    gtk_editable_set_text(GTK_EDITABLE(p->entry), archive_root);
    cc_archive_history(p);
    click(p, "Volume");
    await_widget(p, "item-000 → out/item-000", FALSE);
    GtkWidget *list = g_object_get_data(box, "archive-list");
    GtkWidget *preview_area = g_object_get_data(box, "archive-preview");
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    while (!g_object_get_data(G_OBJECT(list), "pending-read")) {
        gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
        pump("next block of archived originals");
    }
    click(p, "Preview copy");
    g_assert_nonnull(g_object_get_data(G_OBJECT(list), "pending-read"));
    g_assert_nonnull(g_object_get_data(G_OBJECT(preview_area), "pending-read"));
    await_widget(p, "Verified archived copy    /    out/item-000", FALSE);
#ifdef __linux__
    check_archive_open(p);
#endif
    scroll_to_widget(p, "item-204 → out/item-204", FALSE);
    g_assert_null(find_widget(list, "Reading original names…", FALSE));
    g_assert_nonnull(find_widget(list, "item-tab\\x09%", FALSE));
    click(p, "Verify names 1–100");
    await_widget(p, "Visible file mappings    /    100 checked    /    0 need attention", FALSE);

    /* A cancelled live read must not produce an Open button on Undo. */
    click(p, "Preview copy");
    close_tab(NULL, p);
    undo_layout(d);
    while (g_object_get_data(G_OBJECT(preview_area), "pending-read"))
        pump("cancelled archive preview");
    g_assert_null(g_object_get_data(box, "archive-verified"));
    g_assert_nonnull(find_widget(preview_area, "Check cancelled.", FALSE));
    click(p, "Select for restore");
    gtk_editable_set_text(g_object_get_data(box, "to"), dest);

    /* Close during the check and again after the directory has been pinned. */
    click(p, "Check restore");
    g_assert_nonnull(p->directory_request);
    close_tab(NULL, p);
    g_assert_null(p->directory_request);
    undo_layout(d);
    while (g_object_get_data(box, "pending-read"))
        pump("cancelled restore check");
    g_assert_null(g_object_get_data(box, "checked-target"));
    g_assert_null(find_widget(p->content, "Write original paths", TRUE));
    click(p, "Check restore");
    click(p, "Preview copy");
    await_widget(p, "Write original paths", TRUE);
    await_widget(p, "Verified archived copy    /    out/item-000", FALSE);
    struct cc_review *pin = g_object_get_data(box, "checked-target");
    g_assert_nonnull(pin);
    int fd = pin->fd;
    struct stat saved, current_fd;
    g_assert_cmpint(fstat(fd, &saved), ==, 0);
    close_tab(NULL, p);
    g_assert_null(g_object_get_data(box, "checked-target"));
    g_assert_true(fstat(fd, &current_fd) || current_fd.st_dev != saved.st_dev ||
                  current_fd.st_ino != saved.st_ino);
    undo_layout(d);
    g_assert_true(current(d, main_group) == p);
    g_assert_cmpstr(gtk_editable_get_text(g_object_get_data(box, "to")), ==, dest);
    g_assert_null(find_widget(p->content, "Write original paths", TRUE));
    click(p, "Check restore");
    click(p, "Cancel restore");
    g_assert_null(g_object_get_data(box, "checked-target"));
    /* The original bytes survive both private streams used to inspect and
     * review a physical move. Neither operation grants a write on Undo. */
    g_assert_true(g_file_set_contents("archive/extra\t%", "untracked", -1, NULL));
    click(p, "Inspect physical archive");
    await_widget(p, "Verified 206", FALSE);
    await_widget(p, "extra\\x09%", FALSE);
    g_assert_cmpint(remove("archive/extra\t%"), ==, 0);
    g_assert_cmpint(rename("archive/out/item-000", "archive/moved\t%"), ==, 0);
    click(p, "Inspect physical archive");
    await_widget(p, "Review mapping", TRUE);
    click(p, "Review mapping");
    GtkEditable *candidate = g_object_get_data(box, "actual");
    g_assert_false(gtk_editable_get_editable(candidate));
    g_assert_cmpstr(g_object_get_data(G_OBJECT(candidate), "raw-destination"), ==, "moved\t%");
    click(p, "Check moved file or folder");
    settle();
    g_assert_nonnull(g_object_get_data(box, "maintenance-action"));
    click(p, "Clear selection");
    g_assert_null(g_object_get_data(box, "maintenance-action"));
    g_assert_true(gtk_editable_get_editable(candidate));
    g_assert_null(g_object_get_data(G_OBJECT(candidate), "raw-destination"));
    g_assert_cmpint(rename("archive/moved\t%", "archive/out/item-000"), ==, 0);

    GtkExpander *panel = g_object_get_data(box, "manage");
    gtk_expander_set_expanded(panel, TRUE);
    gtk_editable_set_text(g_object_get_data(box, "recorded"), "out");
    gtk_editable_set_text(g_object_get_data(box, "actual"), "new-folder");
    g_signal_emit_by_name(g_object_get_data(box, "relocate-action"), "clicked");
    settle();
    g_assert_nonnull(g_object_get_data(box, "maintenance-action"));
    GtkWidget *guard = g_object_get_data(box, "maintenance-review");
    scroll_mappings(guard);
    const char *source_id = gtk_editable_get_text(g_object_get_data(box, "source"));
    g_autofree char *mapped = g_strconcat(source_id, "    item-tab\\x09%", NULL);
    g_assert_nonnull(find_widget(guard, mapped, FALSE));
    close_tab(NULL, p);
    undo_layout(d);
    g_assert_null(g_object_get_data(box, "maintenance-action"));
    g_assert_null(g_object_get_data(box, "management-links"));
    g_assert_false(g_file_test("archive/new-folder", G_FILE_TEST_EXISTS));
    click(p, "Verify archive database");
    await_widget(p, "Archive database verified", FALSE);
    GtkEditable *scope = g_object_get_data(box, "audit-scope");
    gtk_editable_set_text(scope, "out/item-001");
    click(p, "Audit recorded outputs");
    gtk_editable_set_text(scope, "out/item-000");
    await_widget(p, "Check the selected archive and scope again.", FALSE);
    click(p, "Audit recorded outputs");
    GtkWidget *audited = await_widget(p, "Recorded outputs verified", FALSE);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(audited)), "out/item-000"));

    /* A zero CLI page size still requests the complete GTK index. The
     * source path and missing output remain visible after the file returns. */
    click(p, "Compare archive");
    await_widget(p, "OFFLINE COMPARISON", FALSE);
    await_widget(p, "Source    new-only\\x09%", FALSE);
    g_assert_cmpint(rename("archive/out/item-000", "archive/aside"), ==, 0);
    click(p, "Compare with live check");
    await_widget(p, "LIVE COMPARISON", FALSE);
    await_widget(p, "Archive    out/item-000", FALSE);
    g_assert_cmpint(rename("archive/aside", "archive/out/item-000"), ==, 0);
    g_assert_nonnull(find_widget(p->content, "Archive    out/item-000", FALSE));
    struct page *checks = show(d, integrity, NULL, main_group);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(checks->box), "schedule-root"), archive_root);
    click(checks, "Create schedule");
    settle();
    await_widget(checks, "206 items", FALSE);
    click(checks, "Run due");
    settle();
    click(checks, "Upcoming");
    await_widget(checks, "206 matching items", FALSE);
    scroll_to_widget(checks, "out/item-tab\\x09%", FALSE);
    click(checks, "Needs attention");
    await_widget(checks, "No matching items", FALSE);
    close_tab(NULL, checks);
    g_print("GTK concurrent archive reads, typed reviews and released restore targets passed.\n");
}
