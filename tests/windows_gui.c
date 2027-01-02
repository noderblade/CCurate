/* Exercise the Windows workspace with the exact reader used by this build.
 * The same source can run on Linux via Xvfb without enabling the view there. */
#include <glib/gstdio.h>
#define main desktop_entry
#include "../engine/desktop/main.c"
#undef main
#define CC_READER_GUI_TEST
#include "../engine/desktop/win_catalog.c"

static void wait_reader(struct catalog_view *v)
{
    gint64 end = g_get_monotonic_time() + 30 * G_TIME_SPAN_SECOND;
    while (v->child) {
        g_assert_true(g_get_monotonic_time() < end);
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(2000);
    }
}

static GtkWidget *find_control(GtkWidget *box, const char *text, gboolean button)
{
    if (button && GTK_IS_BUTTON(box) && !g_strcmp0(gtk_button_get_label(GTK_BUTTON(box)), text))
        return box;
    if (!button && GTK_IS_LABEL(box) && !strcmp(gtk_label_get_text(GTK_LABEL(box)), text))
        return box;
    for (GtkWidget *child = gtk_widget_get_first_child(box); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *match = find_control(child, text, button);
        if (match)
            return match;
    }
    return NULL;
}

static void reader_click(struct catalog_view *v, const char *text)
{
    GtkWidget *w = find_control(v->body, text, TRUE);
    if (!w || !gtk_widget_is_sensitive(w))
        g_error("Missing or unavailable button %s. Last result %s", text,
                gtk_label_get_text(GTK_LABEL(v->status)));
    g_signal_emit_by_name(w, "clicked");
    wait_reader(v);
}

static GtkWidget *reader_window(GtkWidget *box)
{
    if (g_object_get_data(G_OBJECT(box), "rows"))
        return box;
    for (GtkWidget *child = gtk_widget_get_first_child(box); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *list = reader_window(child);
        if (list)
            return list;
    }
    return NULL;
}

static void scroll_batch(struct catalog_view *v, GtkWidget *list)
{
    GtkWidget *frame = gtk_widget_get_ancestor(list, GTK_TYPE_SCROLLED_WINDOW);
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(frame));
    GtkWidget *content = gtk_viewport_get_child(GTK_VIEWPORT(viewport));
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    guint64 first, stop, next;
    cc_rows_span(list, &first, &stop);
    do {
        g_assert_true(g_get_monotonic_time() < end);
        graphene_rect_t area;
        if (gtk_widget_get_height(gtk_widget_get_last_child(list)) &&
            gtk_widget_compute_bounds(list, content, &area)) {
            double top = area.origin.y + area.size.height - gtk_adjustment_get_page_size(vertical) / 2;
            gtk_adjustment_set_value(vertical, top);
        }
        if (!g_main_context_iteration(NULL, FALSE))
            g_usleep(2000);
        cc_rows_span(list, &first, &next);
    } while (next == stop);
    wait_reader(v);
    g_assert_cmpuint(next, >, stop);
    g_assert_cmpuint(next - first, <=, 300);
}

static void reader_scroll(struct catalog_view *v, GtkWidget *box)
{
    g_assert_null(find_control(box, "Next", TRUE));
    g_assert_null(find_control(box, "Previous", TRUE));
    g_assert_null(find_control(box, "Next matches", TRUE));
    g_assert_null(find_control(box, "Previous matches", TRUE));
    g_assert_null(find_control(box, "Recheck next", TRUE));
    GtkWidget *list = reader_window(box);
    g_assert_nonnull(list);
    scroll_batch(v, list);
}

#ifndef G_OS_WIN32
/* Drive the Windows scope model with the native protocol on a POSIX host.
 * Feed each batch before dispatching events so no physical reader runs. */
static void check_scope_window(struct catalog_view *v)
{
    char *scope[] = {"file\toffline.ccp\tvisible", "file\toffline.cci\tvisible",
                     "folder\tphotos\tvisible", NULL};
    show_scope(v, NULL, scope);
    GListModel *tree = G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(v->tree)));
    g_autoptr(GtkTreeListRow) folder = g_list_model_get_item(tree, 2);
    for (guint start = 0; start < 733; start += 128) {
        g_autoptr(GPtrArray) rows = g_ptr_array_new_with_free_func(g_free);
        for (guint i = start; i < MIN(733, start + 128); ++i)
            g_ptr_array_add(rows, g_strdup_printf("file\tentry-%u\tvisible", i));
        if (start + 128 < 733)
            g_ptr_array_add(rows, g_strdup_printf("next\t%u", start + 128));
        g_ptr_array_add(rows, NULL);
        show_scope(v, folder, (char **)rows->pdata);
    }
    g_assert_cmpuint(g_list_model_get_n_items(tree), ==, 736);
    GtkCheckButton *omit = g_hash_table_lookup(v->checks, "photos/entry-0");
    g_assert_nonnull(omit);
    gtk_check_button_set_active(omit, FALSE);
    g_assert_true(gtk_check_button_get_inconsistent(g_hash_table_lookup(v->checks, "photos")));
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(v->tree_scroll));
    for (guint i = 0; i < 2; ++i) {
        const char *path = i ? "photos/entry-0" : "photos/entry-732";
        gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
        while (!g_hash_table_contains(v->checks, path)) {
            g_assert_true(g_get_monotonic_time() < deadline);
            gtk_adjustment_set_value(vertical, i ? 0 : gtk_adjustment_get_upper(vertical));
            if (!g_main_context_iteration(NULL, FALSE))
                g_usleep(2000);
        }
        g_assert_cmpuint(g_hash_table_size(v->checks), <, 500);
        g_assert_true(g_hash_table_contains(v->rules, "photos/entry-0"));
    }
    GtkWidget *toggle = g_hash_table_lookup(v->checks, "photos");
    g_signal_emit_by_name(g_object_get_data(G_OBJECT(toggle), "expand"), "clicked");
    g_assert_cmpuint(g_list_model_get_n_items(tree), ==, 3);
    toggle = g_hash_table_lookup(v->checks, "photos");
    g_signal_emit_by_name(g_object_get_data(G_OBJECT(toggle), "expand"), "clicked");
    omit = g_hash_table_lookup(v->checks, "photos/entry-0");
    g_assert_nonnull(omit);
    g_assert_false(gtk_check_button_get_active(omit));
    gtk_check_button_set_active(omit, TRUE);
    g_assert_cmpuint(g_hash_table_size(v->rules), ==, 0);
}
#endif

static void open_reader_folder(struct catalog_view *v, const char *name)
{
    GtkWidget *folder = find_control(v->table, name, TRUE);
    g_assert_nonnull(folder);
    GtkWidget *open = find_control(gtk_widget_get_parent(folder), "Open folder", TRUE);
    g_assert_nonnull(open);
    g_signal_emit_by_name(open, "clicked");
    wait_reader(v);
}

