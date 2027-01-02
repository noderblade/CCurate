/* A comparison owns its checked publications independently of the current
 * browser file, draft choices and any live archive checks. */
#include "win_compare.h"
#include "compare_chart.h"
#include "usage.h"
#include "row_window.h"

enum comparison_step { matrix, group_rows, member_rows, search_rows, disk_tree };

struct cc_win_compare {
    struct desk desk;
    struct page page, usage;
    struct cc_usage_actions tree;
    gboolean output_tree, from_tree, from_search, extending_tree;
    GtkWidget *expression, *mode;
    char *applied;
    struct cc_compare_actions actions;
    GtkWidget *stack, *sources, *plan, *status, *scroller;
    const char *reader;
    cc_compare_launch launch;
    gpointer data;
    enum comparison_step step;
    guint64 first[disk_tree];
    char *dimension, *value, *source, *path;
};

static void release_comparison(gpointer data)
{
    struct cc_win_compare *c = data;
    g_hash_table_unref(c->page.omit);
    g_string_free(c->desk.log, TRUE);
    g_ptr_array_unref(c->usage.back);
    g_free(c->usage.id);
    g_free(c->usage.path);
    g_ptr_array_unref(c->desk.sources);
    g_free(c->applied);
    g_free(c->dimension);
    g_free(c->value);
    g_free(c->source);
    g_free(c->path);
    g_free(c);
}

void cc_win_browser(struct cc_win_compare *c)
{
    gtk_stack_set_visible_child_name(GTK_STACK(c->stack), "browser");
}

static void clear_results(struct cc_win_compare *c)
{
    g_object_set_data(G_OBJECT(c->page.box), "row-response", NULL);
    cc_panel_scroll(c->scroller);
    clear_box(c->page.content);
    g_ptr_array_set_size(c->desk.sources, 0);
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(c->scroller)), 0);
    gtk_adjustment_set_value(gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(c->scroller)), 0);
}

static void choices_changed(GtkWidget *widget, gpointer data)
{
    (void)widget;
    struct cc_win_compare *c = data;
    clear_results(c);
    c->page.offset = 0;
    c->step = matrix;
    c->from_tree = c->from_search = FALSE;
    g_ptr_array_set_size(c->usage.back, 0);
    g_object_set_data(G_OBJECT(c->page.box), "expanded", NULL);
    c->page.comparison = (struct cc_compare_view){0};
    caption(c->page.content, "sub", "Review the checked catalogs, then select Compare sources.");
}

static void remove_choice(GtkWidget *button, gpointer data)
{
    struct cc_win_compare *c = data;
    GtkWidget *line = gtk_widget_get_parent(button);
    gtk_box_remove(GTK_BOX(gtk_widget_get_parent(line)), line);
    choices_changed(NULL, c);
}

static void save_pin(GtkWidget *widget, const char *file, const char *token)
{
    g_object_set_data_full(G_OBJECT(widget), "file", g_strdup(file), g_free);
    g_object_set_data_full(G_OBJECT(widget), "token", g_strdup(token), g_free);
}

static void add_choice(GtkWidget *button, gpointer data)
{
    struct cc_win_compare *c = data;
    const char *file = g_object_get_data(G_OBJECT(button), "file");
    const char *token = g_object_get_data(G_OBJECT(button), "token");
    const char *title = g_object_get_data(G_OBJECT(button), "title");
    gboolean project = g_object_get_data(G_OBJECT(button), "project") != NULL;
    GtkWidget *box = project ? c->plan : c->sources;
    gtk_stack_set_visible_child_name(GTK_STACK(c->stack), "compare");
    if (project) {
        clear_box(box);
    } else {
        for (GtkWidget *line = gtk_widget_get_first_child(box); line;
             line = gtk_widget_get_next_sibling(line)) {
            if (!g_strcmp0(file, g_object_get_data(G_OBJECT(line), "file"))) {
                if (g_strcmp0(token, g_object_get_data(G_OBJECT(line), "token"))) {
                    gtk_label_set_text(GTK_LABEL(c->status),
                                       "Remove the previous publication before adding this one.");
                } else {
                    gtk_check_button_set_active(GTK_CHECK_BUTTON(gtk_widget_get_first_child(line)), TRUE);
                }
                return;
            }
        }
    }
    GtkWidget *line = row(box, 6);
    save_pin(line, file, token);
    GtkWidget *check = put(line, gtk_check_button_new(), NULL);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(check), TRUE);
    cc_control_name(check, title);
    g_signal_connect(check, "toggled", G_CALLBACK(choices_changed), c);
    GtkWidget *text = stretch(column(line, 2));
    caption(text, "strong", "%s", title);
    caption(text, "sub", "%s", file);
    caption(text, "small", "%s", token);
    action(line, project ? "Remove plan" : "Remove source", "link", G_CALLBACK(remove_choice), c);
    choices_changed(NULL, c);
}

