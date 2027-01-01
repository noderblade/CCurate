#include "selection_ui.h"

static void check_usage_report(struct page *p)
{
    GtkWidget *menu = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(p->header); w;
         w = gtk_widget_get_next_sibling(w))
        if (GTK_IS_MENU_BUTTON(w) &&
            !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Report"))
            menu = w;
    g_assert_nonnull(menu);
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *save;
    while (!(save = find_widget(popover, "Export jsonl", TRUE)))
        pump("filtered usage report preview");
    g_assert_nonnull(find_widget(popover, "1 files    /    526 logical bytes", FALSE));
    g_assert_nonnull(find_widget(popover, "Secondary    /    alias", FALSE));
    g_assert_nonnull(find_widget(popover, "Only this group", FALSE));
    GtkEditable *file = g_object_get_data(G_OBJECT(save), "file");
    g_autofree char *path = g_canonicalize_filename("usage-selection.jsonl", NULL);
    gtk_editable_set_text(file, path);
    g_signal_emit_by_name(save, "clicked");
    settle();
    g_autofree char *text = NULL;
    g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
    g_assert_nonnull(strstr(text, "\"measure\":\"distinct\""));
    g_assert_nonnull(strstr(text, "\"path\":\"alias\""));
    g_assert_null(strstr(text, "original"));
    g_assert_null(strstr(text, "future-"));
}

static void apply_grouped_usage(struct page *p, guint group, guint measure)
{
    GtkWidget *apply = find_widget(p->header, "Apply", TRUE);
    g_assert_nonnull(apply);
    GtkDropDown *mode = g_object_get_data(G_OBJECT(apply), "mode");
    g_assert_true(gtk_widget_get_visible(GTK_WIDGET(mode)));
    gtk_drop_down_set_selected(mode, group);
    gtk_drop_down_set_selected(g_object_get_data(G_OBJECT(apply), "measure"), measure);
    g_signal_emit_by_name(apply, "clicked");
}

static void check_unsecured_views(struct page *p)
{
    struct desk *d = p->desk;
    d->active = main_group;
    cc_statistics_open(p);
    struct page *stats = current(d, side_group);
    GtkWidget *paths = await_widget(stats, "File paths", TRUE);
    GtkWidget *count = gtk_widget_get_next_sibling(paths);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(count)), ==, "2");
    g_assert_nonnull(find_widget(stats->actions, "Unsecured at Files check", FALSE));
    close_tab(NULL, stats);
    d->active = main_group;
    cc_inspect_usage(p);
    struct page *chart = current(d, main_group);
    await_widget(chart, "532 logical bytes", FALSE);
    g_assert_nonnull(find_widget(chart->header, "Unsecured at Files check", FALSE));
    apply_grouped_usage(chart, 8, 2);
    await_widget(chart, "Primary    [", TRUE);
    GtkWidget *menu = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(chart->header); w;
         w = gtk_widget_get_next_sibling(w))
        if (GTK_IS_MENU_BUTTON(w) &&
            !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Report"))
            menu = w;
    g_assert_nonnull(menu);
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *save;
    while (!(save = find_widget(popover, "Export jsonl", TRUE)))
        pump("unsecured chart preview");
    g_assert_nonnull(find_widget(popover, "2 files    /    532 logical bytes", FALSE));
    g_assert_nonnull(find_widget(popover, "Primary    /    original", FALSE));
    GtkEditable *file = g_object_get_data(G_OBJECT(save), "file");
    g_autofree char *path = g_canonicalize_filename("unsecured.jsonl", NULL);
    gtk_editable_set_text(file, path);
    g_signal_emit_by_name(save, "clicked");
    settle();
    g_autofree char *text = NULL;
    g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
    g_assert_nonnull(strstr(text, "unsecured at Files check"));
    g_assert_nonnull(strstr(text, "\"path\":\"original\""));
    g_assert_nonnull(strstr(text, "\"path\":\"private-000\""));
    g_assert_null(strstr(text, "private-001"));
    close_tab(NULL, chart);
    await_widget(p, "original", TRUE);
}