static void check_folder_payloads(struct catalog_view *v, const char *chosen)
{
    /* The fixture moved photo-299 to renamed-photo. Supply the rest of the
     * folder so only placements outside it fail the full archive check. */
    g_autoptr(GPtrArray) written = g_ptr_array_new_with_free_func(g_free);
    for (int i = 0; i < 299; ++i) {
        g_autofree char *leaf = g_strdup_printf("photo-%03d", i);
        g_autofree char *bytes = g_strdup_printf("%d", i);
        char *path = g_build_filename(chosen, leaf, NULL);
        g_ptr_array_add(written, path);
        g_assert_true(g_file_set_contents(path, bytes, -1, NULL));
    }

    reader_click(v, "Archive index");
    g_assert_null(find_control(v->body, "Check folder bytes", TRUE));
    open_reader_folder(v, "Blank");
    g_assert_null(find_control(v->body, "Check folder bytes", TRUE));
    reader_click(v, "Up");
    reader_click(v, "Pictures");
    open_reader_folder(v, "Chosen");
    reader_scroll(v, v->table);
    reader_click(v, "photo-125");
    reader_click(v, "Check folder bytes");
    g_assert_cmpuint(v->offset, ==, 100);
    g_assert_nonnull(find_control(v->payload_result, "Last byte check", FALSE));
    g_assert_nonnull(find_control(v->payload_result, "Pictures/Chosen", FALSE));
    g_assert_nonnull(find_control(v->payload_result, "300", FALSE));
    g_assert_null(find_control(v->payload_result, "Entire archive", FALSE));

    reader_click(v, "Check all file bytes");
    g_assert_nonnull(find_control(v->payload_result, "Entire archive", FALSE));
    g_assert_nonnull(find_control(v->payload_result, "3", FALSE));
    g_assert_null(find_control(v->payload_result, "Pictures/Chosen", FALSE));
    reader_click(v, "Up");
    reader_click(v, "Check folder bytes");
    g_assert_nonnull(find_control(v->payload_result, "Last byte check needs attention", FALSE));
    g_assert_nonnull(find_control(v->payload_result, "Pictures", FALSE));
    g_assert_nonnull(find_control(v->payload_result, "300", FALSE));
    g_assert_nonnull(find_control(v->payload_result, "1", FALSE));
    reader_click(v, "Inspect first failure");
    g_assert_cmpstr(v->item, ==, "Pictures/100%25.jpg");
    g_assert_nonnull(find_control(v->properties, "Pictures/100%.jpg", FALSE));
    for (guint i = 0; i < written->len; ++i)
        g_assert_cmpint(g_remove(written->pdata[i]), ==, 0);
}

static void check_live_payload(struct catalog_view *v, const char *ledger)
{
    reader_click(v, "Check this file's bytes");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "archive root first"));
    g_autofree char *archive_dir = g_dir_make_tmp("ccurate-reader-XXXXXX", NULL);
    g_assert_nonnull(archive_dir);
    g_autofree char *control = g_build_filename(archive_dir, ".ccurate", NULL);
    g_autofree char *active = g_build_filename(control, "archive.ccr", NULL);
    g_autofree char *pictures = g_build_filename(archive_dir, "Pictures", NULL);
    g_autofree char *chosen = g_build_filename(pictures, "Chosen", NULL);
    g_autofree char *item = g_build_filename(chosen, "renamed-photo", NULL);
    g_assert_cmpint(g_mkdir(control, 0700), ==, 0);
    g_assert_cmpint(g_mkdir_with_parents(chosen, 0700), ==, 0);
    g_autofree char *contents = NULL;
    gsize length = 0;
    g_assert_true(g_file_get_contents(ledger, &contents, &length, NULL));
    g_assert_true(g_file_set_contents(active, contents, length, NULL));
    g_assert_true(g_file_set_contents(item, "299", 3, NULL));
    gtk_editable_set_text(GTK_EDITABLE(v->archive_root), archive_dir);
    g_assert_nonnull(v->relocate);
    reader_click(v, "Relocate this file");
    g_assert_true(gtk_expander_get_expanded(GTK_EXPANDER(v->relocate)));
    g_assert_false(gtk_widget_get_sensitive(find_control(v->relocate,
                                                        "Move file and update ledger", TRUE)));
    g_assert_nonnull(v->restore);
    GtkWidget *restore_form = gtk_expander_get_child(GTK_EXPANDER(v->restore));
    GtkWidget *execute_restore = find_control(restore_form, "Restore and verify", TRUE);
    g_assert_nonnull(execute_restore);
    g_assert_false(gtk_widget_get_sensitive(execute_restore));
    g_autofree char *restore_result = g_strdup_printf("files\t1\r\nreview\t%064d\r\n", 1);
    cc_win_restore_result(v->restore, restore_result, TRUE, TRUE);
    g_assert_true(gtk_widget_get_sensitive(execute_restore));
    gtk_editable_set_text(GTK_EDITABLE(v->archive_root), "");
    g_assert_false(gtk_widget_get_sensitive(execute_restore));
    gtk_editable_set_text(GTK_EDITABLE(v->archive_root), archive_dir);
    reader_click(v, "Check this file's bytes");
    g_assert_nonnull(find_control(v->payload_result, "Last byte check", FALSE));
    g_assert_nonnull(find_control(v->payload_result, "Pictures/Chosen/renamed-photo", FALSE));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "Metadata and originals"));
    g_assert_false(audit_times(v));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->payload_times), TRUE);
    g_assert_true(audit_times(v));
    g_assert_null(gtk_widget_get_first_child(v->payload_result));
    payload_report(v, "matched\t1\r\n", TRUE);
    g_assert_nonnull(find_control(v->payload_result, "Last byte and time check", FALSE));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->payload_times), FALSE);
    g_assert_null(gtk_widget_get_first_child(v->payload_result));
    g_assert_true(g_file_set_contents(item, "298", 3, NULL));
    reader_click(v, "Check this file's bytes");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "Different SHA-512"));
    g_assert_null(find_control(v->payload_result, "Last byte check", FALSE));
    reader_click(v, "Check all file bytes");
    g_assert_nonnull(find_control(v->payload_result, "303", FALSE));
    reader_click(v, "Inspect first failure");
    g_assert_nonnull(find_control(v->properties, "Recorded archive placement", FALSE));
    g_assert_true(g_file_set_contents(item, "299", 3, NULL));
    check_folder_payloads(v, chosen);
    reader_click(v, "Recheck plan bytes");
    g_assert_nonnull(find_control(v->table, "Live comparison", FALSE));
    g_assert_nonnull(find_control(v->properties, "Live bytes and names only. Metadata not checked.", FALSE));
    g_assert_nonnull(find_control(v->properties, "missing", FALSE));
    /* Scrolling a completed live result does not open the archive again. */
    g_assert_cmpint(g_remove(active), ==, 0);
    reader_scroll(v, v->table);
    g_assert_nonnull(find_control(v->table, "Pictures/Chosen/photo-125", TRUE));
    g_assert_true(g_file_set_contents(active, contents, length, NULL));
    g_assert_cmpuint(v->offset, ==, 100);
    gtk_editable_set_text(GTK_EDITABLE(v->archive_root), "");
    g_assert_null(gtk_widget_get_first_child(v->payload_result));
    g_assert_null(v->project_publication);
    g_assert_null(gtk_widget_get_first_child(v->table));
    g_assert_cmpint(g_remove(item), ==, 0);
    g_assert_cmpint(g_rmdir(chosen), ==, 0);
    g_assert_cmpint(g_rmdir(pictures), ==, 0);
    g_assert_cmpint(g_remove(active), ==, 0);
    g_assert_cmpint(g_rmdir(control), ==, 0);
    g_assert_cmpint(g_rmdir(archive_dir), ==, 0);
}