void cc_win_compare_offer(struct cc_win_compare *c, GtkWidget *box, const char *file,
                          const char *token, const char *title, gboolean plan)
{
    GtkWidget *button = action(box, plan ? "Use saved plan in comparison" : "Add to comparison",
                               "border", G_CALLBACK(add_choice), c);
    save_pin(button, file, token);
    g_object_set_data_full(G_OBJECT(button), "title", g_strdup(title ? title : file), g_free);
    g_object_set_data(G_OBJECT(button), "project", GINT_TO_POINTER(plan));
}

static gboolean append_pin(GPtrArray *args, GtkWidget *line, const char *flag)
{
    if (!line || !gtk_check_button_get_active(GTK_CHECK_BUTTON(gtk_widget_get_first_child(line))))
        return FALSE;
    g_ptr_array_add(args, (gpointer)flag);
    g_ptr_array_add(args, g_object_get_data(G_OBJECT(line), "file"));
    g_ptr_array_add(args, g_object_get_data(G_OBJECT(line), "token"));
    return TRUE;
}

static gboolean checked_catalogs(struct cc_win_compare *c, GPtrArray *args)
{
    guint count = 0;
    for (GtkWidget *line = gtk_widget_get_first_child(c->sources); line;
         line = gtk_widget_get_next_sibling(line))
        count += append_pin(args, line, "--catalog");
    if (!count)
        gtk_label_set_text(GTK_LABEL(c->status), "Add and check at least one catalog in Compare.");
    return count > 0;
}

static void query(struct cc_win_compare *c, enum comparison_step step)
{
    c->extending_tree = FALSE;
    if (!cc_rows_fetched(&c->page) && step != matrix)
        c->first[step] = 0;
    if (step == member_rows && c->from_tree && c->output_tree) {
        GtkWidget *line = gtk_widget_get_first_child(c->plan);
        g_autofree char *position = g_strdup_printf("%" G_GUINT64_FORMAT, c->first[member_rows]);
        const char *request[] = {c->reader, "--publication", g_object_get_data(G_OBJECT(line), "token"),
                                 "project-origins", g_object_get_data(G_OBJECT(line), "file"),
                                 c->path, position, "100", NULL};
        c->step = step;
        c->launch(c->data, request);
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, (gpointer)c->reader);
    g_ptr_array_add(args, step == search_rows ? "search-catalogs" : "compare-catalogs");
    c->actions.plan = append_pin(args, gtk_widget_get_first_child(c->plan), "--plan");
    char top[16], left[16], side[16], offset[32], limit[16];
    if (step == matrix) {
        g_snprintf(top, sizeof(top), "%u", c->page.comparison.start[0]);
        g_snprintf(left, sizeof(left), "%u", c->page.comparison.start[1]);
        g_snprintf(side, sizeof(side), "%d", matrix_side);
        g_ptr_array_add(args, "--panel");
        g_ptr_array_add(args, top);
        g_ptr_array_add(args, left);
        g_ptr_array_add(args, side);
        c->first[matrix] = c->page.offset;
    } else if (step == search_rows) {
        g_ptr_array_add(args, c->applied);
    } else {
        g_ptr_array_add(args, step == group_rows ? "--groups" : "--locations");
        g_ptr_array_add(args, step == group_rows ? c->dimension : c->source);
        g_ptr_array_add(args, step == group_rows ? c->value : c->path);
    }
    g_snprintf(offset, sizeof(offset), "%" G_GUINT64_FORMAT, c->first[step]);
    g_snprintf(limit, sizeof(limit), "%d", step == matrix ? combination_page : 100);
    g_ptr_array_add(args, offset);
    g_ptr_array_add(args, limit);
    if (!checked_catalogs(c, args))
        return;
    c->step = step;
    if (step != member_rows) {
        c->from_tree = FALSE;
        c->from_search = step == search_rows;
    }
    g_ptr_array_add(args, NULL);
    c->launch(c->data, (const char *const *)args->pdata);
}

