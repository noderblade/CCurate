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
    GtkWidget *menu = g_object_get_data(G_OBJECT(matches->header), "comparison-sources");
    g_assert_nonnull(menu);
    g_assert_cmpstr(gtk_menu_button_get_label(GTK_MENU_BUTTON(menu)), ==, "70 sources");
    GtkWidget *popup = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *list = cc_menu_get_content(popup);
    const char *names = gtk_label_get_text(GTK_LABEL(list));
    g_assert_nonnull(strstr(names, "Disk 70"));
    g_assert_nonnull(strstr(names, last[uuid]));
    g_assert_nonnull(
        find_widget(matches->content, "Path and source counts reflect 70 selected", FALSE));
    GtkWidget *item = gtk_widget_get_first_child(matches->table);
    g_assert_nonnull(item);
    g_assert_nonnull(gtk_widget_get_next_sibling(item));
    close_tab(NULL, matches);
}

/* The same graph must span more than one machine word and every matrix
 * block. Exercise actual GTK activation including the high-bit filter. */
static gboolean has_coverage(GtkWidget *widget, const char *text)
{
    if (GTK_IS_LABEL(widget) && strstr(gtk_label_get_text(GTK_LABEL(widget)), text))
        return TRUE;
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child)) {
        if (has_coverage(child, text))
            return TRUE;
    }
    return FALSE;
}

static void check_alias_counts(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    GtkWidget *stats = g_hash_table_lookup(d->stats, first[uuid]);
    g_assert_nonnull(find_widget(stats, "Extra paths    6 paths", TRUE));
    struct page *source = show(d, files, first[uuid], main_group);
    GtkWidget *badge = await_widget(source, "10   A B C…", FALSE);
    g_assert_nonnull(strstr(gtk_widget_get_tooltip_text(badge), "J    Disk 10"));
    click(source, "distributed");
    struct page *details = current(d, lower_group);
    g_assert_nonnull(details);
    await_widget(details, "Sources   A B C D E F G H I J", FALSE);
    g_assert_true(has_coverage(details->content, "13 paths on 10 sources"));
    close_tab(NULL, details);
    click(source, "local-0");
    details = current(d, lower_group);
    g_assert_nonnull(details);
    await_widget(details, "Sources   A", FALSE);
    g_assert_true(has_coverage(details->content, "4 paths on 1 source"));
    close_tab(NULL, details);
    close_tab(NULL, source);
}

static GtkWidget *graph_control(struct page *p, GType type)
{
    GtkWidget *reset = await_widget(p, "Reset", TRUE);
    GtkWidget *line = gtk_widget_get_parent(reset);
    for (GtkWidget *child = gtk_widget_get_first_child(line); child;
         child = gtk_widget_get_next_sibling(child)) {
        if (g_type_is_a(G_OBJECT_TYPE(child), type))
            return child;
    }
    g_assert_not_reached();
}

static void set_graph_context(struct desk *d, guint n)
{
    struct page *p = cc_new_tab(d, compare, NULL, main_group);
    if (n) {
        char **omitted = d->sources->pdata[11];
        g_hash_table_add(p->omit, g_strdup(omitted[uuid]));
    }
    render(p);
    GtkWidget *pair = await_widget(p, n ? "Disk 2    ↔    Disk 3" : "Disk 1    ↔    Disk 2", TRUE);
    g_assert_true(gtk_widget_grab_focus(pair));
    g_assert_true(gtk_widget_activate(pair));
    while (current(d, main_group) == p)
        pump("keyboard pair selection");
    struct page *matches = current(d, main_group);
    g_assert_cmpint(matches->type, ==, search);
    while (!matches->table)
        pump("selected pair");
    close_tab(NULL, matches);
    g_assert_true(current(d, main_group) == p);
    GtkDropDown *focus = GTK_DROP_DOWN(graph_control(p, GTK_TYPE_DROP_DOWN));
    gtk_drop_down_set_selected(focus, n ? 63 : 1);
    GtkRange *minimum = GTK_RANGE(graph_control(p, GTK_TYPE_SCALE));
    gtk_range_set_value(minimum, n ? 59 : 39);
    g_signal_emit_by_name(minimum, "move-slider", GTK_SCROLL_STEP_FORWARD);
    g_assert_cmpuint(p->comparison.minimum, ==, n ? 60 : 40);
    GtkWidget *go = await_widget(p, "Show block", TRUE);
    gtk_drop_down_set_selected(g_object_get_data(G_OBJECT(go), "rows"), n ? 3 : 1);
    gtk_drop_down_set_selected(g_object_get_data(G_OBJECT(go), "columns"), n ? 4 : 5);
    g_signal_emit_by_name(go, "clicked");
    await_widget(p, n ? "Selected   Disk 2" : "Selected   Disk 1", TRUE);
}

