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
    request(d, NULL, changed, "scan", d->project, ca, a, "Parallel A", "", NULL);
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
    close_tab(NULL, first);
    struct page *activity = show(d, jobs, NULL, main_group);
    g_assert_false(gtk_widget_get_sensitive(activity->stop));
    click(activity, "Parallel A");
    first = current(d, main_group);
    g_assert_cmpstr(first->id, ==, tag);
    g_assert_true(gtk_widget_get_sensitive(first->stop));
    settle();
    g_assert_cmpuint(d->sources->len, ==, 3);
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
    request(d, NULL, changed, "detach", d->project, first->id, NULL);
    settle();
    request(d, NULL, changed, "detach", d->project, second->id, NULL);
    settle();
    close_tab(NULL, first);
    close_tab(NULL, second);
    g_assert_cmpuint(d->sources->len, ==, 1);
    g_assert_cmpuint(d->placements, ==, 101);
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
    cc_attempt_release(first);

    struct page *activity = show(d, jobs, NULL, main_group);
    await_widget(activity, "Progress sample    /    Last observed scan row", FALSE);
    click(activity, "Review scan setup");
    struct page *form = current(d, main_group);
    g_assert_cmpint(form->type, ==, add_source);
    GtkWidget *review = await_widget(form, "Review exclusions", TRUE);
    GtkWidget *tree = g_object_get_data(G_OBJECT(review), "tree");
    GtkWidget *start = g_object_get_data(G_OBJECT(tree), "start");
    GtkWidget *resume = g_object_get_data(G_OBJECT(tree), "resume");
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(resume)), ==, "Resume interrupted scan");
    g_assert_false(gtk_widget_get_sensitive(resume));
    g_assert_false(gtk_widget_get_sensitive(start));
    const char *names[] = {"catalog", "root", "name", "comment"};
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
        GtkEditable *entry = g_object_get_data(G_OBJECT(start), names[i]);
        g_assert_cmpstr(gtk_editable_get_text(entry), ==, args[i + 3]);
    }
    g_signal_emit_by_name(review, "clicked");
    while (!gtk_widget_get_sensitive(start))
        pump("restored scan review");
    g_assert_true(gtk_widget_get_sensitive(resume));
    g_assert_true(g_object_get_data(G_OBJECT(resume), "tree") == tree);
    GtkWidget *rule = exclusion(tree, "skip/nested");
    g_assert_nonnull(rule);
    g_assert_true(gtk_check_button_get_active(GTK_CHECK_BUTTON(rule)));
    GtkWidget *parent = exclusion(gtk_widget_get_first_child(tree), "skip");
    g_assert_nonnull(parent);
    g_assert_cmpstr(gtk_check_button_get_label(GTK_CHECK_BUTTON(parent)), ==, "Mixed");
    GtkExpander *expander = GTK_EXPANDER(gtk_widget_get_next_sibling(parent));
    gtk_expander_set_expanded(expander, TRUE);
    GtkWidget *child;
    while (!(child = exclusion(gtk_expander_get_child(expander), "skip/nested")))
        pump("saved nested exclusion");
    g_assert_cmpstr(gtk_check_button_get_label(GTK_CHECK_BUTTON(child)), ==, "Saved");
    g_assert_false(gtk_widget_is_sensitive(child));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(rule), FALSE);
    g_assert_true(gtk_widget_is_sensitive(child));
    g_assert_cmpstr(gtk_check_button_get_label(GTK_CHECK_BUTTON(parent)), ==, "Included");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(parent), TRUE);
    g_assert_cmpstr(gtk_check_button_get_label(GTK_CHECK_BUTTON(child)), ==, "Inherited");
    g_assert_false(gtk_widget_is_sensitive(child));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(parent), FALSE);
    g_assert_cmpstr(gtk_check_button_get_label(GTK_CHECK_BUTTON(child)), ==, "Included");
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
    click(activity, "Older");
    await_widget(activity, "PAST ATTEMPTS    /    13–14 of 14", FALSE);
    click(activity, "Newer");
    await_widget(activity, "PAST ATTEMPTS    /    1–12 of 14", FALSE);
    close_tab(NULL, activity);
    for (guint i = 0; i < notices->len; ++i) {
        g_assert_cmpint(g_unlink(g_ptr_array_index(notices, i)), ==, 0);
    }
    g_assert_cmpuint(d->sources->len, ==, 1);
    g_assert_cmpuint(d->placements, ==, 101);
}
