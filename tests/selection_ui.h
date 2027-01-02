#include "../engine/desktop/marks.h"

static void select_all_matches(struct page *p)
{
    GtkWidget *menu = g_object_get_data(G_OBJECT(p->actions), "selection");
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *all = find_widget(popover, "Mark all matching results", TRUE);
    g_assert_nonnull(all);
    g_signal_emit_by_name(all, "clicked");
    while (p->impact_pending || !p->table)
        pump("whole-result selection");
}

static void check_marked_preview(struct page *p, const char *count, const char *sample)
{
    GtkWidget *menu = g_object_get_data(G_OBJECT(p->review), "summary-anchor");
    g_assert_true(gtk_widget_get_visible(menu));
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    if (count) {
        while (!find_widget(popover, "Export jsonl", TRUE))
            pump("marked paths report");
        g_assert_nonnull(find_widget(popover, count, FALSE));
        g_assert_nonnull(find_widget(popover, sample, FALSE));
    } else {
        g_assert_nonnull(find_widget(popover, "Apply the current scope", FALSE));
        g_assert_null(find_widget(popover, "Export csv", TRUE));
    }
    gtk_menu_button_popdown(GTK_MENU_BUTTON(menu));
}

static GtkWidget *selection_action(struct page *p, const char *title)
{
    GtkWidget *menu = g_object_get_data(G_OBJECT(p->actions), "selection");
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *item = find_widget(popover, title, TRUE);
    g_assert_nonnull(item);
    return item;
}

/* Compare GTK's actual viewport to the marked keys. The scrolled window
 * also contains a horizontal scrollbar and the table retains extra rows. */
static guint visible_result_count(struct page *p, gboolean check_marks)
{
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(p->scroller));
    guint count = 0;
    for (GtkWidget *line = gtk_widget_get_first_child(p->table); line;
         line = gtk_widget_get_next_sibling(line)) {
        graphene_rect_t area;
        g_assert_true(gtk_widget_compute_bounds(line, viewport, &area));
        gboolean visible = area.origin.y + area.size.height > 0 &&
                           area.origin.y < gtk_widget_get_height(viewport);
        count += visible;
        if (check_marks) {
            GtkCheckButton *check = g_object_get_data(G_OBJECT(line), "mark-check");
            g_assert_cmpint(gtk_check_button_get_active(check), ==, visible);
        }
    }
    g_assert_cmpuint(count, >, 0);
    g_assert_cmpuint(count, <, CC_FILE_BATCH);
    return count;
}

static void check_visible_only(struct page *p)
{
    first_paint(p->table);
    GtkWidget *first = gtk_widget_get_first_child(p->table);
    GtkWidget *name = g_object_get_data(G_OBJECT(first), "name-button");
    g_signal_emit_by_name(name, "clicked");
    gtk_widget_grab_focus(name);
    first_paint(p->table);
    g_assert_true(cc_visible_selection(p));
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(p->scroller));
    graphene_rect_t area;
    g_assert_true(gtk_widget_compute_bounds(first, viewport, &area));
    double end = gtk_adjustment_get_value(y) + area.origin.y + area.size.height;
    gtk_adjustment_set_value(y, end - 1);
    first_paint(p->table);
    g_assert_true(cc_visible_selection(p));
    gtk_adjustment_set_value(y, end);
    first_paint(p->table);
    g_assert_true(first == gtk_widget_get_first_child(p->table));
    g_assert_false(cc_visible_selection(p));
    g_assert_true(action_key(first, GDK_KEY_Menu, 0));
    g_assert_false(GTK_IS_POPOVER(gtk_widget_get_last_child(first)));
    g_assert_true(browser_key(p, GDK_KEY_space, 0));
    g_assert_true(cc_shortcut_command(p->desk, p, "toggle-mark"));
    g_assert_true(g_hash_table_contains(p->marks, "future-000"));
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 101);
    guint visible = visible_result_count(p, FALSE);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 101 - visible);
    g_assert_true(cc_include_hidden(p));
    g_autofree char *hidden = g_strdup_printf(
        "101 marked · %u hidden included · 101 matches    /    Enter an output folder below",
        101 - visible);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(p->summary)), ==, hidden);
    GtkWidget *keep = find_widget(p->review, "Keep visible only", TRUE);
    g_signal_emit_by_name(keep, "clicked");
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, visible);
    g_assert_false(cc_include_hidden(p));
    g_assert_false(g_hash_table_contains(p->marks, "future-000"));
    g_assert_true(gtk_widget_get_first_child(p->table) == first);
    first_paint(p->table);
    g_assert_cmpuint(visible_result_count(p, TRUE), ==, visible);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 0);
    g_assert_true(cc_marks_ready(p));
    struct desk *d = p->desk;
    d->active = main_group;
    cc_statistics_open(p);
    struct page *stats = current(d, side_group);
    g_assert_cmpuint(g_hash_table_size(stats->marks), ==, visible);
    d->active = main_group;
    gtk_adjustment_set_value(y, end + area.size.height * 2);
    first_paint(p->table);
    first_paint(p->table);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 2);
    g_assert_cmpuint(stats->hidden_excluded, ==, 2);
    g_assert_cmpuint(g_hash_table_size(stats->marks), ==, visible - 2);
    close_tab(NULL, stats);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), "2 hidden"));
    g_assert_true(gtk_widget_get_visible(find_widget(p->review, "Include hidden", TRUE)));
    g_assert_false(cc_marks_ready(p));
    g_autoptr(GHashTable) retained = cc_visible_marks(p);
    g_assert_cmpuint(g_hash_table_size(retained), ==, visible - 2);
}

