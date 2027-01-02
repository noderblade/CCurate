#include "../engine/desktop/attempts.h"
#include <glib/gstdio.h>

static void check_parallel_scans(struct desk *d)
{
    g_autofree char *a = g_canonicalize_filename("parallel-a", NULL);
    g_autofree char *b = g_canonicalize_filename("parallel-b", NULL);
    g_autofree char *ca = g_strconcat(a, ".cci", NULL);
    g_autofree char *cb = g_strconcat(b, ".cci", NULL);
    g_assert_cmpint(g_mkdir_with_parents(a, 0700), ==, 0);
    g_assert_cmpint(g_mkdir_with_parents(b, 0700), ==, 0);
    const char tagged[] = "\xff\xd8\xff\xfe\0\x0fIndexed title\xff\xd9";
    g_assert_true(g_file_set_contents("parallel-a/title", tagged, sizeof(tagged) - 1, NULL));
    struct page *setup = show(d, add_source, NULL, main_group);
    prepare_source(setup, a, ca, "Parallel A");
    click(setup, "Scan entire source");
    struct page *first = current(d, main_group);
    g_assert_cmpint(first->type, ==, scan);
    g_autofree char *tag = g_strdup(first->id);
    request(d, NULL, changed, "scan", d->project, cb, b, "Parallel B", "", NULL);
    struct page *second = current(d, main_group);
    g_assert_cmpint(second->type, ==, scan);
    g_assert_cmpstr(tag, !=, second->id);
    g_assert_cmpuint(d->busy, ==, 2);
    g_assert_true(gtk_widget_get_sensitive(first->stop));
    g_assert_true(gtk_widget_get_sensitive(second->stop));
    g_assert_cmpuint(first->stop_token, !=, second->stop_token);
    GtkWidget *incoming = g_object_get_data(G_OBJECT(d->tree), "incoming-scans");
    g_assert_cmpuint(d->sources->len, ==, 1);
    g_assert_null(lookup(d, tag));
    g_assert_nonnull(find_widget(incoming, "Parallel A", TRUE));
    g_assert_nonnull(find_widget(incoming, "Parallel B", TRUE));
    g_assert_null(find_widget(incoming, "Files", TRUE));
    g_assert_null(find_widget(incoming, "Disk Usage", TRUE));
    cc_scan_progress_row(d, tag, "Checking entry 17", FALSE);
    close_tab(NULL, first);
    explorer(d);
    g_assert_nonnull(find_widget(incoming, "Checking entry 17", FALSE));
    GtkWidget *reopen = find_widget(incoming, "Parallel A", TRUE);
    g_assert_nonnull(reopen);
    g_assert_cmpint(gtk_widget_get_halign(reopen), ==, GTK_ALIGN_START);
    g_signal_emit_by_name(reopen, "clicked");
    first = current(d, main_group);
    g_assert_cmpstr(first->id, ==, tag);
    g_assert_true(gtk_widget_get_sensitive(first->stop));
    close_tab(NULL, first);
    struct page *activity = show(d, jobs, NULL, main_group);
    g_assert_false(gtk_widget_get_sensitive(activity->stop));
    click(activity, "Parallel A");
    first = current(d, main_group);
    g_assert_cmpstr(first->id, ==, tag);
    g_assert_true(gtk_widget_get_sensitive(first->stop));
    settle();
    g_assert_cmpuint(d->sources->len, ==, 3);
    g_assert_null(gtk_widget_get_first_child(incoming));
    g_assert_false(gtk_widget_get_visible(incoming));
    g_assert_true(current(d, main_group) == first);
    g_assert_cmpstr(lookup(d, first->id)[label], ==, "Parallel A");
    g_assert_cmpstr(lookup(d, second->id)[label], ==, "Parallel B");
    g_assert_false(gtk_widget_get_sensitive(first->stop));
    g_assert_false(gtk_widget_get_sensitive(second->stop));
    close_tab(NULL, activity);
    struct page *detail = cc_new_tab(d, file_details, NULL, main_group);
    detail->pinned = TRUE;
    replace(&detail->path, first->id);
    replace(&detail->selection, "title");
    render(detail);
    await_widget(detail, "Comment    Indexed title", FALSE);
    close_tab(NULL, detail);
    GtkExpander *panel = g_object_get_data(G_OBJECT(first->box), "catalog-move");
    gtk_expander_set_expanded(panel, TRUE);
    GtkWidget *move = await_widget(first, "Review catalog move", TRUE);
    GtkEditable *destination = g_object_get_data(G_OBJECT(move), "destination");
    g_autofree char *new_file = g_canonicalize_filename("relocated.cci", NULL);
    gtk_editable_set_text(destination, new_file);
    g_signal_emit_by_name(move, "clicked");
    await_widget(first, "Confirm catalog move", TRUE);
    g_assert_false(g_file_test(new_file, G_FILE_TEST_EXISTS));
    gtk_editable_set_text(destination, cb);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(move)), ==, "Review catalog move");
    gtk_editable_set_text(destination, new_file);
    click(first, "Review catalog move");
    click(first, "Confirm catalog move");
    settle();
    g_assert_cmpstr(lookup(d, first->id)[catalog], ==, new_file);
    g_assert_false(g_file_test(ca, G_FILE_TEST_EXISTS));
    /* Each successful removal now closes its unpinned scan tab. */
    GtkNotebook *book = GTK_NOTEBOOK(d->books[main_group]);
    int tabs = gtk_notebook_get_n_pages(book);
    request(d, NULL, changed, "detach", d->project, first->id, NULL);
    settle();
    g_assert_cmpint(gtk_notebook_get_n_pages(book), ==, tabs - 1);
    g_assert_true(gtk_widget_get_ancestor(second->box, GTK_TYPE_NOTEBOOK) == GTK_WIDGET(book));
    request(d, NULL, changed, "detach", d->project, second->id, NULL);
    settle();
    g_assert_cmpint(gtk_notebook_get_n_pages(book), ==, tabs - 2);
    g_assert_cmpuint(d->sources->len, ==, 1);
    g_assert_cmpuint(d->placements, ==, 101);
}