static void load_tree(struct cc_win_compare *c)
{
    static const char *const orders[] = {"bytes", "files", "name", "distinct", "repeats", "unverified"};
    struct page *p = &c->usage;
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, (gpointer)c->reader);
    g_ptr_array_add(args, "disk-usage");
    c->tree.plan = append_pin(args, gtk_widget_get_first_child(c->plan), "--plan");
    char depth[8];
    g_snprintf(depth, sizeof(depth), "%u", p->usage_depth);
    const char *position = p->back->len ? p->back->pdata[p->back->len - 1] : "-";
    g_autofree char *cursor = g_uri_escape_string(position, ":/", FALSE);
    g_autofree char *path = g_uri_escape_string(*p->path ? p->path : ".", "/", FALSE);
    g_autofree char *order = g_strconcat(p->sort_key & REVERSE_ORDER ? "reverse-" : "",
                                        orders[p->sort_key & ORDER_MASK], NULL);
    g_ptr_array_add(args, depth);
    g_ptr_array_add(args, order);
    g_ptr_array_add(args, cursor);
    g_ptr_array_add(args, c->output_tree ? "plan" : *p->id ? p->id : "-");
    g_ptr_array_add(args, path);
    if (c->output_tree) {
        if (!c->tree.plan) {
            gtk_label_set_text(GTK_LABEL(c->status), "Choose a saved plan to measure.");
            return;
        }
    } else if (!checked_catalogs(c, args)) {
        return;
    }
    c->step = disk_tree;
    c->extending_tree = p->back->len != 0;
    c->from_search = FALSE;
    g_ptr_array_add(args, NULL);
    c->launch(c->data, (const char *const *)args->pdata);
}

static void tree_start(GtkWidget *button, gpointer data)
{
    struct cc_win_compare *c = data;
    gboolean virtual_tree = g_object_get_data(G_OBJECT(button), "output") != NULL;
    if (virtual_tree) {
        GtkWidget *line = gtk_widget_get_first_child(c->plan);
        if (!line || !gtk_check_button_get_active(GTK_CHECK_BUTTON(gtk_widget_get_first_child(line)))) {
            gtk_label_set_text(GTK_LABEL(c->status), "Choose a saved plan to measure.");
            return;
        }
    } else {
        g_autoptr(GPtrArray) checked = g_ptr_array_new();
        if (!checked_catalogs(c, checked))
            return;
    }
    c->output_tree = virtual_tree;
    replace(&c->usage.id, "");
    replace(&c->usage.path, "");
    g_ptr_array_set_size(c->usage.back, 0);
    load_tree(c);
}

static void tree_open(gpointer data, char **r)
{
    struct cc_win_compare *c = data;
    if (!strcmp(r[2], "dir")) {
        replace(&c->usage.id, r[3]);
        replace(&c->usage.path, r[4]);
        g_ptr_array_set_size(c->usage.back, 0);
        load_tree(c);
        return;
    }
    if (!c->output_tree && !strcmp(r[7], "0")) {
        gtk_label_set_text(GTK_LABEL(c->status), !strcmp(r[5], "0")
                           ? "Empty file. Tracked by its original path."
                           : "Unverified file. Retry its hash before comparing locations.");
        return;
    }
    replace(&c->source, r[3]);
    g_free(c->path);
    c->path = g_uri_escape_string(r[4], "/", FALSE);
    c->first[member_rows] = 0;
    c->from_tree = TRUE;
    query(c, member_rows);
}

static void tree_up(gpointer data)
{
    struct cc_win_compare *c = data;
    struct page *p = &c->usage;
    if (*p->path) {
        char *slash = strrchr(p->path, '/');
        if (slash)
            *slash = 0;
        else
            *p->path = 0;
    } else if (*p->id) {
        *p->id = 0;
    } else {
        return;
    }
    g_ptr_array_set_size(p->back, 0);
    load_tree(c);
}

