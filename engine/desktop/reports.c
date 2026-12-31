#include "ui.h"
#include "usage.h"
#include "marks.h"

static const char *usage_measure(const struct page *p)
{
    static const char *const names[] = {"logical",  "files",  "distinct",
                                        "repeated", "growth", "unverified"};
    return names[p->usage_measure];
}

static gboolean append_usage(struct page *p, GPtrArray *args)
{
    GtkWidget *apply = g_object_get_data(G_OBJECT(p->header), "usage-apply");
    if (!apply || !p->usage_mode)
        return FALSE;
    GtkEditable *query = g_object_get_data(G_OBJECT(apply), "usage-query");
    GtkDropDown *mode = g_object_get_data(G_OBJECT(apply), "mode");
    GtkDropDown *measure = g_object_get_data(G_OBJECT(apply), "measure");
    if (gtk_drop_down_get_selected(mode) != p->usage_mode ||
        gtk_drop_down_get_selected(measure) != p->usage_measure ||
        (query && strcmp(gtk_editable_get_text(query), cc_usage_expression(p))))
        return FALSE;
    const char *id = cc_usage_source(p);
    const char *child = cc_usage_child(p);
    const char *scope[] = {"--usage",
                           *id ? id : "--all",
                           p->path,
                           cc_usage_dimension(p),
                           usage_measure(p),
                           p->sort_key & ELIGIBLE ? "eligible" : "all",
                           cc_usage_expression(p),
                           child ? child : ""};
    for (guint i = 0; i < G_N_ELEMENTS(scope); ++i)
        g_ptr_array_add(args, (gpointer)scope[i]);
    if (p->selection && *p->selection)
        g_ptr_array_add(args, p->selection);
    return TRUE;
}

static void preview_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->header), "usage-report");
    if (!box)
        return;
    clear_box(box);
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    for (char **it = lines; it && *it; ++it) {
        g_auto(GStrv) item = fields(*it, 3);
        if (!item)
            continue;
        if (!strcmp(item[0], "example")) {
            char **s = lookup(d, item[1]);
            caption(box, "mono", "%s    /    %s", s ? s[label] : item[1], item[2]);
        } else if (!strcmp(item[0], "summary") && g_strv_length(item) >= 7) {
            caption(box, "strong", "%s files    /    %s logical bytes    /    %s distinct bytes",
                    item[1], item[2], item[3]);
            caption(box, "sub",
                    "%s unverified files (%s bytes)    /    %s estimated additional bytes", item[4],
                    item[5], item[6]);
            GtkWidget *buttons = g_object_get_data(G_OBJECT(box), "buttons");
            gtk_widget_set_sensitive(buttons, TRUE);
        }
    }
}

static void preview_usage(struct page *p, GtkWidget *box, GtkWidget *buttons)
{
    const char *id = cc_usage_source(p);
    char **s = lookup(p->desk, id);
    caption(box, "strong", "%s    /%s    ·    Group by %s    ·    Measure %s",
            s ? s[label] : "Project", p->path, cc_usage_dimension(p), usage_measure(p));
    if (*cc_usage_expression(p))
        caption(box, "mono", "%s", cc_usage_expression(p));
    if (cc_usage_child(p))
        caption(box, "mono", "Child names containing %s", cc_usage_child(p));
    if (p->sort_key & ELIGIBLE)
        caption(box, "sub", "Project rejections excluded");
    if (p->selection && *p->selection)
        caption(box, "sub", "Only this group    /    %s", p->selection);
    caption(box, "sub", "All matching paths across all pages. First five shown below.");
    GtkWidget *sample = column(box, 4);
    g_object_set_data_full(G_OBJECT(p->header), "usage-report", g_object_ref(sample),
                           g_object_unref);
    g_object_set_data_full(G_OBJECT(sample), "buttons", g_object_ref(buttons), g_object_unref);
    gtk_widget_set_sensitive(buttons, FALSE);
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, p->desk->cli);
    g_ptr_array_add(args, "report");
    g_ptr_array_add(args, p->desk->project);
    g_ptr_array_add(args, "preview");
    if (!append_usage(p, args)) {
        caption(sample, "gold", "Apply the chart changes before exporting.");
        return;
    }
    g_ptr_array_add(args, NULL);
    caption(sample, "sub", "Checking all matching paths…");
    submit(p->desk, p, preview_ready, (const char **)args->pdata);
}