static void check_graph_context(struct desk *d, gboolean partial, gboolean reset)
{
    GtkNotebook *book = GTK_NOTEBOOK(d->books[main_group]);
    guint n = 0;
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i) {
        GtkWidget *widget = gtk_notebook_get_nth_page(book, i);
        struct page *p = g_object_get_data(G_OBJECT(widget), "page");
        if (p->type != compare)
            continue;
        gtk_notebook_set_current_page(book, i);
        GtkWidget *go = await_widget(p, "Show block", TRUE);
        guint row_index = n ? 3 : 1, col_index = n ? 4 : 5;
        g_assert_cmpuint(gtk_drop_down_get_selected(g_object_get_data(G_OBJECT(go), "rows")),
                         ==, row_index);
        g_assert_cmpuint(gtk_drop_down_get_selected(g_object_get_data(G_OBJECT(go), "columns")),
                         ==, col_index);
        g_assert_cmpuint(g_hash_table_size(p->omit), ==, n);
        char **a = d->sources->pdata[n], **b = d->sources->pdata[n + 1];
        g_autofree char *pair = g_strdup_printf("%s,%s", a[uuid], b[uuid]);
        g_assert_cmpstr(p->comparison.pair, ==, pair);
        GtkWidget *selected = await_widget(p, n ? "Selected   Disk 2" : "Selected   Disk 1", TRUE);
        g_assert_nonnull(strstr(gtk_button_get_label(GTK_BUTTON(selected)), "1 groups"));
        GtkRange *minimum = GTK_RANGE(graph_control(p, GTK_TYPE_SCALE));
        GtkDropDown *focus = GTK_DROP_DOWN(graph_control(p, GTK_TYPE_DROP_DOWN));
        g_assert_cmpfloat(gtk_range_get_value(minimum), ==, n ? 60 : 40);
        g_assert_cmpuint(gtk_drop_down_get_selected(focus), ==, n ? (partial ? 0 : 63) : 1);
        if (partial && n)
            g_assert_nonnull(find_widget(p->header, "Graph focus reset", FALSE));
        const char *summary = n ? (partial ? "1 link shown    ·    45 hidden"
                                           : "0 links shown    ·    48 hidden")
                                : (partial ? "10 links shown    ·    36 hidden"
                                           : "11 links shown    ·    37 hidden");
        await_widget(p, summary, FALSE);
        if (partial && !n) {
            /* Drop one endpoint and only the row anchor. The column
             * subject survives in a different block after the shift. */
            g_autofree char *column_id = g_strdup(p->comparison.anchor[1]);
            g_hash_table_add(p->omit, g_strdup(b[uuid]));
            g_hash_table_add(p->omit, g_strdup(p->comparison.anchor[0]));
            render(p);
            await_widget(p, "Show block", TRUE);
            g_assert_nonnull(find_widget(p->header, "Selected pair reset", FALSE));
            g_assert_nonnull(find_widget(p->header, "Matrix rows reset", FALSE));
            g_assert_cmpstr(p->comparison.pair, ==, "");
            g_assert_cmpstr(p->comparison.focus, ==, a[uuid]);
            g_assert_cmpuint(p->comparison.minimum, ==, 40);
            g_assert_cmpuint(p->comparison.start[0], ==, 0);
            g_assert_cmpuint(p->comparison.start[1], ==, 48);
            g_assert_cmpstr(p->comparison.anchor[1], ==, column_id);
        } else if (reset) {
            click(p, "Reset");
            g_assert_cmpuint(gtk_drop_down_get_selected(focus), ==, 0);
            g_assert_cmpfloat(gtk_range_get_value(minimum), ==, 0);
            g_assert_cmpstr(p->comparison.pair, ==, "");
            await_widget(p, partial ? "46 links shown    ·    0 hidden"
                                    : "48 links shown    ·    0 hidden", FALSE);
        }
        ++n;
    }
    g_assert_cmpuint(n, ==, 2);
}

