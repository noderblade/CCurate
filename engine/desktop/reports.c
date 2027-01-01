#include "marks.h"
#include "statistics.h"
#include "ui.h"
#include "usage.h"

static const char *usage_measure(const struct page *p)
{
    static const char *const names[] = {"logical",  "files",  "distinct",
                                        "repeated", "growth", "unverified"};
    return names[p->usage_measure];
}

static gboolean append_usage(struct page *p, GPtrArray *args, GPtrArray *owned)
{
    GtkWidget *apply = g_object_get_data(G_OBJECT(p->header), "usage-apply");
    if (!apply)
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
    if (cc_usage_extended(p)) {
        const char *values[] = {"--usage-scope",
                                *id ? id : "-",
                                p->path,
                                cc_usage_dimension(p),
                                usage_measure(p),
                                p->sort_key & ELIGIBLE ? "eligible" : "all",
                                p->usage_mode && p->selection ? p->selection : ""};
        for (guint i = 0; i < G_N_ELEMENTS(values); ++i)
            g_ptr_array_add(args, (gpointer)values[i]);
        if (!cc_usage_scope_args(p, owned))
            return FALSE;
        for (guint i = 0; i < owned->len; ++i)
            g_ptr_array_add(args, g_ptr_array_index(owned, i));
        return TRUE;
    }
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
    if (p->usage_mode && p->selection && *p->selection)
        g_ptr_array_add(args, p->selection);
    return TRUE;
}

static void preview_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->header), "report-preview");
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
        } else if (!strcmp(item[0], "coverage") && g_strv_length(item) >= 7) {
            caption(box, "sub", "%s sources    /    %s empty files    /    %s of %s groups planned",
                    item[5], item[4], item[1], item[2]);
            caption(box, "sub", "%s verified bytes in the plan", item[3]);
            if (strcmp(item[6], "0"))
                caption(box, "gold", "%s unresolved files across the input catalogs", item[6]);
        } else if (!strcmp(item[0], "summary") && g_strv_length(item) >= 7) {
            caption(box, "strong", "%s files    /    %s logical bytes    /    %s distinct bytes",
                    item[1], item[2], item[3]);
            if (*item[5])
                caption(box, "sub",
                        "%s unverified files (%s bytes)    /    %s estimated additional bytes",
                        item[4], item[5], item[6]);
            else
                caption(box, "sub",
                        "%s unverified files    /    %s verified bytes outside the plan", item[4],
                        item[6]);
            GtkWidget *buttons = g_object_get_data(G_OBJECT(box), "buttons");
            gtk_widget_set_sensitive(buttons, TRUE);
        }
    }
}

static void usage_scope(struct page *p, GtkWidget *box)
{
    const char *id = cc_usage_source(p);
    char **s = lookup(p->desk, id);
    caption(box, "strong", "%s    /%s    ·    Group by %s    ·    Measure %s",
            s ? s[label] : cc_usage_title(p), p->path, cc_usage_dimension(p), usage_measure(p));
    if (*cc_usage_expression(p))
        caption(box, "mono", "%s", cc_usage_expression(p));
    if (cc_usage_child(p))
        caption(box, "mono", "Child names containing %s", cc_usage_child(p));
    if (p->sort_key & ELIGIBLE)
        caption(box, "sub", "Project rejections excluded");
    if (g_object_get_data(G_OBJECT(p->box), "unsecured-mask"))
        caption(box, "gold", "Only entries unsecured at the Files check");
    if (!p->usage_mode)
        caption(box, "sub", "Complete tree scope grouped by containing folder.");
    if (p->usage_mode && p->selection && *p->selection)
        caption(box, "sub", "Only this group    /    %s", p->selection);
    caption(box, "sub", "All matching paths across all pages. First five shown below.");
}

/* Preview and export share the exact same arguments. Freeze a copy so a
 * later edit or new publication cannot silently change the rows on save. */
