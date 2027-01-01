/* A comparison owns its checked publications independently of the current
 * browser file, draft choices and any live archive checks. */
#include "win_compare.h"
#include "compare_chart.h"

enum comparison_step { matrix, group_rows, member_rows };

struct cc_win_compare {
    struct desk desk;
    struct page page;
    struct cc_compare_actions actions;
    GtkWidget *stack, *sources, *plan, *status, *scroller;
    const char *reader;
    cc_compare_launch launch;
    gpointer data;
    enum comparison_step step;
    guint64 first[3];
    char *dimension, *value, *source, *path;
};

static void release_comparison(gpointer data)
{
    struct cc_win_compare *c = data;
    g_hash_table_unref(c->page.omit);
    g_ptr_array_unref(c->desk.sources);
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
    g_object_set_data(G_OBJECT(c->page.box), "comparison-pair", NULL);
    g_object_set_data(G_OBJECT(c->page.box), "rows", NULL);
    g_object_set_data(G_OBJECT(c->page.box), "columns", NULL);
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

static void query(struct cc_win_compare *c, enum comparison_step step)
{
    c->step = step;
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, (gpointer)c->reader);
    g_ptr_array_add(args, "compare-catalogs");
    c->actions.plan = append_pin(args, gtk_widget_get_first_child(c->plan), "--plan");
    char top[16], left[16], side[16], offset[32], limit[16];
    if (step == matrix) {
        GObject *owner = G_OBJECT(c->page.box);
        g_snprintf(top, sizeof(top), "%u", GPOINTER_TO_UINT(g_object_get_data(owner, "rows")));
        g_snprintf(left, sizeof(left), "%u", GPOINTER_TO_UINT(g_object_get_data(owner, "columns")));
        g_snprintf(side, sizeof(side), "%d", matrix_side);
        g_ptr_array_add(args, "--panel");
        g_ptr_array_add(args, top);
        g_ptr_array_add(args, left);
        g_ptr_array_add(args, side);
        c->first[matrix] = c->page.offset;
    } else {
        g_ptr_array_add(args, step == group_rows ? "--groups" : "--locations");
        g_ptr_array_add(args, step == group_rows ? c->dimension : c->source);
        g_ptr_array_add(args, step == group_rows ? c->value : c->path);
    }
    g_snprintf(offset, sizeof(offset), "%" G_GUINT64_FORMAT, c->first[step]);
    g_snprintf(limit, sizeof(limit), "%d", step == matrix ? combination_page : 100);
    g_ptr_array_add(args, offset);
    g_ptr_array_add(args, limit);
    guint count = 0;
    for (GtkWidget *line = gtk_widget_get_first_child(c->sources); line;
         line = gtk_widget_get_next_sibling(line))
        count += append_pin(args, line, "--catalog");
    if (!count) {
        gtk_label_set_text(GTK_LABEL(c->status), "Add and check at least one catalog in Compare.");
        return;
    }
    g_ptr_array_add(args, NULL);
    c->launch(c->data, (const char *const *)args->pdata);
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
    refresh(data);
}

static void all_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    matching(data, "min-sources", "1");
}

static void back_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    query(data, group_rows);
}