static void check_grouped_usage(struct desk *d)
{
    char **second = g_ptr_array_index(d->sources, 1);
    g_autofree char *second_id = g_strdup(second[uuid]);
    struct page *results = cc_new_tab(d, search, NULL, main_group);
    const char *expression = "? path:alias sources:2 plan:out";
    replace(&results->path, expression);
    render(results);
    settle();
    cc_inspect_usage(results);
    struct page *p = current(d, main_group);
    g_assert_cmpint(p->type, ==, usage);
    apply_grouped_usage(p, 5, 1);
    await_widget(p, "1 files", FALSE);
    apply_grouped_usage(p, 5, 2);
    await_widget(p, "Groups may overlap.", FALSE);
    click(p, "2 sources");
    await_widget(p, "Matching    /    ? path:alias", FALSE);
    click(p, "alias");
    struct page *inspector = current(d, lower_group);
    g_assert_cmpstr(inspector->path, ==, second_id);
    g_assert_cmpstr(inspector->selection, ==, "alias");
    close_tab(NULL, inspector);
    click(p, "Back to groups");
    apply_grouped_usage(p, 8, 2);
    click(p, "Secondary    [");
    await_widget(p, "alias", TRUE);
    g_assert_null(find_widget(p->content, "original", TRUE));
    check_usage_report(p);
    d->active = main_group;
    cc_statistics_open(p);
    struct page *chart_stats = current(d, side_group);
    g_assert_true(chart_stats->pinned);
    GtkWidget *file_count = await_widget(chart_stats, "File paths", TRUE);
    GtkWidget *count = gtk_widget_get_next_sibling(file_count);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(count)), ==, "1");
    close_tab(NULL, chart_stats);
    close_tab(NULL, p);
    d->active = main_group;
    p = cc_new_tab(d, usage, NULL, side_group);
    render(p);
    GtkWidget *menu = g_object_get_data(G_OBJECT(p->header), "usage-menu");
    g_assert_nonnull(menu);
    GtkWidget *follow = find_widget(menu, "Follow navigation", TRUE);
    g_assert_nonnull(follow);
    g_signal_emit_by_name(follow, "clicked");
    d->active = main_group;
    cc_usage_follow(results);
    apply_grouped_usage(p, 9, 2);
    await_widget(p, "Secondary    [", TRUE);
    g_signal_emit_by_name(find_widget(p->header, "Pin", TRUE), "clicked");
    g_assert_true(p->pinned);
    replace(&results->path, "? path:original sources:2 plan:out");
    render(results);
    settle();
    cc_usage_follow(results);
    g_assert_cmpstr(p->folder_filter, ==, expression);
    g_signal_emit_by_name(find_widget(p->header, "Unpin", TRUE), "clicked");
    cc_usage_follow(results);
    g_assert_cmpuint(p->usage_measure, ==, 2);
    g_assert_cmpuint(p->usage_mode, ==, 9);
    await_widget(p, "Primary    [", TRUE);
    struct page *src = cc_new_tab(d, files, second_id, main_group);
    replace(&src->folder_filter, "alias");
    g_object_set_data(G_OBJECT(src->box), "pending-only", GINT_TO_POINTER(1));
    render(src);
    settle();
    cc_usage_follow(src);
    await_widget(p, "Project rejections excluded", FALSE);
    await_widget(p, "Child names containing alias", FALSE);
    click(p, "Secondary    [");
    await_widget(p, "alias", TRUE);
    g_assert_null(find_widget(p->content, "skip/nested", TRUE));
    close_tab(NULL, p);
    close_tab(NULL, src);
    close_tab(NULL, results);
}

/* Uses the production GTK signal handlers and the live second test source.
 * Return to the same project/plan before testing decisions and transfer. */