/* A real 520-row filter, two distant omissions, then a workspace round
 * trip. The recorded scope must not expand to a catalog-sized name list. */
static void check_large_marks(struct page *source)
{
    struct desk *d = source->desk;
    g_assert_true(cc_activate_tab(source));
    g_assert_true(split_at(d, d->active, split_right, NULL));
    struct page *p = current(d, d->active);
    g_assert_true(p != source && p->type == files);
    replace(&p->folder_filter, "large-");
    render(p);
    await_widget(p, "large-000", TRUE);
    select_all_matches(p);
    g_assert_nonnull(cc_whole_marks(p));
    g_assert_cmpuint(cc_whole_count(p), ==, 520);
    first_paint(p->table);
    first_paint(p->table);
    g_autofree char *hidden = g_strdup_printf("%u hidden", 520 - visible_result_count(p, FALSE));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), hidden));
    for (guint page = 0; page < 2; ++page) {
        p->offset = page ? 500 : 0;
        render(p);
        await_widget(p, page ? "large-500" : "large-000", TRUE);
        GtkWidget *line = gtk_widget_get_first_child(p->table);
        GtkCheckButton *check = g_object_get_data(G_OBJECT(line), "mark-check");
        g_assert_true(gtk_widget_is_sensitive(GTK_WIDGET(check)));
        g_assert_true(gtk_check_button_get_active(check));
        gtk_check_button_set_active(check, FALSE);
        g_assert_cmpuint(cc_whole_count(p), ==, 519 - page);
        g_assert_cmpuint(g_hash_table_size(p->marks), ==, 0);
    }
    g_autoptr(GKeyFile) key = g_key_file_new();
    save_marks(key, "scope", p);
    g_assert_true(g_key_file_has_key(key, "scope", "whole-scope", NULL));
    g_assert_false(g_key_file_has_key(key, "scope", "marks", NULL));
    cc_marks_reset(p);
    restore_marks(key, "scope", p);
    g_assert_true(cc_whole_valid(p));
    g_assert_false(cc_whole_active(p, "large-000"));
    g_assert_false(cc_whole_active(p, "large-500"));
    g_assert_cmpuint(cc_whole_count(p), ==, 518);
    g_auto(GStrv) result = cc_result_scope(p);
    g_assert_cmpstr(result[1], ==, "--except");
    g_assert_cmpstr(result[2], ==, "2");
    g_assert_cmpstr(result[5], ==, "directory");
    g_assert_cmpuint(g_strv_length(result), ==, 10);
    struct page chart = {.desk = p->desk, .box = source->box};
    cc_capture_matches(&chart, p);
    g_auto(GStrv) copied = cc_captured_matches(&chart);
    g_assert_true(g_strv_equal((const char *const *)copied, (const char *const *)result));
    g_free(chart.folder_filter);
    check_marked_preview(p, "518 files    /", "Volume 9    /    large-001");
    /* Undoing a split must preserve a batch represented only by a scope
     * and exceptions. Both palettes report the effective 64-bit count. */
    g_autoptr(GtkWidget) kept = g_object_ref(p->box);
    undo_layout(d);
    g_assert_true(gtk_widget_get_ancestor(kept, GTK_TYPE_NOTEBOOK) == d->books[main_group]);
    g_assert_true(cc_activate_tab(p));
    g_assert_cmpuint(cc_whole_count(p), ==, 518);
    for (guint i = 0; i < 2; ++i) {
        cc_palette(d, i != 0);
        struct page *picker = current(d, d->active);
        GtkWidget *context = find_widget(picker->header, cc_view_name(files), FALSE);
        g_assert_nonnull(context);
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(context)), "/   518 marks"));
        g_assert_true(cc_subject(picker, TRUE) == p);
        close_tab(NULL, picker);
    }
    cc_marks_reset(p);
    replace(&p->folder_filter, "other");
    restore_marks(key, "scope", p);
    g_assert_null(cc_whole_marks(p));
    replace(&p->folder_filter, "large-");
    g_key_file_set_string(key, "scope", "whole-check", "incomplete");
    restore_marks(key, "scope", p);
    g_assert_null(cc_whole_marks(p));
    close_tab(NULL, p);
    settle();
}

