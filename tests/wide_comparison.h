#include <math.h>

static GtkWidget *comparison_canvas(GtkWidget *widget)
{
    if (GTK_IS_DRAWING_AREA(widget))
        return widget;
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *found = comparison_canvas(child);
        if (found)
            return found;
    }
    return NULL;
}

static void check_adjacent_edge(struct page *graph)
{
    GtkWidget *canvas = comparison_canvas(graph->content);
    g_assert_nonnull(canvas);
    while (!gtk_widget_get_width(canvas))
        pump("graph allocation");
    /* Midpoint of the link between the first and last nodes. Both
     * neighbors must leave room to activate this edge. */
    double x = gtk_widget_get_width(canvas) * (.5 - .18 * sin(2 * G_PI / 70));
    double y = gtk_widget_get_height(canvas) * (.5 - .19 * (1 + cos(2 * G_PI / 70)));
    g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(canvas);
    for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
        g_autoptr(GtkEventController) controller = g_list_model_get_item(controllers, i);
        if (GTK_IS_GESTURE_CLICK(controller)) {
            g_signal_emit_by_name(controller, "released", 1, x, y);
            break;
        }
    }
    struct page *matches = current(graph->desk, main_group);
    g_assert_cmpint(matches->type, ==, search);
    char **first = g_ptr_array_index(graph->desk->sources, 0);
    char **last = g_ptr_array_index(graph->desk->sources, 69);
    g_autofree char *prefix = g_strdup_printf("@groups:contains:%s,%s:", first[uuid], last[uuid]);
    g_assert_true(g_str_has_prefix(matches->path, prefix));
    g_auto(GStrv) parts = g_strsplit(matches->path, ":", -1);
    g_assert_cmpuint(g_strv_length(parts), ==, 73);
    while (!matches->table)
        pump("adjacent overlap");
    GtkWidget *item = gtk_widget_get_first_child(matches->table);
    g_assert_nonnull(item);
    g_assert_nonnull(gtk_widget_get_next_sibling(item));
    close_tab(NULL, matches);
}

/* The same graph must span more than one machine word and every matrix
 * block. Exercise actual GTK activation including the high-bit filter. */
static void check_wide_comparison(struct desk *d)
{
    const char *mode = g_getenv("CC_TEST_WIDE");
    gboolean missing = !strcmp(mode, "missing");
    gboolean absent = !strcmp(mode, "absent");
    g_assert_cmpuint(d->sources->len, ==, 70);
    struct page *home = show(d, overview, NULL, main_group);
    await_widget(home, "Source inventory", FALSE);
    if (missing || absent) {
        g_assert_nonnull(find_widget(
            home->content, missing ? "69 of 70 catalogs available" : "0 of 70 catalogs available",
            FALSE));
        g_assert_null(find_widget(home->content, "ONE SOURCE, OUTSIDE THE PLAN", FALSE));
    }
    struct page *graph = show(d, compare, NULL, main_group);
    if (absent) {
        await_widget(graph, "0 of 70 checked catalogs available", FALSE);
        g_assert_null(find_widget(graph->content, "Pair matrix", FALSE));
        return;
    }
    GtkWidget *go = await_widget(graph, "Show block", TRUE);
    g_assert_nonnull(
        find_widget(graph->content, missing ? "1 link shown" : "3 links shown", FALSE));
    if (missing) {
        g_assert_nonnull(find_widget(graph->content, "69 of 70 checked catalogs available", FALSE));
        g_assert_null(find_widget(graph->content, "Only these two", TRUE));
        g_assert_null(find_widget(graph->content, "Exactly 1", TRUE));
    }
    GtkDropDown *columns = g_object_get_data(G_OBJECT(go), "columns");
    gtk_drop_down_set_selected(columns, 5);
    g_signal_emit_by_name(go, "clicked");
    await_widget(graph, "Disk 1    ↔    Disk 70", TRUE);
    if (missing) {
        click(graph, "Disk 1    ↔    Disk 70");
        struct page *partial = current(d, main_group);
        g_assert_true(g_str_has_prefix(partial->path, "@groups:contains:"));
        while (!partial->table)
            pump("partial overlap");
        GtkWidget *first = gtk_widget_get_first_child(partial->table);
        g_assert_nonnull(first);
        g_assert_nonnull(gtk_widget_get_next_sibling(first));
        return;
    }
    check_adjacent_edge(graph);
    show(d, compare, NULL, main_group);
    await_widget(graph, "Selected   Disk 1", TRUE);
    await_widget(graph, "Also on others    /", TRUE);
    click(graph, "Show block");
    await_widget(graph, "Selected   Disk 1", TRUE);
    click(graph, "A  Disk 1   +   70  Disk 70");
    struct page *result = current(d, main_group);
    g_assert_true(g_str_has_prefix(result->path, "@groups:only:"));
    while (!result->table)
        pump("wide exact set");
    GtkWidget *item = gtk_widget_get_first_child(result->table);
    g_assert_nonnull(item);
    g_assert_cmpstr(g_object_get_data(G_OBJECT(item), "mark-path"), ==, "exact");
    g_assert_null(gtk_widget_get_next_sibling(item));
}