static void check_statistics(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    char **second = g_ptr_array_index(d->sources, 1);
    guint64 placements = d->placements;
    struct page *home = show(d, overview, NULL, main_group);
    await_widget(home, "Source inventory", FALSE);
    GtkWidget *stats = g_hash_table_lookup(d->stats, first[uuid]);
    g_assert_nonnull(stats);
    GtkWidget *shared = find_widget(stats, "Shared    1 ", TRUE);
    g_assert_nonnull(shared);
    g_assert_nonnull(find_widget(stats, "Full scan", FALSE));
    g_assert_nonnull(find_widget(stats, "Verified", FALSE));
    g_assert_nonnull(find_widget(stats, "PROJECT    /    2 SOURCES", FALSE));
    GtkDropDown *units = g_object_get_data(G_OBJECT(d->tree), "source-units-control");
    g_assert_nonnull(units);
    g_autofree char *both = g_strdup(gtk_button_get_label(GTK_BUTTON(shared)));
    guint before = d->loading;
    gtk_drop_down_set_selected(units, 2);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(shared)), ==, "Shared    1 group");
    g_autoptr(GKeyFile) saved = g_key_file_new();
    cc_capture_folders(d, saved);
    g_assert_cmpint(g_key_file_get_integer(saved, "ui", "source-units", NULL), ==, 2);
    gtk_drop_down_set_selected(units, 1);
    g_autofree char *bytes = size_text("526");
    g_autofree char *size_label = g_strdup_printf("Shared    %s", bytes);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(shared)), ==, size_label);
    g_assert_cmpstr(gtk_widget_get_tooltip_text(shared), ==, both);
    gtk_drop_down_set_selected(units, 0);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(shared)), ==, both);
    g_assert_cmpuint(d->loading, ==, before);
    d->active = main_group;
    g_signal_emit_by_name(shared, "clicked");
    struct page *drill = current(d, side_group);
    g_assert_cmpint(drill->type, ==, statistics);
    g_assert_true(drill->pinned);
    await_widget(drill, "Primary    /    original", TRUE);
    d->active = side_group;
    GtkWidget *contribution = find_widget(drill->actions, "Contribution", TRUE);
    g_assert_nonnull(contribution);
    g_signal_emit_by_name(contribution, "clicked");
    struct page *delta = current(d, main_group);
    g_assert_true(delta->pinned);
    await_widget(delta, "Groups gaining a second source", TRUE);
    GtkWidget *scope = gtk_widget_get_first_child(delta->summary);
    while (scope && !g_object_get_data(G_OBJECT(scope), "capacity-scope"))
        scope = gtk_widget_get_next_sibling(scope);
    g_assert_true(GTK_IS_EXPANDER(scope));
    gtk_expander_set_expanded(GTK_EXPANDER(scope), TRUE);
    await_widget(delta, "MINIMUM FILE DATA", FALSE);
    d->active = main_group;
    click(delta, "Additional names");
    struct page *names = current(d, side_group);
    await_widget(names, "Primary    /    original", TRUE);
    GtkWidget *open = find_widget(names->actions, "Usage", TRUE);
    g_assert_nonnull(open);
    g_signal_emit_by_name(open, "clicked");
    struct page *contributors = current(d, main_group);
    g_assert_cmpint(contributors->type, ==, usage);
    g_assert_true(contributors->pinned);
    await_widget(contributors, "526 logical bytes", FALSE);
    apply_grouped_usage(contributors, 8, 2);
    await_widget(contributors, "Primary    [", TRUE);
    g_assert_null(find_widget(contributors->content, "Secondary    [", TRUE));
    close_tab(NULL, contributors);
    close_tab(NULL, names);
    close_tab(NULL, delta);
    close_tab(NULL, drill);

    struct page *src = cc_new_tab(d, files, second[uuid], main_group);
    replace(&src->folder_filter, "alias");
    render(src);
    await_widget(src, "alias", TRUE);
    GtkLabel *where = g_object_get_data(G_OBJECT(src->header), "applied-folder");
    g_assert_nonnull(where);
    g_assert_nonnull(strstr(gtk_label_get_text(where), "Applied name filter    /    alias"));
    GtkWidget *table = src->table;
    guint serial = src->serial;
    gboolean created = src->show_created;
    gtk_editable_set_text(GTK_EDITABLE(src->entry), "draft");
    toggle_file_date(src);
    g_assert_true(src->table == table && src->serial == serial);
    g_assert_nonnull(find_widget(src->headings, created ? "MODIFIED" : "CREATED", TRUE));
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(src->entry)), ==, "draft");
    toggle_file_date(src);
    g_assert_true(src->show_created == created && src->table == table);
    gtk_editable_set_text(GTK_EDITABLE(src->entry), "");
    d->active = main_group;
    cc_statistics_open(src);
    struct page *tab = current(d, side_group);
    g_assert_cmpint(tab->type, ==, statistics);
    g_assert_false(tab->pinned);
    await_widget(tab, "Child name contains", FALSE);
    await_widget(tab, "Shared groups", TRUE);
    GtkWidget *inspect = find_widget(tab->actions, "Usage", TRUE);
    g_assert_nonnull(inspect);
    g_signal_emit_by_name(inspect, "clicked");
    struct page *filtered = current(d, main_group);
    g_assert_cmpint(filtered->type, ==, usage);
    await_widget(filtered, "526 logical bytes", FALSE);
    g_assert_cmpstr(cc_usage_child(filtered), ==, "alias");
    close_tab(NULL, filtered);
    d->active = side_group;
    click(tab, "Shared groups");
    drill = current(d, main_group);
    g_assert_cmpint(drill->type, ==, statistics);
    g_assert_true(drill->pinned);
    await_widget(drill, "Secondary    /    alias", TRUE);
    close_tab(NULL, drill);
    /* Change the subject before the folder reply can reach GTK. */
    cc_statistics_follow(src);
    replace(&src->selection_id, second[uuid]);
    replace(&src->selection, "alias");
    cc_statistics_follow(src);
    await_widget(tab, "Indexed SHA-512", FALSE);
    await_widget(tab, "Primary    /    original", TRUE);
    click(tab, "Verify live file");
    await_widget(tab, "Live SHA-512 and size matched", FALSE);
    g_assert_cmpstr(tab->path, ==, "alias");
    GtkWidget *pin = find_widget(tab->header, "Pin", TRUE);
    g_assert_nonnull(pin);
    g_signal_emit_by_name(pin, "clicked");
    g_assert_true(tab->pinned);
    replace(&src->selection, "");
    cc_statistics_follow(src);
    g_assert_cmpstr(tab->path, ==, "alias");
    await_widget(tab, "Indexed SHA-512", FALSE);
    g_assert_null(find_widget(tab->content, "Live SHA-512 and size matched", FALSE));
    GtkWidget *follow = find_widget(tab->header, "Follow", TRUE);
    g_assert_nonnull(follow);
    g_signal_emit_by_name(follow, "clicked");
    cc_statistics_follow(src);
    g_assert_false(tab->pinned);
    await_widget(tab, "Shared groups", TRUE);
    g_hash_table_add(src->marks, g_strdup("alias"));
    cc_statistics_follow(src);
    await_widget(tab, "1 marked paths", FALSE);
    await_widget(tab, "Shared groups", TRUE);
    g_hash_table_remove_all(src->marks);
    g_assert_cmpuint(g_hash_table_size(tab->marks), ==, 1);
    GtkWidget *plan = find_widget(tab->header, "Virtual output", TRUE);
    g_assert_nonnull(plan);
    g_signal_emit_by_name(plan, "clicked");
    await_widget(tab, "Draft plan", FALSE);
    d->active = side_group;
    click(tab, "File paths");
    drill = current(d, main_group);
    scroll_to_widget(drill, "Output    /    Sorted/result-100", TRUE);
    g_assert_nonnull(find_widget(drill->content, "Output    /    Sorted/result-000", TRUE));
    close_tab(NULL, drill);
    close_tab(NULL, tab);
    close_tab(NULL, src);
    struct page *empty_scope = cc_new_tab(d, search, NULL, main_group);
    replace(&empty_scope->path, "no-such-entry-here");
    render(empty_scope);
    await_widget(empty_scope, "No matches in the available catalogs", FALSE);
    g_assert_nonnull(find_widget(empty_scope->content,
                                 "All catalogs    /    Applied    no-such-entry-here", FALSE));
    close_tab(NULL, empty_scope);
    check_grouped_usage(d);
    check_hidden_marks(d);
    g_assert_cmpuint(d->placements, ==, placements);
}