static void save_report(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "file");
    const char *path = gtk_editable_get_text(entry);
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_auto(GStrv) parts = NULL;
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "report");
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, g_object_get_data(G_OBJECT(button), "format"));
    g_autoptr(GPtrArray) ids = g_ptr_array_new_with_free_func(g_free);
    gboolean marked = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "marked"));
    if ((marked || p->type == files) && !cc_marks_ready(p))
        return;
    if (p->type == usage) {
        if (!append_usage(p, args)) {
            message(d, "Apply the chart changes and review the report scope first.");
            return;
        }
    } else if (marked && p->type == search) {
        if (!p->table || !g_hash_table_size(p->marks)) {
            message(d, "Load the results and mark paths before exporting.");
            return;
        }
        g_ptr_array_add(args, "--mixed");
        GHashTableIter iter;
        gpointer value;
        g_hash_table_iter_init(&iter, p->marks);
        while (g_hash_table_iter_next(&iter, &value, NULL)) {
            const char *key = value;
            if (strlen(key) < 38 || key[36] != ':') {
                message(d, "Invalid source selection. Clear the marks and try again.");
                return;
            }
            char *id = g_strndup(key, 36);
            g_ptr_array_add(ids, id);
            g_ptr_array_add(args, id);
            g_ptr_array_add(args, (char *)key + 37);
        }
    } else if (p->type == files) {
        if (!p->table || !g_hash_table_size(p->marks)) {
            message(d, "Load the directory and mark at least one path.");
            return;
        }
        g_ptr_array_add(args, "--paths");
        g_ptr_array_add(args, p->id);
        g_autoptr(GList) paths =
            g_list_sort(g_hash_table_get_keys(p->marks), (GCompareFunc)g_strcmp0);
        for (GList *item = paths; item; item = item->next)
            g_ptr_array_add(args, item->data);
    } else if (p->type == search && !*p->id) {
        GtkEditable *query = g_object_get_data(G_OBJECT(p->header), "query");
        if (!p->table || !query || strcmp(gtk_editable_get_text(query), p->path)) {
            message(d, "Apply the query and wait for results before exporting.");
            return;
        }
        g_ptr_array_add(args, "--search");
        g_ptr_array_add(args, p->path);
    } else if (p->type == search) {
        parts = g_strsplit(p->path, ":", -1);
        if (g_strv_length(parts) < 4 || strcmp(parts[0], "@groups")) {
            message(d, "Reopen the comparison group first.");
            return;
        }
        g_ptr_array_add(args, "--groups");
        for (guint i = 1; parts[i]; ++i)
            g_ptr_array_add(args, parts[i]);
    } else {
        for (guint i = 0; i < d->sources->len; ++i) {
            char **s = g_ptr_array_index(d->sources, i);
            if (!g_hash_table_contains(p->omit, s[uuid]))
                g_ptr_array_add(args, s[uuid]);
        }
        if (args->len == 4) {
            message(d, "Apply a selection of at least one source first.");
            return;
        }
    }
    g_ptr_array_add(args, NULL);
    project_report(d, path, (const char **)args->pdata);
    if (d->busy)
        gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
}

static void report_options(GtkWidget *menu, gpointer data)
{
    struct page *p = data;
    GtkWidget *box = column(NULL, 8);
    caption(box, "small", "EXPORT REPORT    /    NEW FILE ONLY");
    gboolean marked = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(menu), "marked"));
    GtkWidget *buttons = row(NULL, 6);
    if (p->type == usage)
        preview_usage(p, box, buttons);
    else if (p->type == files || marked)
        caption(box, "strong", "%u marked paths, including marks outside this page",
                g_hash_table_size(p->marks));
    else if (p->type == search && !*p->id) {
        caption(box, "strong", "All matching paths across all pages");
        caption(box, "sub", "%s", p->path);
    } else if (p->type == search)
        caption(box, "strong", "All results for this group, across all pages");
    else
        caption(box, "strong", "Source inventory and planned paths in the applied scope");
    caption(box, "sub",
            "Save outside source and archive folders. Reports can include private paths.");
    GtkWidget *line = row(box, 6);
    GtkWidget *entry = input(line, "New report path", NULL);
    choose(line, entry, GTK_FILE_CHOOSER_ACTION_SAVE);
    put(box, buttons, NULL);
    const char *formats[] = {"html", "csv", "jsonl"};
    for (guint i = 0; i < G_N_ELEMENTS(formats); i++) {
        g_autofree char *title = g_strdup_printf("Export %s", formats[i]);
        GtkWidget *b = action(buttons, title, "border", G_CALLBACK(save_report), p);
        g_object_set_data(G_OBJECT(b), "file", entry);
        g_object_set_data(G_OBJECT(b), "marked", GINT_TO_POINTER(marked));
        g_object_set_data(G_OBJECT(b), "format", (gpointer)formats[i]);
    }
    cc_menu_content(menu, box);
}

void report_menu(struct page *p, GtkWidget *parent)
{
    GtkWidget *menu = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Report");
    GtkWidget *popover = gtk_popover_new();
    g_signal_connect(popover, "show", G_CALLBACK(report_options), p);
    g_object_set_data(G_OBJECT(popover), "marked", GINT_TO_POINTER(parent == p->review));
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
}