static GtkWidget *pair_control(GtkWidget *widget)
{
    if (GTK_IS_BUTTON(widget) && g_object_get_data(G_OBJECT(widget), "comparison"))
        return widget;
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *button = pair_control(child);
        if (button)
            return button;
    }
    return NULL;
}

static void check_reader_usage_scroll(struct catalog_view *v)
{
    GtkWidget *first = find_control(v->body, "photo-100", TRUE);
    g_assert_nonnull(first);
    GtkWidget *frame = gtk_widget_get_ancestor(first, GTK_TYPE_SCROLLED_WINDOW);
    g_assert_nonnull(frame);
    GtkWidget *content = gtk_widget_get_parent(frame);
    while (content && !g_object_get_data(G_OBJECT(content), "usage-canvas"))
        content = gtk_widget_get_parent(content);
    g_assert_nonnull(content);
    g_autoptr(GtkWidget) canvas = g_object_ref(g_object_get_data(G_OBJECT(content), "usage-canvas"));
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    g_assert_null(find_control(content, "Next", TRUE));
    g_assert_null(find_control(content, "Previous", TRUE));
    gint64 end = g_get_monotonic_time() + 30 * G_TIME_SPAN_SECOND;
    /* 300 photos, ordered by descending byte length then ascending name. */
    for (guint i = 0; i < 2; ++i) {
        const char *target = i ? "photo-100" : "photo-009";
        do {
            g_assert_true(g_get_monotonic_time() < end);
            gtk_adjustment_set_value(vertical, i ? 0 : gtk_adjustment_get_upper(vertical));
            if (!g_main_context_iteration(NULL, FALSE))
                g_usleep(2000);
            g_assert_true(g_object_get_data(G_OBJECT(content), "usage-canvas") == canvas);
        } while (!find_control(frame, target, TRUE) || v->child);
        g_assert_nonnull(find_control(content, "790 logical bytes    =    790 distinct    +    "
                                              "0 repeated    +    0 unverified", FALSE));
    }
}

static void check_compare(struct catalog_view *v, const char *file)
{
    g_autofree char *dir = g_path_get_dirname(file);
    g_autofree char *other = g_build_filename(dir, "other.cci", NULL);
    g_autofree char *saved = g_build_filename(dir, "offline.ccp", NULL);
    reader_click(v, "Add to comparison");
    gtk_editable_set_text(GTK_EDITABLE(v->entry), other);
    reader_click(v, "Open catalog");
    reader_click(v, "Add to comparison");
    gtk_editable_set_text(GTK_EDITABLE(v->entry), saved);
    reader_click(v, "Open project");
    reader_click(v, "Use saved plan in comparison");
    reader_click(v, "Compare sources");
    g_assert_nonnull(find_control(v->body, "Compare · 2 sources    /    Saved approved project · 2 sources", FALSE));
    g_assert_nonnull(find_control(v->body, "Pair matrix    /    Select a cell to inspect shared files", FALSE));
    g_assert_nonnull(find_control(v->body, "Exact source combinations    /    Checked sources", FALSE));
    GtkWidget *cell = pair_control(v->body);
    g_assert_nonnull(cell);
    g_signal_emit_by_name(cell, "clicked");
    wait_reader(v);
    g_assert_nonnull(find_control(v->body, "Matching files", FALSE));
    reader_click(v, "Back to overlap");
    reader_click(v, "Only these two");
    g_assert_nonnull(find_control(v->body, "Matching files", FALSE));
    reader_click(v, "Alias.bin");
    g_assert_nonnull(find_control(v->body, "3 paths   ·   2 sources", FALSE));
    g_assert_nonnull(find_control(v->body, "other", FALSE));
    reader_click(v, "Back to groups");
    reader_click(v, "Back to overlap");
    reader_click(v, "All verified groups");
    GtkWidget *first_result = find_control(v->body, "Matching files", FALSE);
    g_assert_nonnull(first_result);
    reader_scroll(v, v->body);
    g_assert_true(find_control(v->body, "Matching files", FALSE) == first_result);
    GtkWidget *find = find_control(v->body, "Search catalogs", TRUE);
    g_assert_nonnull(find);
    GtkEditable *expression = g_object_get_data(G_OBJECT(find), "expression");
    GtkDropDown *mode = g_object_get_data(G_OBJECT(find), "mode");
    gtk_editable_set_text(expression, "? sources:2");
    reader_click(v, "Search catalogs");
    g_assert_nonnull(find_control(v->body, "3 results", FALSE));
    reader_click(v, "other");
    g_assert_nonnull(find_control(v->body, "3 paths   ·   2 sources", FALSE));
    reader_click(v, "Back to search");
    g_assert_nonnull(find_control(v->body, "3 results", FALSE));
    gtk_drop_down_set_selected(mode, 1);
    reader_click(v, "Search catalogs");
    g_assert_nonnull(find_control(v->body, "1 result", FALSE));
    g_assert_nonnull(find_control(v->body, "Alias.bin", TRUE));
    gtk_editable_set_text(expression, "other");
    reader_click(v, "Search catalogs");
    g_assert_nonnull(find_control(v->body, "other", TRUE));
    gtk_drop_down_set_selected(mode, 0);
    gtk_editable_set_text(expression, "photo-");
    reader_click(v, "Search catalogs");
    gtk_editable_set_text(expression, "? format:png");
    reader_scroll(v, v->body);
    g_assert_nonnull(find_control(v->body, "300 results", FALSE));
    g_assert_nonnull(find_control(v->body, "dir/photo-101", TRUE));
    reader_click(v, "Search catalogs");
    g_assert_nonnull(find_control(v->body, "Malformed or truncated embedded fields.", FALSE));
    gtk_editable_set_text(expression, "");
    gtk_drop_down_set_selected(mode, 2);
    reader_click(v, "Search catalogs");
    g_assert_nonnull(find_control(v->body, "0 results", FALSE));
    reader_click(v, "Disk Usage");
    g_assert_nonnull(find_control(v->body, "Disk Usage · Saved plan coverage", FALSE));
    reader_click(v, "Treemap");
    reader_click(v, "Łąka/");
    reader_click(v, "Rings");
    reader_click(v, "Alias.bin");
    g_assert_nonnull(find_control(v->body, "3 paths   ·   2 sources", FALSE));
    reader_click(v, "Back to Disk Usage");
    reader_click(v, "dir/");
    check_reader_usage_scroll(v);
    reader_click(v, "Up one level");
    reader_click(v, "Size by files");
    g_assert_nonnull(find_control(v->body, "Size by bytes", TRUE));
    reader_click(v, "Saved plan usage");
    reader_click(v, "Pictures/");
    reader_click(v, "100%.jpg");
    g_assert_nonnull(find_control(v->body, "Saved project origins", FALSE));
    g_assert_nonnull(find_control(v->body, "3 recorded origins", FALSE));
    reader_click(v, "Back to Disk Usage");
    reader_click(v, "Remove source");
    g_assert_null(find_control(v->body, "Matching files", FALSE));
    reader_click(v, "Search catalogs");
    g_assert_nonnull(find_control(v->body,
        "Partial project. Counts and matches cover 1 of 2 sources.", FALSE));
    reader_click(v, "Compare sources");
    g_assert_nonnull(find_control(v->body, "Compare · 1 source    /    Saved approved project · 2 sources", FALSE));
    reader_click(v, "Remove plan");
    reader_click(v, "Compare sources");
    g_assert_nonnull(find_control(v->body, "Compare · 1 source    /    No plan selected", FALSE));
    reader_click(v, "Remove source");
    g_assert_cmpuint(v->draft_sources->len, ==, 0);
    gtk_editable_set_text(GTK_EDITABLE(v->entry), file);
    reader_click(v, "Open catalog");
}