static void export_contributors(struct page *p, const char *metric, const char *format)
{
    if (p->type == usage)
        await_widget(p, "390 logical bytes", FALSE);
    GtkWidget *box = p->type == statistics ? p->actions : p->header;
    GtkWidget *menu = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(box); w; w = gtk_widget_get_next_sibling(w))
        if (GTK_IS_MENU_BUTTON(w) &&
            !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Report"))
            menu = w;
    if (!menu)
        g_error("No Report menu for %s / %s", metric, format);
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    g_autofree char *title = g_strdup_printf("Export %s", format);
    GtkWidget *save;
    while (!(save = find_widget(popover, title, TRUE)))
        pump("contributor export preview");
    g_assert_nonnull(
        find_widget(popover, "130 files    /    390 logical bytes    /    3 distinct", FALSE));
    g_autofree char *name = g_strdup_printf("%s.%s", metric, format);
    g_autofree char *path = g_canonicalize_filename(name, NULL);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(save), "file"), path);
    g_signal_emit_by_name(save, "clicked");
    settle();
    g_assert_true(g_file_test(path, G_FILE_TEST_IS_REGULAR));
}

static void check_placement_scroll(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    g_autofree char *target = g_canonicalize_filename("out", NULL);
    struct page *info = cc_new_tab(d, file_details, NULL, main_group);
    info->pinned = TRUE;
    replace(&info->path, first[uuid]);
    replace(&info->selection, "marker");
    render(info);
    await_widget(info, "Indexed original    A    /    marker", FALSE);
    gtk_expander_set_expanded(g_object_get_data(G_OBJECT(info->header), "copy-evidence"), TRUE);
    GtkWidget *proof = g_object_get_data(G_OBJECT(info->header), "archive-proof");
    GtkEditable *entry = g_object_get_data(G_OBJECT(proof), "target");
    gtk_editable_set_text(entry, target);
    click(info, "Read archive history");
    scroll_to_widget(info, "Archive output    /marker-102", FALSE);
    g_assert_nonnull(find_widget(proof, "Archive output    /marker-000", FALSE));
    g_assert_null(find_widget(proof, "Next", TRUE));
    gtk_editable_set_text(entry, "/a/different/target");
    g_assert_null(find_widget(proof, "Archive output", FALSE));
    close_tab(NULL, info);

    struct page *stats = cc_new_tab(d, statistics, NULL, main_group);
    stats->pinned = TRUE;
    stats->usage_scope = ENTRY;
    replace(&stats->selection_id, first[uuid]);
    replace(&stats->path, "marker");
    render(stats);
    await_widget(stats, "Read history", TRUE);
    gtk_editable_set_text(GTK_EDITABLE(stats->entry), target);
    click(stats, "Read history");
    scroll_to_widget(stats, "recorded    /    marker-102", FALSE);
    g_assert_nonnull(find_widget(stats->content, "recorded    /    marker-000", FALSE));
    g_assert_null(find_widget(stats->content, "Next", TRUE));
    close_tab(NULL, stats);
}