static void check_unpublished_row(struct desk *d, char **args, struct cc_attempt *attempt)
{
    /* Exercise terminal transitions independently of worker scheduling.
     * The persisted attempt tested below must survive an Explorer dismissal. */
    GtkWidget *incoming = g_object_get_data(G_OBJECT(d->tree), "incoming-scans");
    cc_scan_started(d, "~stopped", args);
    cc_scan_progress_row(d, "~stopped", NULL, TRUE);
    g_assert_nonnull(find_widget(incoming, "Stopping", FALSE));
    cc_scan_ended(d, "~stopped", args, NULL, "Scan cancelled", TRUE, cc_attempt_record(attempt));
    g_assert_nonnull(find_widget(incoming, "Stopped", FALSE));
    g_assert_nonnull(find_widget(incoming, "Review scan setup", TRUE));
    cc_scan_started(d, "~failed", args);
    g_assert_null(find_widget(incoming, "Stopped", FALSE));
    cc_scan_ended(d, "~failed", args, NULL, "Folder missing", FALSE, cc_attempt_record(attempt));
    g_assert_nonnull(find_widget(incoming, "Needs review", FALSE));
    g_assert_nonnull(find_widget(incoming, "Folder missing", FALSE));
    GtkWidget *dismiss = find_widget(incoming, "Dismiss", TRUE);
    g_assert_nonnull(dismiss);
    g_signal_emit_by_name(dismiss, "clicked");
    g_assert_false(gtk_widget_get_visible(incoming));
    g_assert_cmpuint(d->sources->len, ==, 1);
}

/* Omit the terminal callback to simulate the state left behind by a crash.
 * The next view must use only persisted information. No request is replayed. */