static void tree_page(gpointer data, const char *cursor)
{
    struct cc_win_compare *c = data;
    if (c->step != disk_tree || c->extending_tree || !cursor || !*cursor ||
        !gtk_widget_is_sensitive(c->page.box))
        return;
    /* The cursor belongs only to this continuation. Reordering, navigation
     * and changing the measure all start a fresh measurement at the root. */
    g_ptr_array_add(c->usage.back, g_strdup(cursor));
    load_tree(c);
    g_ptr_array_set_size(c->usage.back, 0);
}

static void tree_order(gpointer data, guint order)
{
    struct cc_win_compare *c = data;
    c->usage.sort_key = order;
    g_ptr_array_set_size(c->usage.back, 0);
    load_tree(c);
}

static void tree_parent(GtkWidget *button, gpointer data)
{
    (void)button;
    tree_up(data);
}

static void tree_measure(GtkWidget *button, gpointer data)
{
    (void)button;
    struct cc_win_compare *c = data;
    c->usage.usage_measure = !c->usage.usage_measure;
    load_tree(c);
}

static void tree_depth(GtkSpinButton *spin, gpointer data)
{
    struct cc_win_compare *c = data;
    c->usage.usage_depth = gtk_spin_button_get_value_as_int(spin);
    load_tree(c);
}

static gboolean tree_key(GtkEventControllerKey *keys, guint key, guint code,
                         GdkModifierType state, gpointer data)
{
    (void)keys;
    (void)code;
    struct cc_win_compare *c = data;
    if (c->step != disk_tree)
        return FALSE;
    if ((state & GDK_ALT_MASK) && key == GDK_KEY_Left) {
        tree_up(c);
        return TRUE;
    }
    guint lower = gdk_keyval_to_lower(key);
    if ((state & GDK_CONTROL_MASK) && (state & GDK_SHIFT_MASK) && lower == GDK_KEY_s) {
        tree_order(c, c->usage.sort_key ^ REVERSE_ORDER);
        return TRUE;
    }
    if ((state & GDK_CONTROL_MASK) && (state & GDK_ALT_MASK) &&
        (lower == GDK_KEY_w || lower == GDK_KEY_l)) {
        cc_usage_chart_action(&c->usage, lower);
        return TRUE;
    }
    return cc_usage_tree_key(&c->usage, key, state);
}

static void refresh(gpointer data)
{
    query(data, matrix);
}

static void matching(gpointer data, const char *dimension, const char *value)
{
    struct cc_win_compare *c = data;
    replace(&c->dimension, dimension);
    replace(&c->value, value);
    c->first[group_rows] = 0;
    query(c, group_rows);
}

static void inspect(GtkWidget *button, gpointer data)
{
    struct cc_win_compare *c = data;
    replace(&c->source, g_object_get_data(G_OBJECT(button), "source"));
    replace(&c->path, g_object_get_data(G_OBJECT(button), "path"));
    c->first[member_rows] = 0;
    query(c, member_rows);
}

static void overview_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    struct cc_win_compare *c = data;
    c->page.offset = 0;
    refresh(c);
}

static void all_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    matching(data, "min-sources", "1");
}

/* Keep the applied expression independent of text being edited. The
 * shared parser handles literal byte escapes only in compound expressions. */
static void search_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    struct cc_win_compare *c = data;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(c->expression));
    guint mode = gtk_drop_down_get_selected(GTK_DROP_DOWN(c->mode));
    const char *term = mode == 1 ? "distinct:yes" : mode == 2 ? "status:unverified" : NULL;
    g_autoptr(GString) expression = g_string_new(NULL);
    if (!term) {
        g_string_append(expression, *text ? text : "? kind:file");
    } else if (g_str_has_prefix(text, "? ")) {
        g_string_append_printf(expression, "%s %s", text, term);
    } else {
        g_string_append_printf(expression, "? %s", term);
        if (*text) {
            size_t marks = strspn(text, "?");
            if (marks > 1 && text[marks] == ' ')
                ++text;
            g_string_append(expression, " path:\"");
            for (; *text; ++text) {
                if (*text == '\\' || *text == '"')
                    g_string_append_c(expression, '\\');
                g_string_append_c(expression, *text);
            }
            g_string_append_c(expression, '"');
        }
    }
    replace(&c->applied, expression->str);
    c->first[search_rows] = 0;
    query(c, search_rows);
}

