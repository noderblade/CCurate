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

static void check_hidden_marks(struct desk *d)
{
    struct page *p = cc_new_tab(d, search, NULL, main_group);
    replace(&p->path, "private-");
    render(p);
    await_widget(p, "private-000", TRUE);
    select_all_matches(p);
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 101);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 1);
    g_assert_true(cc_include_hidden(p));
    GtkEditable *entry = g_object_get_data(G_OBJECT(p->header), "query");
    gtk_editable_set_text(entry, "private-100");
    g_signal_emit_by_name(entry, "activate");
    await_widget(p, "private-100", TRUE);
    g_assert_cmpuint(cc_hidden_marks(p), ==, 100);
    g_assert_false(cc_include_hidden(p));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), "100 hidden"));
    add_selected(p);
    g_assert_false(p->impact_valid || p->impact_pending);
    g_autoptr(GHashTable) visible = cc_visible_marks(p);
    g_assert_cmpuint(g_hash_table_size(visible), ==, 1);
    GtkWidget *include = find_widget(p->review, "Include hidden", TRUE);
    g_assert_nonnull(include);
    g_assert_true(gtk_widget_get_visible(include));
    g_signal_emit_by_name(include, "clicked");
    add_selected(p);
    while (p->impact_pending)
        pump("explicit hidden path review");
    g_assert_true(p->impact_valid);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), "101 marked"));
    GtkWidget *keep = find_widget(p->review, "Keep visible only", TRUE);
    g_signal_emit_by_name(keep, "clicked");
    await_widget(p, "private-100", TRUE);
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
    close_tab(NULL, p);
}