static void check_scan_attempts(struct desk *d)
{
    check_parallel_scans(d);
    g_autofree char *folder = g_canonicalize_filename("two", NULL);
    g_autofree char *file = g_canonicalize_filename("future.cci", NULL);
    char *args[] = {d->cli, "scan", d->project, file, folder, "Interrupted",
                    "Keep these exclusions", "skip/nested", NULL};
    struct cc_attempt *first = cc_attempt_new(d, args);
    g_assert_nonnull(first);
    cc_attempt_start(first);
    cc_attempt_progress(first, "Last observed scan row");
    g_assert_true(cc_attempt_saved(first));
    check_unpublished_row(d, args, first);
    cc_attempt_release(first);

    struct page *activity = show(d, jobs, NULL, main_group);
    await_widget(activity, "Progress sample    /    Last observed scan row", FALSE);
    click(activity, "Review scan setup");
    struct page *form = current(d, main_group);
    g_assert_cmpint(form->type, ==, add_source);
    GtkWidget *start = await_widget(form, "Scan with exclusions", TRUE);
    GtkWidget *resume = await_widget(form, "Resume interrupted scan", TRUE);
    g_assert_nonnull(find_widget(form->content, "skip/nested", FALSE));
    g_assert_false(d->busy);
    const char *names[] = {"catalog", "root", "name", "comment"};
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
        GtkEditable *entry = g_object_get_data(G_OBJECT(start), names[i]);
        g_assert_cmpstr(gtk_editable_get_text(entry), ==, args[i + 3]);
    }
    GtkEditable *mount = g_object_get_data(G_OBJECT(start), "root");
    gtk_editable_set_text(mount, "/different");
    g_assert_false(gtk_widget_get_sensitive(start));
    g_assert_false(gtk_widget_get_sensitive(resume));
    gtk_editable_set_text(mount, folder);
    g_assert_true(gtk_widget_get_sensitive(start));
    g_assert_true(gtk_widget_get_sensitive(resume));
    click(form, "Remove");
    g_assert_nonnull(find_widget(form->content, "Scan entire source", TRUE));
    g_assert_null(find_widget(form->content, "skip/nested", FALSE));
    GtkEditable *draft = g_object_get_data(G_OBJECT(start), "exclusion");
    for (guint i = 0; i < 17; ++i) {
        g_autofree char *path = g_strdup_printf("folder-%02u", i);
        gtk_editable_set_text(draft, path);
        g_signal_emit_by_name(draft, "activate");
    }
    GtkWidget *last = await_widget(form, "folder-16", FALSE);
    GtkWidget *list = gtk_widget_get_ancestor(last, GTK_TYPE_LIST_VIEW);
    g_assert_nonnull(list);
    GListModel *paths = G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(list)));
    g_assert_cmpuint(g_list_model_get_n_items(paths), ==, 17);
    g_assert_null(find_widget(form->content, "Next", TRUE));
    gtk_editable_set_text(mount, "/different");
    click(form, "Clear exclusions");
    g_assert_nonnull(find_widget(form->content, "Scan entire source", TRUE));
    g_assert_false(d->busy);
    close_tab(NULL, form);
    click(activity, "Dismiss notice");
    close_tab(NULL, activity);

    struct cc_attempt *second = cc_attempt_new(d, args);
    cc_attempt_start(second);
    cc_attempt_finish(second, "Mount disappeared before publication", FALSE);
    g_assert_true(cc_attempt_saved(second));
    cc_attempt_release(second);
    activity = show(d, jobs, NULL, main_group);
    await_widget(activity, "Mount disappeared before publication", FALSE);
    click(activity, "Dismiss notice");
    close_tab(NULL, activity);
    settle();
    g_assert_false(g_file_test(file, G_FILE_TEST_EXISTS));

    /* A delayed activity read cannot populate the next view. Page through
     * independent failed attempts without touching the actual catalog. */
    g_autoptr(GPtrArray) notices = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < 14; ++i) {
        struct cc_attempt *attempt = cc_attempt_new(d, args);
        cc_attempt_start(attempt);
        cc_attempt_finish(attempt, "Source unavailable during enumeration", FALSE);
        g_assert_true(cc_attempt_saved(attempt));
        g_ptr_array_add(notices, g_strdup(cc_attempt_file(attempt)));
        cc_attempt_release(attempt);
    }
    activity = show(d, jobs, NULL, main_group);
    close_tab(NULL, activity);
    activity = show(d, jobs, NULL, main_group);
    await_widget(activity, "PAST ATTEMPTS    /    1–12 of 14", FALSE);
    scroll_to_widget(activity, "PAST ATTEMPTS    /    1–14 of 14", FALSE);
    g_assert_null(find_widget(activity->content, "Older", TRUE));
    g_assert_null(find_widget(activity->content, "Newer", TRUE));
    close_tab(NULL, activity);
    for (guint i = 0; i < notices->len; ++i) {
        g_assert_cmpint(g_unlink(g_ptr_array_index(notices, i)), ==, 0);
    }
    g_assert_cmpuint(d->sources->len, ==, 1);
    g_assert_cmpuint(d->placements, ==, 101);
}