static GtkWidget *copy_entry(GtkWidget *box, const char *placeholder)
{
    if (GTK_IS_ENTRY(box) &&
        !g_strcmp0(gtk_entry_get_placeholder_text(GTK_ENTRY(box)), placeholder))
        return box;
    for (GtkWidget *child = gtk_widget_get_first_child(box); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *found = copy_entry(child, placeholder);
        if (found)
            return found;
    }
    return NULL;
}

static void record_copy_request(gpointer data, const char *const *args, gboolean reviewed)
{
    guint *calls = data;
    g_assert_cmpstr(args[1], ==, reviewed ? "execute-copy" : "review-copy");
    g_assert_cmpstr(args[2], ==, "approved.ccp");
    g_assert_cmpstr(args[3], ==, "opened project");
    g_assert_cmpstr(args[4], ==, g_get_tmp_dir());
    g_assert_cmpstr(args[5], ==, "-");
    size_t i = 6;
    if (reviewed) {
        g_assert_cmpuint(strlen(args[i]), ==, 64);
        ++i;
    }
    g_assert_cmpstr(args[i], ==, "--source");
    g_assert_cmpstr(args[i + 1], ==, "a.cci");
    g_assert_cmpstr(args[i + 2], ==, "opened source");
    g_assert_cmpstr(args[i + 3], ==, "-");
    g_assert_null(args[i + 4]);
    ++*calls;
}

static void check_copy_panel(void)
{
    guint calls = 0;
    GtkWidget *parent = g_object_ref_sink(column(NULL, 0));
    GtkWidget *panel = cc_win_copy_form(parent, "reader", "approved.ccp", "opened project",
                                        FALSE, record_copy_request, &calls);
    cc_win_copy_source(panel, "a.cci", "opened source");
    GtkWidget *form = gtk_expander_get_child(GTK_EXPANDER(panel));
    GtkWidget *start = find_control(form, "Start copy", TRUE);
    GtkWidget *review = find_control(form, "Review copy", TRUE);
    GtkWidget *target = copy_entry(form, "Local archive target");
    g_assert_nonnull(target);
    g_assert_nonnull(start);
    g_assert_nonnull(review);
    g_assert_false(gtk_widget_get_sensitive(start));
    gtk_editable_set_text(GTK_EDITABLE(target), g_get_tmp_dir());
    g_signal_emit_by_name(review, "clicked");
    g_assert_cmpuint(calls, ==, 1);
    g_autofree char *reply = g_strdup_printf("placements\t4\r\nreview\t%064d\r\n", 1);
    cc_win_copy_result(panel, reply, TRUE, TRUE);
    g_assert_true(gtk_widget_get_sensitive(start));
    gtk_editable_set_text(GTK_EDITABLE(target), "");
    g_assert_false(gtk_widget_get_sensitive(start));
    gtk_editable_set_text(GTK_EDITABLE(target), g_get_tmp_dir());
    g_signal_emit_by_name(review, "clicked");
    cc_win_copy_result(panel, reply, TRUE, TRUE);
    g_signal_emit_by_name(start, "clicked");
    g_assert_cmpuint(calls, ==, 3);
    g_assert_false(gtk_widget_get_sensitive(start));
    cc_win_copy_result(panel, "completed\t3\r\nwaiting\t1\r\n", FALSE, FALSE);
    g_assert_false(gtk_widget_get_sensitive(start));
    g_signal_emit_by_name(start, "clicked");
    g_assert_cmpuint(calls, ==, 3);
    g_object_unref(parent);
}

static void record_relocation(gpointer data, const char *archive_path, const char *from, const char *to,
                              const char *ticket)
{
    guint *calls = data;
    g_assert_cmpstr(archive_path, ==, g_get_tmp_dir());
    g_assert_cmpstr(from, ==, "Pictures/100%25.jpg");
    g_assert_cmpstr(to, ==, "New%20folder/100%25.jpg");
    if (ticket) {
        g_assert_cmpuint(strlen(ticket), ==, 64);
        g_assert_cmpuint(*calls, ==, 4);
    }
    ++*calls;
}