static void check_wide_comparison(struct desk *d)
{
    const char *mode = g_getenv("CC_TEST_WIDE");
    gboolean missing = !strcmp(mode, "missing");
    gboolean absent = !strcmp(mode, "absent");
    if (!strcmp(mode, "counts")) {
        g_assert_cmpuint(d->sources->len, ==, 130);
        struct page *first = NULL;
        for (int planner = 0; planner < 2; ++planner) {
            struct page *p = cc_new_tab(d, planner ? capacity : overview, NULL, main_group);
            if (planner) {
                char **source = g_ptr_array_index(d->sources, 129);
                g_hash_table_add(p->omit, g_strdup(source[uuid]));
            }
            render(p);
            GtkWidget *toggle = await_widget(p, "Verified copy counts", TRUE);
            g_signal_emit_by_name(toggle, "clicked");
            GtkWidget *list = g_object_get_data(G_OBJECT(toggle), "counts");
            g_assert_true(gtk_widget_is_visible(list));
            GListModel *bins = G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(list)));
            g_assert_cmpuint(g_list_model_get_n_items(bins), ==, 8);
            for (guint i = 0; i < 2; ++i) {
                g_autoptr(GtkStringObject) bin = g_list_model_get_item(bins, 3 + 4 * i);
                const char *entry = gtk_string_object_get_string(bin);
                g_assert_true(g_str_has_prefix(entry, i ? "Paths" : "Sources"));
                g_assert_cmpuint(g_ascii_strtoull(entry + 7, NULL, 10), ==,
                                 70 + 3 * i - planner);
            }
            click(p, "Open pair matrix");
            struct page *matrix = current(d, main_group);
            g_assert_cmpint(matrix->type, ==, compare);
            g_assert_cmpuint(g_hash_table_size(matrix->omit), ==, planner);
            await_widget(matrix, "Pair matrix", FALSE);
            await_widget(matrix, planner ? "Exactly 69   ·   1" : "Exactly 70   ·   1", TRUE);
            if (!planner)
                first = matrix;
            else {
                g_assert_true(first != matrix);
                g_assert_cmpuint(g_hash_table_size(first->omit), ==, 0);
            }
        }
        return;
    }
    g_assert_cmpuint(d->sources->len, ==, 70);
    if (!strcmp(mode, "save-context")) {
        set_graph_context(d, 0);
        set_graph_context(d, 1);
        check_graph_context(d, FALSE, FALSE);
        save_layout(d);
        settle();
        return;
    }
    if (!strcmp(mode, "restore-context") || !strcmp(mode, "partial-context")) {
        check_graph_context(d, !strcmp(mode, "partial-context"), TRUE);
        return;
    }
    struct page *home = show(d, overview, NULL, main_group);
    await_widget(home, "Source inventory", FALSE);
    if (missing || absent) {
        g_assert_nonnull(find_widget(
            home->content, missing ? "69 of 70 catalogs available" : "0 of 70 catalogs available",
            FALSE));
        g_assert_null(find_widget(home->content, "ONE SOURCE, OUTSIDE THE PLAN", FALSE));
        struct page *content = show(d, search, NULL, main_group);
        if (absent) {
            await_widget(content, "No catalog available", FALSE);
        } else {
            await_widget(content, "Partial coverage", FALSE);
            g_assert_nonnull(find_widget(content->header, "69 of 70 catalogs available", FALSE));
            GtkWidget *known = gtk_widget_get_first_child(content->table);
            g_assert_nonnull(known);
            g_assert_nonnull(gtk_widget_get_next_sibling(known));
        }
        close_tab(NULL, content);
    }
    if (!missing && !absent)
        check_alias_counts(d);
    struct page *graph = show(d, compare, NULL, main_group);
    if (absent) {
        await_widget(graph, "0 of 70 checked catalogs available", FALSE);
        g_assert_null(find_widget(graph->content, "Pair matrix", FALSE));
        return;
    }
    GtkWidget *go = await_widget(graph, "Show block", TRUE);
    g_assert_nonnull(
        find_widget(graph->content, missing ? "46 links shown" : "48 links shown", FALSE));
    if (missing) {
        g_assert_nonnull(find_widget(graph->content, "69 of 70 checked catalogs available", FALSE));
        g_assert_null(find_widget(graph->content, "Only these two", TRUE));
        g_assert_null(find_widget(graph->content, "Exactly 1", TRUE));
    }
    if (!missing) {
        GtkWidget *matrix = gtk_widget_get_parent(gtk_widget_get_parent(go));
        GtkScrolledWindow *frame = g_object_get_data(G_OBJECT(matrix), "matrix-scroll");
        g_assert_true(GTK_IS_SCROLLED_WINDOW(frame));
        GtkAdjustment *x = gtk_scrolled_window_get_hadjustment(frame);
        GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(frame);
        guint serial = graph->serial;
        do {
            gtk_adjustment_set_value(x, gtk_adjustment_get_upper(x));
            gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
            pump("matrix bottom right corner");
        } while (!find_widget(matrix, "70 / 70", TRUE));
        gtk_adjustment_set_value(y, 0);
        await_widget(graph, "A / 70", TRUE);
        await_widget(graph, "Disk 1    ↔    Disk 70", TRUE);
        g_assert_cmpuint(graph->serial, ==, serial);
        gtk_adjustment_set_value(x, 0);
        await_widget(graph, "A / A", TRUE);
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