static GStrv report_scope(struct page *p, gboolean marked)
{
    struct desk *d = p->desk;
    if (p->impact_pending) {
        message(d, "Wait for the current review before exporting.");
        return NULL;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_auto(GStrv) parts = NULL;
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "report");
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, "preview");
    g_autoptr(GPtrArray) ids = g_ptr_array_new_with_free_func(g_free);
    GStrv whole = marked ? cc_whole_marks(p) : NULL;
    if ((p->type == files || p->type == search) && (!p->table || !cc_result_applied(p)))
        return NULL;
    if (marked && !whole && !cc_marks_ready(p))
        return NULL;
    if (whole || (!marked && p->type == search)) {
        parts = whole ? cc_result_scope(p) : cc_plain_scope(p);
        if (whole && (!cc_whole_valid(p) || !cc_whole_count(p))) {
            message(d, "Scope changed. Mark the current matches again.");
            return NULL;
        }
        guint first = 2;
        if (!strcmp(parts[1], "search"))
            g_ptr_array_add(args, "--search");
        else if (!marked && *p->id && !strcmp(parts[1], "groups"))
            g_ptr_array_add(args, "--groups");
        else {
            g_ptr_array_add(args, "--matches");
            first = 1;
        }
        for (guint i = first; parts[i]; ++i)
            g_ptr_array_add(args, parts[i]);
    } else if (p->type == statistics) {
        parts = cc_statistics_files(p);
        if (!parts)
            return NULL;
        const char *scope[] = {"--usage-scope", "-", "", "folder", "logical", "all", "", "matches"};
        for (guint i = 0; i < G_N_ELEMENTS(scope); ++i)
            g_ptr_array_add(args, (gpointer)scope[i]);
        for (guint i = 1; parts[i]; ++i)
            g_ptr_array_add(args, parts[i]);
    } else if (p->type == usage) {
        if (!append_usage(p, args, ids)) {
            message(d, "Apply the chart changes and review the report scope first.");
            return NULL;
        }
    } else if (marked && p->type == search) {
        if (!p->table || !g_hash_table_size(p->marks)) {
            message(d, "Load the results and mark paths before exporting.");
            return NULL;
        }
        g_ptr_array_add(args, "--mixed");
        GHashTableIter iter;
        gpointer value;
        g_hash_table_iter_init(&iter, p->marks);
        while (g_hash_table_iter_next(&iter, &value, NULL)) {
            const char *key = value;
            if (strlen(key) < 38 || key[36] != ':') {
                message(d, "Invalid source selection. Clear the marks and try again.");
                return NULL;
            }
            char *id = g_strndup(key, 36);
            g_ptr_array_add(ids, id);
            g_ptr_array_add(args, id);
            g_ptr_array_add(args, (char *)key + 37);
        }
    } else if (p->type == files) {
        if (!p->table || !g_hash_table_size(p->marks)) {
            message(d, "Load the directory and mark at least one path.");
            return NULL;
        }
        g_ptr_array_add(args, "--paths");
        g_ptr_array_add(args, p->id);
        g_autoptr(GList) paths =
            g_list_sort(g_hash_table_get_keys(p->marks), (GCompareFunc)g_strcmp0);
        for (GList *item = paths; item; item = item->next)
            g_ptr_array_add(args, item->data);
    } else {
        for (guint i = 0; i < d->sources->len; ++i) {
            char **s = g_ptr_array_index(d->sources, i);
            if (!g_hash_table_contains(p->omit, s[uuid]))
                g_ptr_array_add(args, s[uuid]);
        }
        if (args->len == 4) {
            message(d, "Apply a selection of at least one source first.");
            return NULL;
        }
    }
    g_ptr_array_add(args, NULL);
    return g_strdupv((GStrv)args->pdata);
}

static void preview_report(struct page *p, GtkWidget *box, GtkWidget *buttons, gboolean marked)
{
    GtkWidget *sample = column(box, 4);
    g_object_set_data_full(G_OBJECT(p->header), "report-preview", g_object_ref(sample),
                           g_object_unref);
    g_object_set_data_full(G_OBJECT(sample), "buttons", g_object_ref(buttons), g_object_unref);
    gtk_widget_set_sensitive(buttons, FALSE);
    GStrv args = report_scope(p, marked);
    if (!args) {
        caption(sample, "gold",
                "Apply the current scope and review the selection before exporting.");
        return;
    }
    g_object_set_data_full(G_OBJECT(sample), "scope", args, (GDestroyNotify)g_strfreev);
    g_object_set_data_full(G_OBJECT(sample), "snapshot", g_strdup(p->desk->snapshot), g_free);
    GBytes *mask = g_object_get_data(G_OBJECT(p->box), "unsecured-mask");
    if ((p->type == usage || p->type == statistics) && mask)
        g_object_set_data_full(G_OBJECT(sample), "mask", g_bytes_ref(mask),
                               (GDestroyNotify)g_bytes_unref);
    caption(sample, "sub", "Checking all matching paths…");
    submit(p->desk, p, preview_ready, (const char **)args);
}