static void back_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    struct cc_win_compare *c = data;
    if (c->from_tree)
        load_tree(c);
    else
        query(c, c->from_search ? search_rows : group_rows);
}

static void more_matches(struct page *p, GtkWidget *list, guint64 first)
{
    struct cc_win_compare *c = g_object_get_data(G_OBJECT(p->box), "compare-controller");
    g_object_set_data(G_OBJECT(p->box), "row-response", list);
    c->first[c->step] = first;
    query(c, c->step);
}

struct cc_win_compare *cc_win_compare_new(GtkWidget *parent, GtkWidget *browser, GtkWidget *status,
                                          const char *reader, cc_compare_launch launch, gpointer data)
{
    struct cc_win_compare *c = g_new0(struct cc_win_compare, 1);
    c->reader = reader;
    c->status = status;
    c->launch = launch;
    c->data = data;
    c->desk.sources = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    c->desk.log = g_string_new(NULL);
    c->desk.status = status;
    c->page.omit = g_hash_table_new(g_str_hash, g_str_equal);
    c->actions = (struct cc_compare_actions){matching, refresh, c, FALSE};
    GtkWidget *switcher = put(parent, gtk_stack_switcher_new(), NULL);
    c->stack = put(parent, gtk_stack_new(), NULL);
    gtk_widget_set_vexpand(c->stack, TRUE);
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(c->stack));
    gtk_stack_add_titled(GTK_STACK(c->stack), browser, "browser", "Browser");
    c->page.box = row(NULL, 12);
    gtk_stack_add_titled(GTK_STACK(c->stack), c->page.box, "compare", "Compare catalogs");
    g_object_set_data(G_OBJECT(c->page.box), "compare-actions", &c->actions);
    g_object_set_data_full(G_OBJECT(c->page.box), "compare-controller", c, release_comparison);
    GtkWidget *controls = column(NULL, 9);
    GtkWidget *panel = scroll(c->page.box, controls);
    gtk_widget_set_size_request(panel, 265, -1);
    gtk_widget_set_hexpand(panel, FALSE);
    caption(controls, "strong", "Checked sources");
    caption(controls, "sub", "Add open catalogs from Browser.");
    c->sources = column(controls, 5);
    caption(controls, "strong", "Optional saved plan");
    c->plan = column(controls, 5);
    action(controls, "Compare sources", "primary", G_CALLBACK(overview_clicked), c);
    action(controls, "All verified groups", "border", G_CALLBACK(all_clicked), c);
    action(controls, "Disk Usage", "border", G_CALLBACK(tree_start), c);
    GtkWidget *plan_button = action(controls, "Saved plan usage", "border", G_CALLBACK(tree_start), c);
    g_object_set_data(G_OBJECT(plan_button), "output", GINT_TO_POINTER(1));
    caption(controls, "strong", "Find across sources");
    c->expression = input(controls, "Path or ? name:trip size:1MiB..", "");
    cc_control_name(c->expression, "Search expression");
    const char *modes[] = {"Matching paths", "Distinct nonempty files", "Unverified files", NULL};
    c->mode = put(controls, gtk_drop_down_new_from_strings(modes), NULL);
    cc_control_name(c->mode, "Search results");
    GtkWidget *find = action(controls, "Search catalogs", "border", G_CALLBACK(search_clicked), c);
    g_object_set_data(G_OBJECT(find), "expression", c->expression);
    g_object_set_data(G_OBJECT(find), "mode", c->mode);
    g_signal_connect(c->expression, "activate", G_CALLBACK(search_clicked), c);
    caption(controls, "sub", "Search counts include only the checked catalogs.");
    caption(controls, "sub", "Offline only. Unsaved edits are excluded.");
    c->page.desk = &c->desk;
    c->page.header = c->page.content = column(NULL, 9);
    c->scroller = scroll(c->page.box, c->page.content);
    c->tree = (struct cc_usage_actions){tree_open, tree_up, tree_page, tree_order, c, FALSE};
    c->usage = (struct page){.desk = &c->desk, .box = c->page.box, .header = c->page.content,
                             .content = c->page.content, .usage_depth = 3,
                             .back = g_ptr_array_new_with_free_func(g_free)};
    g_object_set_data(G_OBJECT(c->page.box), "usage-actions", &c->tree);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(tree_key), c);
    gtk_widget_add_controller(c->page.content, keys);
    choices_changed(NULL, c);
    return c;
}

