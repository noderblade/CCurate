/* Pause at the inventory boundary after the project and catalog guards
 * are held. No artificial disk size, elapsed-time assumption or test hook
 * in the shipped application. */
#ifdef __linux__
#include "ccurate/root.h"

static GMutex inventory_mutex;
static GCond inventory_ready;
static gint inventory_entered;
static gboolean inventory_release;

int __real_cc_scan_initial(const char *, const char *, const char *, const char *,
                           const char *const *, size_t, bool, struct cc_root_hint *,
                           struct cc_error *);

int __wrap_cc_scan_initial(const char *file, const char *root_path, const char *title,
                           const char *comment, const char *const *rules, size_t count,
                           bool resume, struct cc_root_hint *observed, struct cc_error *err)
{
    if (!strcmp(title, "Held inventory")) {
        g_mutex_lock(&inventory_mutex);
        g_atomic_int_set(&inventory_entered, 1);
        while (!inventory_release) {
            g_cond_wait(&inventory_ready, &inventory_mutex);
        }
        g_mutex_unlock(&inventory_mutex);
    }
    return __real_cc_scan_initial(file, root_path, title, comment, rules, count, resume,
                                  observed, err);
}

static void check_scan_browsing(struct desk *d)
{
    g_autofree char *live = g_canonicalize_filename("online", NULL);
    g_autofree char *file = g_strconcat(live, ".cci", NULL);
    g_autofree char *incoming = g_canonicalize_filename("incoming", NULL);
    g_autofree char *index = g_strconcat(incoming, ".cci", NULL);
    g_assert_cmpint(g_mkdir_with_parents("online/sub", 0700), ==, 0);
    g_assert_true(g_file_set_contents("online/sub/anchor", "anchor", -1, NULL));
    g_assert_cmpint(g_mkdir(incoming, 0700), ==, 0);
    g_assert_true(g_file_set_contents("incoming/new", "other drive", -1, NULL));
    request(d, NULL, changed, "scan", d->project, file, live, "Online", "", NULL);
    settle();
    g_assert_cmpuint(d->sources->len, ==, 2);
    char **second = g_ptr_array_index(d->sources, 1);
    g_autofree char *id = g_strdup(second[uuid]);
    g_autofree char *token = g_strdup(second[publication_token]);
    struct page *setup = show(d, add_source, NULL, main_group);
    prepare_source(setup, incoming, index, "Held inventory");
    click(setup, "Scan entire source");
    struct page *active = current(d, main_group);
    while (!g_atomic_int_get(&inventory_entered)) {
        pump("inventory admission");
    }
    g_assert_cmpuint(d->busy, ==, 1);
    g_assert_nonnull(cc_running_scan(active));
    check_folder_scroll(d);
    check_usage_scroll(d);

    struct page *p = show(d, files, id, main_group);
    GtkWidget *folder = await_widget(p, "sub", TRUE);
    g_signal_emit_by_name(gtk_widget_get_prev_sibling(folder), "clicked");
    await_widget(p, "anchor", TRUE);
    g_assert_true(g_file_set_contents("online/sub/new-file", "new bytes", -1, NULL));
    GtkWidget *menu = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(p->header); w;
         w = gtk_widget_get_next_sibling(w)) {
        if (GTK_IS_MENU_BUTTON(w) &&
            !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Refresh folder")) {
            menu = w;
        }
    }
    g_assert_nonnull(menu);
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *pop = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkLabel *result = g_object_get_data(G_OBJECT(p->header), "child-check-label");
    g_signal_emit_by_name(find_widget(pop, "Check direct children", TRUE), "clicked");
    while (!strstr(gtk_label_get_text(result), "1 added    /    0 missing")) {
        pump("read-only check during inventory");
    }
    g_assert_cmpstr(lookup(d, id)[publication_token], ==, token);
    g_assert_null(find_widget(p->content, "new-file", TRUE));
    request(d, NULL, changed, "detach", d->project, id, NULL);
    g_assert_cmpuint(d->busy, ==, 1);
    g_signal_emit_by_name(find_widget(pop, "Update folder", TRUE), "clicked");
    g_assert_cmpuint(d->busy, ==, 2);
    request(d, NULL, changed, "incremental", d->project, id, NULL);
    g_assert_cmpuint(d->busy, ==, 2);
    while (d->busy != 1 || d->loading) {
        pump("independent update during inventory");
    }
    g_assert_cmpstr(lookup(d, id)[publication_token], !=, token);
    g_assert_cmpuint(d->sources->len, ==, 2);
    g_assert_true(show(d, files, id, main_group) == p);
    await_widget(p, "new-file", TRUE);
    g_assert_true(gtk_widget_get_sensitive(active->stop));
    g_assert_false(g_file_test(index, G_FILE_TEST_EXISTS));
    g_mutex_lock(&inventory_mutex);
    inventory_release = TRUE;
    g_cond_signal(&inventory_ready);
    g_mutex_unlock(&inventory_mutex);
    settle();
    g_assert_cmpuint(d->sources->len, ==, 3);
    g_assert_true(current(d, main_group) == p);
    await_widget(p, "new-file", TRUE);
    g_assert_cmpuint(d->placements, ==, 230);
    g_print("Browsed offline lists and updated another catalog during new-source inventory.\n");
}
#endif