static void check_relocation_panel(void)
{
    guint calls = 0;
    GtkWidget *parent = g_object_ref_sink(column(NULL, 0));
    GtkWidget *archive_path = input(parent, "Archive root", "");
    GtkWidget *panel = cc_win_relocate_form(parent, archive_path, record_relocation, &calls);
    GtkWidget *form = gtk_expander_get_child(GTK_EXPANDER(panel));
    GtkWidget *start = find_control(form, "Move file and update ledger", TRUE);
    GtkWidget *review = find_control(form, "Review relocation", TRUE);
    GtkWidget *target = copy_entry(form, "New path, e.g. Trips/day.jpg");
    g_assert_nonnull(start);
    g_assert_nonnull(review);
    g_assert_nonnull(target);
    cc_win_relocate_prefill(panel, "Pictures/100%25.jpg");
    gtk_editable_set_text(GTK_EDITABLE(target), "New folder/100%.jpg");
    g_assert_cmpuint(calls, ==, 0);
    g_signal_emit_by_name(review, "clicked");
    g_assert_cmpuint(calls, ==, 0);
    gtk_editable_set_text(GTK_EDITABLE(archive_path), g_get_tmp_dir());
    g_signal_emit_by_name(review, "clicked");
    g_assert_cmpuint(calls, ==, 1);
    g_assert_false(cc_win_relocate_result(panel, "review\t123", TRUE, TRUE));
    g_assert_false(gtk_widget_get_sensitive(start));
    g_autofree char *move = g_strdup_printf("action\tmove\r\nbytes\t3\r\nreview\t%064d\r\n", 1);
    g_signal_emit_by_name(review, "clicked");
    g_assert_true(cc_win_relocate_result(panel, move, TRUE, TRUE));
    g_assert_true(gtk_widget_get_sensitive(start));
    gtk_editable_set_text(GTK_EDITABLE(archive_path), "");
    g_assert_false(gtk_widget_get_sensitive(start));
    gtk_editable_set_text(GTK_EDITABLE(archive_path), g_get_tmp_dir());
    g_signal_emit_by_name(review, "clicked");
    gtk_editable_set_text(GTK_EDITABLE(target), "Edited");
    g_assert_false(cc_win_relocate_result(panel, move, TRUE, TRUE));
    gtk_editable_set_text(GTK_EDITABLE(target), "New folder/100%.jpg");
    g_signal_emit_by_name(review, "clicked");
    g_autofree char *recover = g_strdup_printf("action\trecover\nbytes\t3\nreview\t%064d\n", 2);
    g_assert_true(cc_win_relocate_result(panel, recover, TRUE, TRUE));
    g_assert_true(start == find_control(form, "Recover ledger record", TRUE));
    g_signal_emit_by_name(start, "clicked");
    g_assert_cmpuint(calls, ==, 5);
    g_assert_false(gtk_widget_get_sensitive(start));
    g_signal_emit_by_name(start, "clicked");
    g_assert_cmpuint(calls, ==, 5);
    g_object_unref(parent);
}

int main(int argc, char **argv)
{
    g_assert_cmpint(argc, ==, 2);
    gtk_init();
    check_copy_panel();
    check_relocation_panel();
    struct desk d = {0};
    d.window = gtk_window_new();
    d.home = column(NULL, 0);
    gtk_window_set_child(GTK_WINDOW(d.window), d.home);
    gtk_window_set_default_size(GTK_WINDOW(d.window), 1200, 800);
    win_catalog_home(&d);
    gtk_window_present(GTK_WINDOW(d.window));
    struct catalog_view *v = g_object_get_data(G_OBJECT(d.home), "catalog-view");
    g_autofree char *file = g_canonicalize_filename(argv[1], NULL);
    gtk_editable_set_text(GTK_EDITABLE(v->entry), file);
    reader_click(v, "Open catalog");
    g_assert_nonnull(find_control(v->summary, "Łąka", FALSE));
    check_compare(v, file);
    g_assert_false(gtk_widget_get_sensitive(v->refresh));
    reader_click(v, "Needs attention");
    g_assert_nonnull(find_control(v->table, "Malformed or truncated embedded fields.", FALSE));
    reader_click(v, "alias.bin");
    g_assert_nonnull(find_control(v->properties, "SHA-512", FALSE));
    g_assert_nonnull(find_control(v->properties, "Copy SHA-512", TRUE));
    g_autofree char *digest =
        g_compute_checksum_for_string(G_CHECKSUM_SHA512, "\x89PNG\r\n\x1a\ncase matters", -1);
    GtkWidget *checksum = find_control(v->properties, digest, FALSE);
    g_assert_nonnull(checksum);
    g_assert_true(gtk_label_get_selectable(GTK_LABEL(checksum)));
    g_assert_true(gtk_label_get_wrap(GTK_LABEL(checksum)));
    g_assert_cmpint(gtk_label_get_ellipsize(GTK_LABEL(checksum)), ==, PANGO_ELLIPSIZE_NONE);
    /* Simulate a Windows issue page on either platform. The filename
     * is displayed decoded and kept byte-exact for the reader. */
    v->can_refresh = v->can_reuse = TRUE;
    char *issues[] = {"page\t1\t0", "issue\talbum/50%25\t5\tLocked\t\t", NULL};
    issue_page(v, NULL, v->table, issues, 1);
    reader_click(v, "Retry this file");
    g_assert_cmpstr(v->retry_path, ==, "album/50%25");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->review)), "album/50%"));
    g_assert_false(gtk_widget_get_visible(v->incremental));
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(v->confirm)), ==, "Review file retry");
    char *retry_review[] = {"File\talbum/50%25", "review\tbinding", NULL};
    show_refresh(v, retry_review);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(v->confirm)), ==, "Confirm file retry");
    gtk_editable_set_text(GTK_EDITABLE(v->new_catalog), "unused");
    g_assert_null(v->ticket);
    g_assert_cmpstr(v->retry_path, ==, "album/50%25");
    reader_click(v, "Check full scope instead");
    g_assert_null(v->retry_path);
    g_assert_true(gtk_widget_get_visible(v->incremental));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->incremental), FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->refresh), FALSE);
    gtk_expander_set_expanded(GTK_EXPANDER(v->scan), FALSE);
    v->can_refresh = v->can_reuse = FALSE;
    reader_click(v, "Root");
    /* An isolated preview tests invalidation on either platform. */
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->refresh), TRUE);
    g_assert_false(gtk_widget_get_visible(v->tree_scroll));
    g_assert_true(gtk_widget_get_visible(v->incremental));
    g_assert_false(gtk_check_button_get_active(GTK_CHECK_BUTTON(v->incremental)));
    char *review[] = {"Exclude\tskip", "review\tbinding", NULL};
    show_refresh(v, review);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->review)), "skip"));
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(v->confirm)), ==, "Confirm refresh");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->incremental), TRUE);
    g_assert_null(v->ticket);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(v->confirm)), ==, "Review refresh");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->incremental), FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->refresh), FALSE);
    g_assert_nonnull(find_control(v->summary, "skip", FALSE));
    reader_click(v, "Verify catalog");
    g_assert_true(g_str_has_prefix(gtk_label_get_text(GTK_LABEL(v->status)), "Catalog verified"));
    gtk_editable_set_text(GTK_EDITABLE(v->term), "photo-");
    reader_click(v, "Find paths");
    reader_scroll(v, v->table);
    reader_click(v, "dir/photo-125");
    reader_click(v, "Repeated files");
    g_assert_nonnull(find_control(v->table, "Alias.bin", TRUE));
    reader_click(v, "Root");
    reader_click(v, "Alias.bin");
    g_assert_nonnull(find_control(v->properties, "SHA-512", FALSE));
    g_assert_nonnull(find_control(v->properties, "Preview image or text", TRUE));
    g_assert_null(find_control(v->properties, "Dismiss results", TRUE));
    g_assert_null(find_control(v->properties, "Run similarity", TRUE));
#ifndef G_OS_WIN32
    if (g_getenv("CC_TEST_READER_MEDIA"))