static void save_report(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "file");
    const char *path = gtk_editable_get_text(entry);
    gboolean marked = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "marked"));
    g_auto(GStrv) args = report_scope(p, marked);
    GtkWidget *sample = g_object_get_data(G_OBJECT(p->header), "report-preview");
    GStrv scope = sample ? g_object_get_data(G_OBJECT(sample), "scope") : NULL;
    GBytes *mask = (p->type == usage || p->type == statistics)
                       ? g_object_get_data(G_OBJECT(p->box), "unsecured-mask")
                       : NULL;
    if (!args || !scope || g_object_get_data(G_OBJECT(sample), "mask") != mask ||
        !g_strv_equal((const char *const *)args, (const char *const *)scope) ||
        g_strcmp0(g_object_get_data(G_OBJECT(sample), "snapshot"), d->snapshot)) {
        message(d, "Scope or project changed. Reopen the report to check it again.");
        return;
    }
    replace(&args[3], g_object_get_data(G_OBJECT(button), "format"));
    cc_filtered_report(d, path, (const char **)args, mask);
    if (d->busy)
        gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
}

static void comparison_scope(struct page *p, GtkWidget *box)
{
    g_auto(GStrv) group = p->type == search ? g_strsplit(p->path, ":", -1) : NULL;
    g_autoptr(GHashTable) ids = g_hash_table_new(g_str_hash, g_str_equal);
    if (group && !g_str_has_prefix(p->path, "@groups:")) {
        char **a = lookup(p->desk, p->id);
        char **b = *p->path ? lookup(p->desk, p->path) : NULL;
        caption(box, "strong", "%s    /    %s", a ? a[label] : p->id,
                b ? b[label] : "One source, outside plan");
        caption(box, "sub", "One representative path per matching group");
        return;
    }
    if (group && g_strv_length(group) >= 4) {
        for (guint i = 3; group[i]; ++i)
            g_hash_table_add(ids, group[i]);
        caption(box, "strong", "All matching groups    /    %s    %s", group[1], group[2]);
    } else {
        caption(box, "strong", "Source inventory and planned paths in the applied scope");
    }
    g_autoptr(GString) names = g_string_new(NULL);
    guint count = 0;
    for (guint i = 0; i < p->desk->sources->len; ++i) {
        char **s = g_ptr_array_index(p->desk->sources, i);
        if (group ? !g_hash_table_contains(ids, s[uuid]) : g_hash_table_contains(p->omit, s[uuid]))
            continue;
        if (++count <= 5)
            g_string_append_printf(names, "%s%s", count == 1 ? "" : ", ", s[label]);
    }
    if (count > 5)
        g_string_append_printf(names, " and %u more", count - 5);
    caption(box, "sub", "%s", names->str);
}

static void report_options(GtkWidget *menu, gpointer data)
{
    struct page *p = data;
    GtkWidget *box = column(NULL, 8);
    caption(box, "small", "EXPORT REPORT    /    NEW FILE ONLY");
    gboolean marked = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(menu), "marked"));
    GtkWidget *buttons = row(NULL, 6);
    if (p->type == usage)
        usage_scope(p, box);
    else if (p->type == statistics)
        caption(box, "strong", "%s    /    All contributing files across all pages",
                cc_statistics_metric(p->usage_mode ? cc_statistics_key(p->usage_mode) : "logical"));
    else if (marked && cc_whole_marks(p)) {
        caption(box, "strong", "%" G_GUINT64_FORMAT " marked paths across all pages · %u excluded",
                cc_whole_count(p), cc_whole_excluded(p));
        if (p->type == files) {
            char **s = lookup(p->desk, p->id);
            caption(box, "sub", "%s    /%s    ·    Immediate children only", s ? s[label] : p->id,
                    p->path);
            if (p->folder_filter && *p->folder_filter)
                caption(box, "mono", "Child names containing %s", p->folder_filter);
            if (g_object_get_data(G_OBJECT(p->box), "pending-only"))
                caption(box, "sub", "Unsecured only. Planned entries may still appear.");
        } else if (*p->id) {
            comparison_scope(p, box);
        } else if (*p->path)
            caption(box, "mono", "%s", p->path);
        else
            caption(box, "sub", "One representative path per verified group");
    } else if (marked)
        caption(box, "strong", "%u marked paths, including marks outside this page",
                g_hash_table_size(p->marks));
    else if (p->type == search && !*p->id) {
        if (*p->path) {
            caption(box, "strong", "All matching paths across all pages");
            caption(box, "sub", "%s", p->path);
        } else
            caption(box, "strong", "Distinct content across all available catalogs");
    } else
        comparison_scope(p, box);
    if (p->type == search && !*p->id && !*p->path && p->desk->unavailable)
        caption(box, "gold", "Partial coverage. Missing catalogs are excluded.");
    if (p->type != usage)
        caption(box, "sub", "Up to five example paths from the applied scope.");
    preview_report(p, box, buttons, marked);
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