static void check_unsecured_filter(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *p = cc_new_tab(d, files, first[uuid], main_group);
    replace(&p->folder_filter, "private-");
    render(p);
    await_widget(p, "private-000", TRUE);
    g_signal_emit_by_name(selection_action(p, "Unsecured only"), "clicked");
    await_widget(p, "Unsecured only    /", FALSE);
    await_widget(p, "private-000", TRUE);
    GtkWidget *check = selection_action(p, "Verify destination before filtering");
    GtkEditable *entry = g_object_get_data(G_OBJECT(check), "target");
    g_autofree char *absent = g_canonicalize_filename("unavailable-device", NULL);
    gtk_editable_set_text(entry, absent);
    g_signal_emit_by_name(check, "clicked");
    await_widget(p, "Archive unavailable", FALSE);
    await_widget(p, "private-000", TRUE);
    select_all_matches(p);
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 101);
    check_marked_preview(p, "101 files    /", "Primary    /    private-000");
    g_signal_emit_by_name(selection_action(p, "Show all    Ctrl+F"), "clicked");
    await_widget(p, "private-000", TRUE);
    g_assert_null(g_object_get_data(G_OBJECT(p->box), "unsecured-target"));
    close_tab(NULL, p);
}

static void check_hidden_marks(struct desk *d)
{
    check_unsecured_filter(d);
    struct page *p = cc_new_tab(d, search, NULL, main_group);
    replace(&p->path, "private-");
    render(p);
    await_widget(p, "private-000", TRUE);
    first_paint(p->table);
    check_column_reset(p);
    /* A reply can arrive before Enter applies a new query. It must not
     * mark the old rows or replace the draft text in that time. */
    GtkEditable *entry = g_object_get_data(G_OBJECT(p->header), "query");
    g_signal_emit_by_name(selection_action(p, "Mark all matching results"), "clicked");
    g_assert_true(p->impact_pending);
    gtk_editable_set_text(entry, "private-100");
    while (p->impact_pending)
        pump("ignored selection for an edited search");
    g_assert_null(cc_whole_marks(p));
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 0);
    g_assert_true(entry == g_object_get_data(G_OBJECT(p->header), "query"));
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, "private-100");
    gtk_editable_set_text(entry, "private-");
    select_all_matches(p);
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 101);
    first_paint(p->table);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 101 - visible_result_count(p, FALSE));
    g_assert_true(cc_include_hidden(p));
    entry = g_object_get_data(G_OBJECT(p->header), "query");
    gtk_editable_set_text(entry, "private-100");
    g_signal_emit_by_name(entry, "activate");
    await_widget(p, "private-100", TRUE);
    first_paint(p->table);
    first_paint(p->table);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 100);
    g_assert_false(cc_include_hidden(p));
    check_marked_preview(p, NULL, NULL);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), "100 hidden"));
    add_selected(p);
    g_assert_false(p->impact_valid || p->impact_pending);
    g_autoptr(GHashTable) visible = cc_visible_marks(p);
    g_assert_cmpuint(g_hash_table_size(visible), ==, 1);
    d->active = main_group;
    cc_statistics_open(p);
    struct page *stats = current(d, side_group);
    await_widget(stats, "Visible marks    1    /    Hidden marks excluded    100", FALSE);
    await_widget(stats, "File paths", TRUE);
    g_assert_cmpuint(g_hash_table_size(stats->marks), ==, 1);
    /* A filter can hide every marked row without invalidating the catalog. */
    entry = g_object_get_data(G_OBJECT(p->header), "query");
    gtk_editable_set_text(entry, "alias");
    g_signal_emit_by_name(entry, "activate");
    await_widget(p, "alias", TRUE);
    cc_statistics_follow(p);
    await_widget(stats, "Visible marks    0    /    Hidden marks excluded    101", FALSE);
    g_assert_false(g_hash_table_size(stats->marks));
    g_assert_null(find_widget(stats->content, "Selection expired", FALSE));
    g_assert_null(find_widget(stats->content, "File paths", TRUE));
    entry = g_object_get_data(G_OBJECT(p->header), "query");
    gtk_editable_set_text(entry, "private-100");
    g_signal_emit_by_name(entry, "activate");
    await_widget(p, "private-100", TRUE);
    first_paint(p->table);
    GtkWidget *include = find_widget(p->review, "Include hidden", TRUE);
    g_assert_nonnull(include);
    g_assert_true(gtk_widget_get_visible(include));
    g_signal_emit_by_name(include, "clicked");
    await_widget(stats, "101 marked paths", FALSE);
    g_assert_cmpuint(stats->hidden_excluded, ==, 0);
    close_tab(NULL, stats);
    d->active = main_group;
    check_marked_preview(p, "101 files    /", "Primary    /    private-000");
    struct page *picker = choose_command(d, FALSE, "Add to plan");
    g_assert_true(current(d, d->active) == p);
    close_tab(NULL, picker);
    while (p->impact_pending)
        pump("explicit hidden path review");
    g_assert_true(p->impact_valid);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), "101 marked"));
    GtkWidget *keep = find_widget(p->review, "Keep visible only", TRUE);
    g_signal_emit_by_name(keep, "clicked");
    await_widget(p, "private-100", TRUE);
    first_paint(p->table);
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 1);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 0);
    g_assert_false(p->impact_valid);
    close_tab(NULL, p);
    char **second = g_ptr_array_index(d->sources, 1);
    p = cc_new_tab(d, files, second[uuid], main_group);
    replace(&p->folder_filter, "future-");
    render(p);
    await_widget(p, "future-000", TRUE);
    select_all_matches(p);
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 101);
    g_assert_true(g_hash_table_contains(p->marks, "future-100"));
    g_assert_false(g_hash_table_contains(p->marks, "alias"));
    check_marked_preview(p, "101 files    /", "Secondary    /    future-000");
    check_visible_only(p);
    close_tab(NULL, p);
}