static void check_contributor_pages(struct desk *d)
{
    struct page *comparison = show(d, compare, NULL, main_group);
    d->active = main_group;
    click(comparison, "Contribution");
    struct page *summary = current(d, side_group);
    const char *metrics[] = {"Additional names", "New relative paths"};
    const char *keys[] = {"new-names", "new-paths"};
    for (guint i = 0; i < G_N_ELEMENTS(keys); ++i) {
        d->active = side_group;
        click(summary, metrics[i]);
        struct page *list = current(d, main_group);
        g_autofree char *title = g_strdup_printf("%s    130", metrics[i]);
        await_widget(list, title, FALSE);
        scroll_to_widget(list, "A    /    name-129", TRUE);
        g_assert_null(find_widget(list->content, "Next", TRUE));
        export_contributors(list, keys[i], "jsonl");
        GtkWidget *open = find_widget(list->actions, "Usage", TRUE);
        g_assert_nonnull(open);
        g_signal_emit_by_name(open, "clicked");
        struct page *chart = current(d, main_group);
        g_assert_true(chart->pinned);
        await_widget(chart, "390 logical bytes", FALSE);
        cc_usage_follow(comparison);
        export_contributors(chart, keys[i], "csv");
        export_contributors(chart, keys[i], "html");
        char saved = d->snapshot[0];
        d->snapshot[0] = 'x';
        g_autoptr(GPtrArray) scope = g_ptr_array_new_with_free_func(g_free);
        g_assert_false(cc_usage_scope_args(chart, scope));
        d->snapshot[0] = saved;
        close_tab(NULL, chart);
        if (!i) {
            d->active = main_group;
            click(list, "A    /    name-000");
            struct page *file = current(d, side_group);
            await_widget(file, "Catalog locations    133", FALSE);
            scroll_to_widget(file, "A    /    name-129", TRUE);
            g_assert_nonnull(find_widget(file->content, "A    /    name-000", TRUE));
            g_assert_nonnull(find_widget(file->content, "A    /    name-129", TRUE));
            close_tab(NULL, file);
        }
        close_tab(NULL, list);
    }
}