/* Supply just the fields the comparison chart uses. Keep all roots
 * offline and expose the last scan even when no project is selected. */
static void add_source_row(struct cc_win_compare *c, char **f)
{
    char **s = g_new0(char *, scan_timestamp + 2);
    for (int i = 0; i <= scan_timestamp; ++i) {
        const char *value = i == uuid ? f[1] : i == label ? f[2] : i == groups ? f[3] :
                            i == distinct ? f[4] : i == pending ? f[5] :
                            i == scan_timestamp ? f[6] : "";
        s[i] = g_strdup(value);
    }
    g_ptr_array_add(c->desk.sources, s);
}

static void result_item(struct cc_win_compare *c, GtkWidget *item, const char *text, char **f)
{
    g_auto(GStrv) raw = g_strsplit(text, "\t", -1);
    g_autofree char *file = cc_display_path(f[2]);
    g_autofree char *size = size_text(f[3]);
    char **s = lookup(&c->desk, f[1]);
    GtkWidget *line = row(item, 8);
    if (*f[4]) {
        GtkWidget *button = stretch(action(line, file, "link", G_CALLBACK(inspect), c));
        g_object_set_data_full(G_OBJECT(button), "source", g_strdup(f[1]), g_free);
        g_object_set_data_full(G_OBJECT(button), "path", g_strdup(raw[2]), g_free);
        gtk_widget_set_tooltip_text(button, f[4]);
        caption(line, "strong", "%s", size);
        caption(line, "sub", "%s %s   ·   %s %s", f[5], !strcmp(f[5], "1") ? "path" : "paths",
                f[6], !strcmp(f[6], "1") ? "source" : "sources");
    } else {
        GtkWidget *name = stretch(caption(line, "strong", "%s", file));
        gtk_label_set_selectable(GTK_LABEL(name), TRUE);
        if (!strcmp(f[9], "file"))
            caption(line, "strong", "%s", size);
    }
    g_autofree char *dest = cc_display_path(f[8]);
    caption(item, "sub", "%s   ·   %s   %s", s ? s[label] : f[1],
            !strcmp(f[7], "no_plan") ? "No plan selected" :
            !strcmp(f[7], "planned") ? "Planned at" : "Outside saved plan", dest);
    if (c->step == search_rows) {
        caption(item, "small", "%s   ·   %s   %s   ·   Modified %s ns",
                f[9], f[10], f[12], f[13]);
        const int issues[] = {11, 14, 15};
        for (guint i = 0; i < G_N_ELEMENTS(issues); ++i)
            if (*f[issues[i]])
                caption(item, "gold", "%s", f[issues[i]]);
    }
}