#endif
    {
        reader_click(v, "Run metadata quality");
        g_assert_nonnull(find_control(v->properties, "Dismiss results", TRUE));
        reader_click(v, "Dismiss results");
        g_assert_null(find_control(v->properties, "Dismiss results", TRUE));
    }
    reader_click(v, "Known locations");
    reader_click(v, "Family/Żaba:2026.jpg");
    g_assert_nonnull(find_control(v->properties, "Family/Żaba:2026.jpg", FALSE));
    reader_click(v, "Root");
    reader_click(v, "Linux-%FF-%09-%0A-%25");
    g_autofree char *draft_dir = g_dir_make_tmp("ccurate-draft-XXXXXX", NULL);
    g_assert_nonnull(draft_dir);
    g_autofree char *draft = g_build_filename(draft_dir, "new.ccp", NULL);
    reader_click(v, "Add to new draft");
    g_assert_true(gtk_expander_get_expanded(GTK_EXPANDER(v->draft)));
    reader_click(v, "Remove choice");
    reader_click(v, "Detach from draft");
    g_assert_cmpuint(v->draft_sources->len, ==, 0);
    reader_click(v, "Attach open catalog");
    reader_click(v, "Add to new draft");
    reader_click(v, "Alias.bin");
    reader_click(v, "Add to new draft");
    GtkWidget *panel = find_control(v->properties, "Project decisions", FALSE);
    g_assert_nonnull(panel);
    GtkWidget *expander = gtk_widget_get_ancestor(panel, GTK_TYPE_EXPANDER);
    gtk_expander_set_expanded(GTK_EXPANDER(expander), TRUE);
    reader_click(v, "Apply to draft");
    reader_click(v, "Remove decision");
    reader_click(v, "Apply to draft");
    GtkWidget *apply = find_control(v->properties, "Apply to draft", TRUE);
    GtkWidget *decision_kind = g_object_get_data(G_OBJECT(apply), "decision");
    GtkWidget *label_input = g_object_get_data(G_OBJECT(apply), "label-entry");
    gtk_drop_down_set_selected(GTK_DROP_DOWN(decision_kind), 4);
    gtk_editable_set_text(GTK_EDITABLE(label_input), "Travel group");
    reader_click(v, "Apply to draft");
    gtk_drop_down_set_selected(GTK_DROP_DOWN(v->draft_goal), 2);
    gtk_editable_set_text(GTK_EDITABLE(v->draft_name), "New draft");
    gtk_editable_set_text(GTK_EDITABLE(v->draft_notes), "Draft notes");
    gtk_editable_set_text(GTK_EDITABLE(v->draft_folder), "New folder");
    reader_click(v, "Add virtual folder");
    gtk_editable_set_text(GTK_EDITABLE(v->draft_file), draft);
    reader_click(v, "Review draft");
    g_assert_true(v->draft_ready);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->draft_totals)), "3 placements"));
    gtk_editable_set_text(GTK_EDITABLE(v->draft_name), "Revised title");
    g_assert_false(v->draft_ready);
    reader_click(v, "Review draft");
    reader_click(v, "Create draft");
    g_assert_true(v->project);
    g_assert_nonnull(find_control(v->summary, "Revised title", FALSE));
    g_assert_nonnull(find_control(v->summary, "draft", FALSE));
    g_assert_nonnull(find_control(v->summary, "subset", FALSE));
    reader_click(v, "Decisions");
    g_assert_nonnull(find_control(v->table, "Travel group", FALSE));
    g_assert_nonnull(find_control(v->table, "review", FALSE));
    reader_click(v, "Virtual output");
    g_assert_cmpuint(v->draft_sources->len, ==, 0);
    reader_click(v, "Verify project");
    reader_click(v, "Linux-%FF-%09-%0A-%25");
    g_autofree char *prior_draft = g_strdup(v->token);
    reader_click(v, "Continue open draft");
    reader_click(v, "Use this catalog path");
    reader_click(v, "Virtual output");
    reader_click(v, "Alias.bin");
    g_autofree char *unused_project = g_build_filename(draft_dir, "unused_project.ccp", NULL);
    gtk_editable_set_text(GTK_EDITABLE(v->draft_file), unused_project);
    reader_click(v, "Review catalog change");
    g_assert_null(v->change_token);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "different publication"));
    reader_click(v, "Review changed file");
    g_assert_null(v->change_token);
    g_assert_false(g_file_test(unused_project, G_FILE_TEST_EXISTS));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "still has the planned content"));
    reader_click(v, "Compare metadata origins");
    g_assert_nonnull(find_control(v->table, "chosen", FALSE));
    reader_click(v, "Use this metadata");
    g_assert_cmpuint(v->draft_preferences->len, ==, 1);
    reader_click(v, "Remove preference");
    g_assert_cmpuint(v->draft_preferences->len, ==, 0);
    reader_click(v, "Omit from new draft");
    reader_click(v, "Undo choice");
    g_assert_cmpuint(v->draft_edits->len, ==, 0);
    reader_click(v, "Omit from new draft");
    g_autofree char *continued = g_build_filename(draft_dir, "continued.ccp", NULL);
    gtk_editable_set_text(GTK_EDITABLE(v->draft_file), continued);
    reader_click(v, "Validate for approval");
    g_assert_null(v->approval_token);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "Save the changes"));
    reader_click(v, "Review draft");
    g_assert_true(v->draft_ready);
    reader_click(v, "Create draft");
    g_assert_cmpstr(v->token, !=, prior_draft);
    g_assert_null(find_control(v->table, "Alias.bin", TRUE));
    g_assert_nonnull(find_control(v->table, "New folder", TRUE));
    g_assert_nonnull(find_control(v->summary, "Draft notes", FALSE));
    reader_click(v, "Linux-%FF-%09-%0A-%25");
    reader_click(v, "Continue open draft");
    reader_click(v, "Use this catalog path");
    reader_click(v, "Undo saved edit");
    g_assert_cmpint(v->draft_steps, ==, -1);
    g_autofree char *approved = g_build_filename(draft_dir, "approved.ccp", NULL);
    gtk_editable_set_text(GTK_EDITABLE(v->draft_file), approved);
    reader_click(v, "Review draft");
    g_assert_true(v->draft_ready);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->draft_totals)), "Restore"));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->draft_totals)), "Alias.bin"));
    reader_click(v, "Redo saved edit");
    g_assert_cmpint(v->draft_steps, ==, 0);
    g_assert_false(v->draft_ready);
    reader_click(v, "Validate for approval");
    g_assert_nonnull(v->approval_token);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->draft_totals)), "2 ready"));
    gtk_editable_set_text(GTK_EDITABLE(v->draft_notes), "Unsaved");
    g_assert_null(v->approval_token);
    gtk_editable_set_text(GTK_EDITABLE(v->draft_notes), "");
    reader_click(v, "Validate for approval");
    g_assert_nonnull(v->approval_token);
    reader_click(v, "Approve as new file");
    g_assert_nonnull(find_control(v->summary, "approved", FALSE));
    g_assert_null(find_control(v->summary, "Continue open draft", TRUE));
    reader_click(v, "Verify project");
    gtk_editable_set_text(GTK_EDITABLE(v->entry), draft);
    reader_click(v, "Open project");
    g_assert_cmpstr(v->token, ==, prior_draft);
    reader_click(v, "Alias.bin");
    g_assert_cmpint(g_remove(approved), ==, 0);
    g_assert_cmpint(g_remove(continued), ==, 0);
    g_assert_cmpint(g_remove(draft), ==, 0);
    g_assert_cmpint(g_rmdir(draft_dir), ==, 0);
    gtk_editable_set_text(GTK_EDITABLE(v->entry), file);
    reader_click(v, "Open catalog");
    reader_click(v, "Linux-%FF-%09-%0A-%25");
    g_assert_nonnull(find_control(v->properties, "Linux-%FF-%09-%0A-%25", FALSE));
    open_reader_folder(v, "dir");
    reader_scroll(v, v->table);
    reader_click(v, "photo-125");
    g_assert_nonnull(find_control(v->properties, "dir/photo-125", FALSE));
    reader_scroll(v, v->table);
    reader_click(v, "photo-299");
    g_assert_nonnull(find_control(v->table, "photo-001", TRUE));
    reader_click(v, "Up");
    replace(&v->token, "previous-publication");
    reader_click(v, "Verify catalog");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "publication changed"));
    g_autofree char *folder = g_path_get_dirname(file);
    g_autofree char *project = g_build_filename(folder, "offline.ccp", NULL);
    gtk_editable_set_text(GTK_EDITABLE(v->entry), project);
    reader_click(v, "Open project");
    g_assert_nonnull(find_control(v->summary, "Read-only fixture", FALSE));
    g_assert_nonnull(find_control(v->summary, "approved", FALSE));
    g_assert_null(find_control(v->summary, "Continue open draft", TRUE));
    reader_click(v, "Verify project");
    g_assert_true(g_str_has_prefix(gtk_label_get_text(GTK_LABEL(v->status)), "Project verified"));
    gtk_editable_set_text(GTK_EDITABLE(v->term), "other");
    reader_click(v, "Find paths");
    g_assert_nonnull(find_control(v->table, "Pictures/100%.jpg", TRUE));
    reader_click(v, "Repeated files");
    g_assert_nonnull(find_control(v->table, "Pictures/100%.jpg", TRUE));
    reader_click(v, "Virtual output");
    reader_click(v, "Pictures");
    g_assert_null(find_control(v->body, "Check folder bytes", TRUE));
    reader_click(v, "100%.jpg");
    g_assert_nonnull(find_control(v->properties, "Family/Żaba:2026.jpg", FALSE));
    reader_click(v, "Recorded originals");
    g_assert_nonnull(find_control(v->table, "Alias.bin", FALSE));
    g_assert_nonnull(find_control(v->table, "other", FALSE));
    reader_click(v, "Back to folder");
    open_reader_folder(v, "Chosen");
    reader_scroll(v, v->table);
    reader_click(v, "photo-125");
    g_assert_nonnull(find_control(v->properties, "Pictures/Chosen/photo-125", FALSE));
    reader_click(v, "Source contributions");
    g_assert_nonnull(find_control(v->table, "Shared", FALSE));
    g_assert_nonnull(find_control(v->table, "Sole", FALSE));
    reader_click(v, "Decisions");
    g_assert_nonnull(find_control(v->table, "Summer", FALSE));
    reader_click(v, "Virtual output");
    reader_click(v, "Linux-%FF-%09-%0A-%25");
    g_assert_nonnull(find_control(v->properties, "original", FALSE));
    replace(&v->token, "previous-project");
    reader_click(v, "Verify project");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "publication changed"));
    g_autofree char *ledger = g_build_filename(folder, "offline.ccr", NULL);
    gtk_editable_set_text(GTK_EDITABLE(v->entry), ledger);
    reader_click(v, "Open ledger");
    g_assert_true(v->ledger && !v->project);
    g_assert_false(gtk_widget_get_sensitive(v->refresh));
    reader_click(v, "Verify ledger");
    g_assert_true(g_str_has_prefix(gtk_label_get_text(GTK_LABEL(v->status)), "Ledger verified"));
    gtk_editable_set_text(GTK_EDITABLE(v->approved_project), project);
    reader_click(v, "Compare saved plan");
    g_assert_nonnull(find_control(v->table, "Recorded comparison", FALSE));
    g_assert_nonnull(find_control(v->properties, "Ledger only. Live archive files were not checked.", FALSE));
    g_assert_nonnull(v->project_publication);
    g_assert_nonnull(find_control(v->table, "Pictures/Chosen/renamed-photo", TRUE));
    reader_click(v, "All placements");
    reader_scroll(v, v->table);
    g_assert_cmpuint(v->offset, ==, 100);
    reader_click(v, "Only issues");
    g_assert_cmpuint(v->offset, ==, 0);
    reader_click(v, "Pictures/Chosen/renamed-photo");
    g_assert_nonnull(find_control(v->properties, "Recorded archive placement", FALSE));
    reader_click(v, "Archive index");
    reader_click(v, "Pictures");
    reader_click(v, "Check folder bytes");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "archive root first"));
    reader_click(v, "100%.jpg");
    g_assert_nonnull(find_control(v->properties, "Recorded archive placement", FALSE));
    g_assert_nonnull(find_control(v->properties, "SHA-512", FALSE));
    g_assert_nonnull(find_control(v->properties, "Copy SHA-512", TRUE));
    reader_click(v, "Recorded originals");
    g_assert_nonnull(find_control(v->table, "Alias.bin", FALSE));
    g_assert_nonnull(find_control(v->table, "Family/Żaba:2026.jpg", FALSE));
    reader_click(v, "Recorded sources");
    g_assert_nonnull(find_control(v->table, "Supplied bytes", FALSE));
    reader_click(v, "Mapping history");
    g_assert_nonnull(find_control(v->table, "Pictures/Chosen/renamed-photo", FALSE));
    gtk_editable_set_text(GTK_EDITABLE(v->term), "renamed-photo");
    reader_click(v, "Find paths");
    g_assert_null(find_control(v->body, "Check folder bytes", TRUE));
    reader_click(v, "Pictures/Chosen/renamed-photo");
    check_live_payload(v, ledger);
    reader_click(v, "Repeated files");
    g_assert_nonnull(find_control(v->table, "Pictures/100%.jpg", TRUE));
    replace(&v->token, "previous-ledger");
    reader_click(v, "Verify ledger");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->status)), "publication changed"));
    gtk_expander_set_expanded(GTK_EXPANDER(v->scan), TRUE);
    g_autofree char *unused = g_build_filename(folder, "new-source.cci", NULL);
    gtk_editable_set_text(GTK_EDITABLE(v->root_path), folder);
    gtk_editable_set_text(GTK_EDITABLE(v->new_catalog), unused);
    gtk_editable_set_text(GTK_EDITABLE(v->name), "Camera");
    reader_click(v, "Review scan");
    g_assert_false(v->reviewed);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->whole), TRUE);
    reader_click(v, "Review scan");
    g_assert_true(v->reviewed);
    gtk_editable_set_text(GTK_EDITABLE(v->comment), "Trip");
    g_assert_false(v->reviewed);