static void check_unsecured_views(struct page *p);
static void scroll_edge(struct page *p, gboolean end, const char *leaf);

static void check_unsecured_archive(struct desk *d, const char *target)
{
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *p = cc_new_tab(d, files, first[uuid], main_group);
    render(p);
    await_widget(p, "private-000", TRUE);
    g_assert_true(browser_key(p, GDK_KEY_f, GDK_CONTROL_MASK));
    await_widget(p, "Unsecured only    /", FALSE);
    await_widget(p, "private-000", TRUE);
    GtkWidget *check = selection_action(p, "Verify destination before filtering");
    GtkEditable *entry = g_object_get_data(G_OBJECT(check), "target");
    gtk_editable_set_text(entry, target);
    g_signal_emit_by_name(check, "clicked");
    /* check_location_proposal linked and unlinked private-000. The copy
     * matches its approval, but the newer catalog ctime is not archived. */
    await_widget(p,
                 "Unsecured only    /    100 verified originals hidden    ·    "
                 "1 uncertain originals kept",
                 FALSE);
    await_widget(p, "private-000", TRUE);
    g_assert_null(find_widget(p->content, "private-001", TRUE));
    check_unsecured_views(p);

    /* Make every placement uncertain for a single explicit check. Restore
     * the bytes before scrolling. Mixing a fresh check into either type
     * of navigation would collapse 102 results to two. */
    g_autofree char *sorted = g_build_filename(target, "Sorted", NULL);
    g_autofree char *aside = g_strconcat(target, ".sorted-aside", NULL);
    g_assert_cmpint(rename(sorted, aside), ==, 0);
    const char *report = "Unsecured only    /    0 verified originals hidden    ·    "
                         "101 uncertain originals kept";
    render(p);
    await_widget(p, report, FALSE);
    await_widget(p, "private-001", TRUE);
    g_assert_cmpint(rename(aside, sorted), ==, 0);
    GBytes *mask = g_object_get_data(G_OBJECT(p->box), "unsecured-mask");
    g_assert_nonnull(mask);
    g_assert_true(browser_key(p, GDK_KEY_End, 0));
    await_widget(p, "private-100", TRUE);
    g_assert_true(mask == g_object_get_data(G_OBJECT(p->box), "unsecured-mask"));
    scroll_edge(p, FALSE, "private-000");
    g_assert_true(mask == g_object_get_data(G_OBJECT(p->box), "unsecured-mask"));
    g_assert_nonnull(find_widget(p->content, report, FALSE));
    render(p);
    await_widget(p, "Unsecured only    /    100 verified originals hidden", FALSE);
    g_assert_null(find_widget(p->content, "private-001", TRUE));
    g_signal_emit_by_name(selection_action(p, "Stop checking destination"), "clicked");
    await_widget(p, "private-001", TRUE);
    g_assert_null(g_object_get_data(G_OBJECT(p->box), "unsecured-target"));
    close_tab(NULL, p);
}