static void page_clicked(GtkWidget *button, gpointer data)
{
    struct cc_win_compare *c = data;
    if (g_object_get_data(G_OBJECT(button), "next"))
        c->first[c->step] += 100;
    else
        c->first[c->step] -= MIN(c->first[c->step], 100);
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
    caption(controls, "sub", "Offline only. Unsaved edits are excluded.");
    c->page.content = column(NULL, 9);
    c->scroller = scroll(c->page.box, c->page.content);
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

static void result_item(struct cc_win_compare *c, const char *text, char **f)
{
    g_auto(GStrv) raw = g_strsplit(text, "\t", -1);
    g_autofree char *file = cc_display_path(f[2]);
    g_autofree char *size = size_text(f[3]);
    char **s = lookup(&c->desk, f[1]);
    GtkWidget *line = row(c->page.content, 8);
    GtkWidget *button = stretch(action(line, file, "link", G_CALLBACK(inspect), c));
    g_object_set_data_full(G_OBJECT(button), "source", g_strdup(f[1]), g_free);
    g_object_set_data_full(G_OBJECT(button), "path", g_strdup(raw[2]), g_free);
    caption(line, "strong", "%s", size);
    caption(line, "sub", "%s %s   ·   %s %s", f[5], !strcmp(f[5], "1") ? "path" : "paths",
            f[6], !strcmp(f[6], "1") ? "source" : "sources");
    g_autofree char *dest = cc_display_path(f[8]);
    caption(c->page.content, "sub", "%s   ·   %s   %s", s ? s[label] : f[1],
            !strcmp(f[7], "no_plan") ? "No plan selected" :
            !strcmp(f[7], "planned") ? "Planned at" : "Outside saved plan", dest);
    gtk_widget_set_tooltip_text(button, f[4]);
}

static void result_rows(struct cc_win_compare *c, char **lines)
{
    GtkWidget *box = c->page.content;
    GtkWidget *nav = row(box, 6);
    action(nav, "Back to overlap", "border", G_CALLBACK(overview_clicked), c);
    if (c->step == member_rows) {
        action(nav, "Back to groups", "border", G_CALLBACK(back_clicked), c);
        caption(box, "strong", "Recorded locations");
    } else {
        caption(box, "strong", "Matching files");
        caption(box, "sub", "Select a file to see all its paths in the checked sources.");
    }
    gboolean more = FALSE;
    guint64 start = c->first[c->step];
    guint shown = 0;
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 2);
        if (!f)
            continue;
        guint n = g_strv_length(f);
        if (!strcmp(f[0], "group") && n >= 9) {
            result_item(c, lines[i], f);
            ++shown;
        } else if (!strcmp(f[0], "more")) {
            more = !strcmp(f[1], "1");
        } else if (!strcmp(f[0], "key") && n >= 3) {
            g_autofree char *bytes = size_text(f[2]);
            caption(box, "sub", "%s   ·   Verified SHA-512", bytes);
            gtk_label_set_selectable(GTK_LABEL(caption(box, "mono", "%s", f[1])), TRUE);
        } else if (!strcmp(f[0], "page") && n >= 4) {
            caption(box, "strong", "%s %s   ·   %s %s", f[1], !strcmp(f[1], "1") ? "path" : "paths",
                    f[3], !strcmp(f[3], "1") ? "source" : "sources");
            more = start + 100 < g_ascii_strtoull(f[1], NULL, 10);
        } else if (!strcmp(f[0], "location") && n >= 10) {
            g_autofree char *path = cc_display_path(f[3]);
            caption(box, "strong", "%s   ·   %s", f[2], f[1]);
            gtk_label_set_selectable(GTK_LABEL(caption(box, NULL, "%s", path)), TRUE);
            caption(box, "sub", "Mode %s   ·   UID %s   ·   GID %s   ·   Modified %s ns",
                    f[4], f[5], f[6], f[7]);
            ++shown;
        }
    }
    if (shown)
        caption(nav, "sub", "%" G_GUINT64_FORMAT "–%" G_GUINT64_FORMAT, start + 1, start + shown);
    else
        caption(box, "sub", "No matching files.");
    if (start)
        action(nav, "Previous matches", "border", G_CALLBACK(page_clicked), c);
    if (more) {
        GtkWidget *next = action(nav, "Next matches", "border", G_CALLBACK(page_clicked), c);
        g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
    }
}

void cc_win_compare_result(struct cc_win_compare *c, char **lines)
{
    clear_results(c);
    if (!lines)
        return;
    GtkWidget *box = c->page.content;
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 2);
        if (!f)
            continue;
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
            if (c->actions.plan)
                caption(box, "strong", "Compare · %s %s    /    Saved %s project · %s %s",
                        f[1], selected, f[3], f[2], expected);
            else
                caption(box, "strong", "Compare · %s %s    /    No plan selected", f[1], selected);
            if (!strcmp(f[4], "partial"))
                caption(box, "gold", "Partial coverage. Pending files or a required scan can change the results.");
        } else if (!strcmp(f[0], "total") && f[2]) {
            g_autofree char *amount = size_text(f[2]);
            caption(box, "strong", "Verified union   ·   %s groups   ·   %s", f[1], amount);
        } else if (c->actions.plan && !strcmp(f[0], "outside") && f[2]) {
            g_autofree char *amount = size_text(f[2]);
            caption(box, "sub", "Outside saved plan   ·   %s groups   ·   %s", f[1], amount);
        }
    }
    if (c->step == matrix)
        cc_compare_rows(&c->desk, &c->page, lines);
    else
        result_rows(c, lines);
    gtk_label_set_text(GTK_LABEL(c->status), "Offline comparison. Originals and archive files were not checked.");
}