#ifdef G_OS_WIN32
    reader_click(v, "Browse scope");
#else
    check_scope_window(v);
#endif
    GtkCheckButton *omit = g_hash_table_lookup(v->checks, "offline.ccp");
    g_assert_nonnull(omit);
    gtk_check_button_set_active(omit, FALSE);
    g_assert_cmpuint(g_hash_table_size(v->rules), ==, 1);
    reader_click(v, "Review scan");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->review)), "offline.ccp"));
#ifdef G_OS_WIN32
    g_autofree char *source = g_dir_make_tmp("ccurate-scan-XXXXXX", NULL);
    g_assert_nonnull(source);
    g_autofree char *photo = g_build_filename(source, "photo", NULL);
    g_autofree char *initial = g_strconcat(source, ".cci", NULL);
    g_autofree char *updated = g_strconcat(source, ".updated.cci", NULL);
    g_assert_true(g_file_set_contents(photo, "sample", -1, NULL));
    gtk_editable_set_text(GTK_EDITABLE(v->root_path), source);
    gtk_editable_set_text(GTK_EDITABLE(v->new_catalog), initial);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->whole), TRUE);
    reader_click(v, "Review scan");
    reader_click(v, "Confirm scan");
    g_assert_nonnull(find_control(v->table, "photo", TRUE));
    g_assert_true(gtk_widget_get_sensitive(v->refresh));
    reader_click(v, "Needs attention");
    g_assert_nonnull(find_control(v->table, "No unverified files or incomplete metadata recorded.", FALSE));
    g_autofree char *before = g_strdup(v->token);
    g_autofree char *base_project = g_strconcat(source, ".plan.ccp", NULL);
    g_autofree char *next_project = g_strconcat(source, ".next.ccp", NULL);
    g_autofree char *new_content = g_strconcat(source, ".replacement.ccp", NULL);
    reader_click(v, "Root");
    reader_click(v, "photo");
    reader_click(v, "Add to new draft");
    gtk_editable_set_text(GTK_EDITABLE(v->draft_name), "Windows draft");
    gtk_editable_set_text(GTK_EDITABLE(v->draft_file), base_project);
    reader_click(v, "Review draft");
    reader_click(v, "Create draft");
    reader_click(v, "Continue open draft");
    gtk_editable_set_text(GTK_EDITABLE(v->entry), initial);
    reader_click(v, "Open catalog");
    g_assert_true(g_file_set_contents(photo, "changed", -1, NULL));
    gtk_expander_set_expanded(GTK_EXPANDER(v->scan), TRUE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->refresh), TRUE);
    gtk_editable_set_text(GTK_EDITABLE(v->new_catalog), updated);
    reader_click(v, "Review refresh");
    reader_click(v, "Confirm refresh");
    g_assert_nonnull(find_control(v->table, "photo", TRUE));
    g_assert_cmpstr(v->file, ==, updated);
    g_assert_cmpstr(before, !=, v->token);
    reader_click(v, "Verify catalog");
    g_assert_true(g_str_has_prefix(gtk_label_get_text(GTK_LABEL(v->status)), "Catalog verified"));
    reader_click(v, "Attach open catalog");
    gtk_editable_set_text(GTK_EDITABLE(v->draft_file), next_project);
    reader_click(v, "Review catalog change");
    g_assert_nonnull(v->change_token);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->draft_totals)), "different bytes"));
    reader_click(v, "Save new catalog link");
    reader_click(v, "Continue open draft");
    reader_click(v, "Use this catalog path");
    reader_click(v, "Virtual output");
    reader_click(v, "photo");
    gtk_editable_set_text(GTK_EDITABLE(v->draft_file), new_content);
    reader_click(v, "Review changed file");
    g_assert_nonnull(v->change_token);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->draft_totals)), "new sha512"));
    reader_click(v, "Replace in new draft");
    g_assert_nonnull(find_control(v->summary, "draft", FALSE));
    reader_click(v, "photo");
    g_assert_nonnull(find_control(v->properties, "7", FALSE));
    g_assert_cmpint(g_remove(new_content), ==, 0);
    g_assert_cmpint(g_remove(next_project), ==, 0);
    g_assert_cmpint(g_remove(base_project), ==, 0);
    g_assert_cmpint(g_remove(updated), ==, 0);
    g_assert_cmpint(g_remove(initial), ==, 0);

    /* A writer prevented hashing. Confirm just that file once it closes.
     * Newly added live names stay out of the unchanged snapshot. */
    g_autofree char *unrelated = g_build_filename(source, "later", NULL);
    FILE *writer = g_fopen(photo, "r+b");
    g_assert_nonnull(writer);
    gtk_expander_set_expanded(GTK_EXPANDER(v->scan), TRUE);
    gtk_editable_set_text(GTK_EDITABLE(v->new_catalog), initial);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->whole), TRUE);
    reader_click(v, "Review scan");
    reader_click(v, "Confirm scan");
    g_assert_cmpint(fclose(writer), ==, 0);
    reader_click(v, "Needs attention");
    if (v->can_reuse) {
        g_assert_true(g_file_set_contents(unrelated, "added", -1, NULL));
        reader_click(v, "Retry this file");
        gtk_editable_set_text(GTK_EDITABLE(v->new_catalog), updated);
        reader_click(v, "Review file retry");
        g_assert_nonnull(v->ticket);
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->review)), "photo"));
        reader_click(v, "Confirm file retry");
        g_assert_cmpstr(v->file, ==, updated);
        g_assert_null(v->retry_path);
        g_assert_nonnull(find_control(v->table, "photo", TRUE));
        g_assert_null(find_control(v->table, "later", TRUE));
        reader_click(v, "Needs attention");
        g_assert_nonnull(find_control(v->table, "No unverified files or incomplete metadata recorded.", FALSE));
        g_assert_cmpint(g_remove(updated), ==, 0);
        g_assert_cmpint(g_remove(unrelated), ==, 0);
    }
    g_assert_cmpint(g_remove(initial), ==, 0);
    g_assert_cmpint(g_remove(photo), ==, 0);
    g_assert_cmpint(g_rmdir(source), ==, 0);
#endif
    gtk_window_destroy(GTK_WINDOW(d.window));
    g_print("Reader GTK catalogs, projects, ledger, search, comparisons, Disk Usage, decisions, "
            "scrolling, byte escapes and stale publication checks passed.\n");
    return 0;
}