static void result_rows(struct cc_win_compare *c, char **lines)
{
    GtkWidget *box = c->page.content;
    guint64 start = c->first[c->step];
    GtkWidget *list = cc_rows_fetched(&c->page);
    GtkWidget *rows = column(NULL, 9);
    GtkWidget *nav = list ? NULL : row(box, 6);
    if (nav)
        action(nav, "Back to overlap", "border", G_CALLBACK(overview_clicked), c);
    if (nav && c->step == member_rows) {
        action(nav, c->from_tree ? "Back to Disk Usage" :
                    c->from_search ? "Back to search" : "Back to groups",
               "border", G_CALLBACK(back_clicked), c);
        caption(box, "strong", c->from_tree && c->output_tree
                               ? "Saved project origins" : "Recorded locations");
        if (c->from_tree && c->output_tree)
            caption(box, "mono", "%s", c->path);
    } else if (nav && c->step == search_rows) {
        caption(box, "strong", "Search results");
        gtk_label_set_selectable(GTK_LABEL(caption(box, "mono", "%s", c->applied)), TRUE);
    } else if (nav) {
        caption(box, "strong", "Matching files");
        caption(box, "sub", "Select a file to see all its paths in the checked sources.");
    }
    gboolean more = FALSE;
    guint shown = 0;
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 2);
        if (!f)
            continue;
        guint n = g_strv_length(f);
        if ((!strcmp(f[0], "group") && n >= 9 && *f[4]) ||
            (!strcmp(f[0], "match") && n >= 16)) {
            result_item(c, column(rows, 5), lines[i], f);
            ++shown;
        } else if (!strcmp(f[0], "more")) {
            more = !strcmp(f[1], "1");
        } else if (nav && !strcmp(f[0], "results") && n >= 6) {
            caption(nav, "strong", "%s %s", f[1], !strcmp(f[1], "1") ? "result" : "results");
            caption(box, "sub", "All results   ·   %s unverified   ·   %s empty files", f[4], f[5]);
        } else if (nav && !strcmp(f[0], "key") && n >= 3) {
            g_autofree char *bytes = size_text(f[2]);
            caption(box, "sub", "%s   ·   Verified SHA-512", bytes);
            gtk_label_set_selectable(GTK_LABEL(caption(box, "mono", "%s", f[1])), TRUE);
        } else if (!strcmp(f[0], "page") && n >= 4) {
            if (nav)
                caption(box, "strong", "%s %s   ·   %s %s", f[1],
                        !strcmp(f[1], "1") ? "path" : "paths", f[3],
                        !strcmp(f[3], "1") ? "source" : "sources");
            more = start + 100 < g_ascii_strtoull(f[1], NULL, 10);
        } else if (!strcmp(f[0], "page") && n == 3) {
            if (nav)
                caption(box, "strong", "%s recorded origins", f[1]);
            more = start + 100 < g_ascii_strtoull(f[1], NULL, 10);
        } else if ((!strcmp(f[0], "alias") || !strcmp(f[0], "preferred")) && n >= 9) {
            GtkWidget *item = column(rows, 5);
            g_autofree char *path = cc_display_path(f[3]);
            caption(item, "strong", "%s   ·   %s   ·   %s", f[2], f[1], f[0]);
            gtk_label_set_selectable(GTK_LABEL(caption(item, NULL, "%s", path)), TRUE);
            caption(item, "sub", "Mode %s   ·   UID %s   ·   GID %s   ·   Modified %s ns",
                    f[5], f[6], f[7], f[8]);
            ++shown;
        } else if (!strcmp(f[0], "location") && n >= 10) {
            GtkWidget *item = column(rows, 5);
            g_autofree char *path = cc_display_path(f[3]);
            caption(item, "strong", "%s   ·   %s", f[2], f[1]);
            gtk_label_set_selectable(GTK_LABEL(caption(item, NULL, "%s", path)), TRUE);
            caption(item, "sub", "Mode %s   ·   UID %s   ·   GID %s   ·   Modified %s ns",
                    f[4], f[5], f[6], f[7]);
            ++shown;
        }
    }
    if (!shown && !list)
        caption(box, "sub", c->from_tree && c->output_tree
                            ? "No recorded origins in this saved project." : "No matching files.");
    if (list) {
        cc_rows_extend(list, rows, start, shown, more);
    } else {
        cc_file_scroll(c->scroller);
        cc_rows_stream(&c->page, box, rows, shown, more, more_matches);
    }
}

static void tree_result(struct cc_win_compare *c, char **lines)
{
    struct page *p = &c->usage;
    GtkWidget *nav = row(p->content, 8);
    if (*p->id || *p->path)
        action(nav, "Up one level", "border", G_CALLBACK(tree_parent), c);
    char **s = lookup(&c->desk, p->id);
    g_autofree char *path = cc_display_path(p->path);
    stretch(caption(nav, "strong", "%s    /    %s",
                    c->output_tree ? "Saved virtual output" : s ? s[label] : "Checked sources", path));
    action(nav, p->usage_measure ? "Size by bytes" : "Size by files", "border",
           G_CALLBACK(tree_measure), c);
    caption(nav, "sub", "Levels");
    GtkWidget *depth = put(nav, gtk_spin_button_new_with_range(1, 5, 1), NULL);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(depth), p->usage_depth);
    cc_control_name(depth, "Displayed levels");
    g_signal_connect(depth, "value-changed", G_CALLBACK(tree_depth), c);
    cc_usage_render_tree(p, lines);
    gtk_label_set_text(GTK_LABEL(c->status), "Offline Disk Usage. Logical file lengths only.");
}

void cc_win_compare_result(struct cc_win_compare *c, char **lines)
{
    if (c->extending_tree) {
        c->extending_tree = FALSE;
        if (c->step != disk_tree || !lines)
            return;
        while (*lines && !g_str_has_prefix(*lines, "balance\t"))
            ++lines;
        gboolean complete = *lines && cc_usage_extend(&c->usage, lines);
        gtk_label_set_text(GTK_LABEL(c->status),
                           complete ? "Offline Disk Usage. Logical file lengths only."
                                    : "Cannot extend this view. Open Disk Usage again.");
        return;
    }
    GtkWidget *list = cc_rows_fetched(&c->page);
    if (list) {
        if (lines) {
            if (c->step == matrix)
                cc_append_combinations(&c->page, lines);
            else
                result_rows(c, lines);
            gtk_label_set_text(GTK_LABEL(c->status), "Offline results from the checked publications.");
        } else {
            cc_rows_problem(list, "Cannot read further results. Repeat the query.");
        }
        g_object_set_data(G_OBJECT(c->page.box), "row-response", NULL);
        return;
    }
    clear_results(c);
    if (!lines)
        return;
    GtkWidget *box = c->page.content;
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 2);
        if (!f)
            continue;
        if (!strcmp(f[0], "balance") && c->step == disk_tree) {
            tree_result(c, lines + i);
            return;
        }
        if (!strcmp(f[0], "source") && g_strv_length(f) >= 8) {
            add_source_row(c, f);
            if (strcmp(f[7], "0"))
                caption(box, "sub", "%s   ·   %s recorded exclusion rules", f[2], f[7]);
        } else if (!strcmp(f[0], "overlap") && f[2]) {
            char **a = lookup(&c->desk, f[1]), **b = lookup(&c->desk, f[2]);
            caption(box, "gold", "%s and %s have overlapping recorded roots. "
                                 "Separate physical copies are unconfirmed.",
                    a ? a[label] : f[1], b ? b[label] : f[2]);
        } else if (!strcmp(f[0], "scope") && g_strv_length(f) >= 5) {
            const char *selected = !strcmp(f[1], "1") ? "source" : "sources";
            const char *expected = !strcmp(f[2], "1") ? "source" : "sources";
            if (c->step == disk_tree)
                caption(box, "strong", "%s", c->output_tree ? "Saved plan usage"
                                                : c->tree.plan ? "Disk Usage · Saved plan coverage"
                                                               : "Disk Usage · No plan selected");
            else if (c->step == search_rows)
                caption(box, "strong", "Search · %s %s   /   %s", f[1], selected,
                        c->actions.plan && !strcmp(f[1], f[2]) ? "All linked catalogs"
                                                                : "Checked catalogs only");
            else if (c->actions.plan)
                caption(box, "strong", "Compare · %s %s    /    Saved %s project · %s %s",
                        f[1], selected, f[3], f[2], expected);
            else
                caption(box, "strong", "Compare · %s %s    /    No plan selected", f[1], selected);
            if (c->actions.plan && (c->step == search_rows || c->step == member_rows) &&
                strcmp(f[1], f[2]))
                caption(box, "gold", "Partial project. Counts and matches cover %s of %s sources.", f[1], f[2]);
            else if (!strcmp(f[4], "partial"))
                caption(box, "gold", "Partial coverage. Pending files or a required scan can change the results.");
        } else if (!strcmp(f[0], "total") && f[2]) {
            g_autofree char *amount = size_text(f[2]);
            caption(box, "strong", "Verified union   ·   %s groups   ·   %s", f[1], amount);
        } else if (c->actions.plan && !strcmp(f[0], "outside") && f[2]) {
            g_autofree char *amount = size_text(f[2]);
            caption(box, "sub", "Outside saved plan   ·   %s groups   ·   %s", f[1], amount);
        }
    }
    if (c->step == disk_tree) {
        gtk_label_set_text(GTK_LABEL(c->status), "The reader did not return Disk Usage totals.");
        return;
    }
    if (c->step == matrix)
        cc_compare_rows(&c->desk, &c->page, lines);
    else
        result_rows(c, lines);
    gtk_label_set_text(GTK_LABEL(c->status), c->step == search_rows
                       ? "Offline search. Select a verified nonempty match for locations in scope."
                       : "Offline comparison. Originals and archive files were not checked.");
}
