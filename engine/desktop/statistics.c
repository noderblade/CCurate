/* Statistics tabs own the complete query they display. A pin freezes that
 * query, never its answer or permission to read a live source. */
#include "statistics.h"
#include "marks.h"
#include "usage.h"

static const char *const names[] = {
    "Project",      "Source",           "Folder",         "Entry",         "Marked paths",
    "Find results", "Selected sources", "Virtual output", "Archive index", "Comparison results",
    "Contribution", "Marked results",   "Disk Usage"};

static const char *const subjects[] = {"project",   "source", "folder",  "entry",
                                       "selection", "search", "sources", "plan"};

static void reset(struct page *p, guint scope, const char *id, const char *path)
{
    cc_copy_filter(p, NULL);
    g_object_set_data(G_OBJECT(p->box), "whole-live", NULL);
    p->usage_scope = scope;
    p->usage_mode = 0;
    p->usage_treemap = FALSE;
    p->offset = 0;
    replace(&p->selection_id, id);
    replace(&p->path, path);
    replace(&p->folder_filter, "");
    g_clear_pointer(&p->publication, g_free);
    g_hash_table_remove_all(p->marks);
    p->hidden_excluded = 0;
    g_hash_table_remove_all(p->omit);
}

static void copy_set(GHashTable *dst, GHashTable *src, const char *prefix)
{
    GHashTableIter iter;
    gpointer value;
    g_hash_table_iter_init(&iter, src);
    while (g_hash_table_iter_next(&iter, &value, NULL)) {
        char *key = prefix ? g_strdup_printf("%s:%s", prefix, (char *)value) : g_strdup(value);
        g_hash_table_add(dst, key);
    }
}

static struct page *new_panel(struct desk *d)
{
    return cc_new_tab(d, statistics, NULL, d->active == side_group ? main_group : side_group);
}

static void copy_scope(struct page *p, struct page *src)
{
    reset(p, src->usage_scope, src->selection_id, src->path);
    p->usage_treemap = src->usage_treemap;
    cc_copy_filter(p, src);
    const char *live = g_object_get_data(G_OBJECT(src->box), "whole-live");
    g_object_set_data_full(G_OBJECT(p->box), "whole-live", g_strdup(live), g_free);
    replace(&p->folder_filter, src->folder_filter);
    replace(&p->publication, src->publication);
    p->hidden_excluded = src->hidden_excluded;
    copy_set(p->marks, src->marks, NULL);
    copy_set(p->omit, src->omit, NULL);
}

void cc_statistics_drill(GtkWidget *button, gpointer data)
{
    struct page *src = data;
    struct page *p = new_panel(src->desk);
    copy_scope(p, src);
    p->pinned = TRUE;
    p->usage_mode = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "metric"));
    render(p);
}

void cc_statistics_entry(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    struct page *p = new_panel(d);
    p->pinned = TRUE;
    reset(p, ENTRY, id, path);
    render(p);
}

static gboolean transferable(const struct page *p)
{
    return p && (p->type == files || p->type == search || p->type == compare ||
                 p->type == capacity || p->type == output || p->type == archive ||
                 p->type == overview || p->type == source_details || p->type == scan ||
                 p->type == file_details || p->type == preview);
}

static void capture(struct page *p, struct page *src)
{
    struct desk *d = p->desk;
    if (src->type == statistics) {
        copy_scope(p, src);
        p->pinned = TRUE;
    } else if (src->type == usage) {
        reset(p, CHART_SCOPE, NULL, cc_usage_title(src));
        cc_capture_chart(p, src);
        p->pinned = TRUE;
    } else if (src->type == files || src->type == search) {
        if (cc_whole_marks(src)) {
            reset(p, MARKED_RESULTS, NULL, NULL);
            cc_capture_matches(p, src);
        } else if (g_hash_table_size(src->marks)) {
            reset(p, MARKS, NULL, NULL);
            char **s = lookup(d, src->id);
            p->publication = search_publication(d);
            const char *token = src->type == search                         ? p->publication
                                : s && g_strv_length(s) > publication_token ? s[publication_token]
                                                                            : NULL;
            if (token && *token && !g_strcmp0(src->publication, token)) {
                g_autoptr(GHashTable) visible = cc_visible_marks(src);
                copy_set(p->marks, visible, src->type == files ? src->id : NULL);
                p->hidden_excluded = g_hash_table_size(src->marks) - g_hash_table_size(visible);
            }
        } else if (!cc_whole_marks(src) && src->selection && *src->selection && src->selection_id &&
                   *src->selection_id) {
            reset(p, ENTRY, src->selection_id, src->selection);
        } else if (src->type == files) {
            reset(p, FOLDER, src->id, src->path);
            replace(&p->folder_filter, src->folder_filter);
            p->usage_treemap = g_object_get_data(G_OBJECT(src->box), "pending-only") != NULL;
            if (p->usage_treemap)
                cc_copy_filter(p, src);
        } else if (*src->id) {
            reset(p, COMPARED, src->id, src->path);
        } else {
            g_autoptr(GString) query = search_expression(*src->path ? src->path : "? distinct:yes");
            reset(p, RESULTS, NULL, query->str);
        }
    } else if (src->type == preview || src->type == file_details) {
        reset(p, ENTRY, src->path, src->selection);
    } else if (src->type == scan || src->type == source_details) {
        reset(p, SOURCE, src->id, "");
    } else if (src->type == compare || src->type == capacity) {
        reset(p, SOURCES, NULL, NULL);
        /* Save inclusions, so adding a new source cannot broaden a pinned comparison. */
        for (guint i = 0; i < d->sources->len; ++i) {
            char **s = g_ptr_array_index(d->sources, i);
            if (!g_hash_table_contains(src->omit, s[uuid])) {
                g_hash_table_add(p->omit, g_strdup(s[uuid]));
            }
        }
    } else if (src->type == output) {
        reset(p, PLAN, NULL, src->path);
    } else if (src->type == archive) {
        reset(p, ARCHIVE, NULL,
              src->entry ? gtk_editable_get_text(GTK_EDITABLE(src->entry)) : d->target);
    } else {
        reset(p, PROJECT, NULL, NULL);
    }
    render(p);
}

void cc_statistics_open(struct page *p)
{
    if (p) {
        capture(new_panel(p->desk), p);
    }
}

static struct page *visible(struct desk *d, int i)
{
    GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
    int index = gtk_notebook_get_current_page(book);
    GtkWidget *w = index < 0 ? NULL : gtk_notebook_get_nth_page(book, index);
    return w ? g_object_get_data(G_OBJECT(w), "page") : NULL;
}

void cc_statistics_follow(struct page *p)
{
    if (!transferable(p) || p->desk->closing || p->desk->loading || p->desk->restoring) {
        return;
    }
    for (int i = 0; i < p->desk->n_groups; ++i) {
        struct page *tab = visible(p->desk, i);
        if (tab && tab->type == statistics && !tab->pinned) {
            capture(tab, p);
        }
    }
}

static void toggle_pin(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    p->pinned = !p->pinned;
    if (!p->pinned) {
        struct page *last = NULL;
        for (int i = 0; i < p->desk->n_groups; ++i) {
            struct page *tab = visible(p->desk, i);
            if (transferable(tab) && (!last || tab->visit_order > last->visit_order)) {
                last = tab;
            }
        }
        if (last) {
            capture(p, last);
            return;
        }
    }
    render(p);
}

static void jump(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    guint scope = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "subject"));
    const char *id = scope == SOURCE ? p->selection_id : NULL;
    const char *path = scope == ARCHIVE ? p->desk->target : "";
    reset(p, scope, id, path);
    p->pinned = TRUE;
    render(p);
}

static void shortcut(struct page *p, guint scope)
{
    GtkWidget *b = action(p->header, names[scope], "link", G_CALLBACK(jump), p);
    g_object_set_data(G_OBJECT(b), "subject", GUINT_TO_POINTER(scope));
}

static void refresh(GtkWidget *button, gpointer data)
{
    (void)button;
    render(data);
}

static void apply(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    if (p->usage_scope == ARCHIVE) {
        replace(&p->path, gtk_editable_get_text(GTK_EDITABLE(p->entry)));
    } else {
        p->usage_treemap = !p->usage_treemap;
        cc_copy_filter(p, NULL);
    }
    p->offset = 0;
    p->pinned = TRUE;
    render(p);
}

static void stop(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    stop_directory(p);
    ++p->serial;
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    clear_box(p->content);
    caption(p->content, "sub", "Statistics cancelled. Refresh to try again.");
}

void cc_statistics_stop(GtkWidget *parent, struct page *p, const char *text)
{
    GtkWidget *line = row(parent, 5);
    GtkWidget *progress = stretch(caption(line, "sub", "%s", text));
    g_object_set_data(G_OBJECT(p->header), "directory-progress", progress);
    action(line, "Cancel", "border", G_CALLBACK(stop), p);
}

static gboolean selection_args(struct page *p, GPtrArray *args, GPtrArray *owned)
{
    GHashTableIter iter;
    gpointer value;
    g_hash_table_iter_init(&iter, p->marks);
    while (g_hash_table_iter_next(&iter, &value, NULL)) {
        char *key = value;
        if (strlen(key) < 38 || key[36] != ':') {
            return FALSE;
        }
        char *id = g_strndup(key, 36);
        g_ptr_array_add(owned, id);
        g_ptr_array_add(args, id);
        g_ptr_array_add(args, key + 37);
    }
    return TRUE;
}

static GStrv statistics_request(struct page *p)
{
    struct desk *d = p->desk;
    guint scope = p->usage_scope;
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_autoptr(GPtrArray) owned = g_ptr_array_new_with_free_func(g_free);
    g_auto(GStrv) parts = NULL;
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "scope");
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, "--statistics");
    if (scope == ARCHIVE) {
        if (!*p->path) {
            caption(p->content, "sub", "Choose an archive root or detached .ccr index.");
            return NULL;
        }
        g_ptr_array_add(args, "archive");
        g_ptr_array_add(args, p->path);
        g_ptr_array_add(args, "0");
    } else {
        g_ptr_array_add(args, (char *)cc_statistics_key(p->usage_mode));
        g_ptr_array_add(args, "0");
        if (scope < G_N_ELEMENTS(subjects)) {
            g_ptr_array_add(args, (char *)subjects[scope]);
        }
        if (scope == MARKED_RESULTS || scope == CHART_SCOPE) {
            parts = cc_captured_matches(p);
            if (!parts) {
                caption(p->content, "gold", "Selection expired. Mark the current results again.");
                return NULL;
            }
            g_ptr_array_add(args, scope == CHART_SCOPE ? "chart" : "matches");
            for (guint i = 1; parts[i]; ++i)
                g_ptr_array_add(args, parts[i]);
        } else if (scope == MARKS) {
            if (!selection_args(p, args, owned)) {
                caption(p->content, "gold",
                        "Selection expired. Mark paths in the current catalogs.");
                return NULL;
            }
        } else if (scope == SOURCES || scope == CONTRIBUTION) {
            if (scope == CONTRIBUTION) {
                g_ptr_array_add(args, "contribution");
                g_ptr_array_add(args, p->selection_id);
            }
            GHashTableIter iter;
            gpointer key;
            g_hash_table_iter_init(&iter, p->omit);
            while (g_hash_table_iter_next(&iter, &key, NULL)) {
                g_ptr_array_add(args, key);
            }
        } else if (scope == COMPARED) {
            if (g_str_has_prefix(p->path, "@groups:")) {
                parts = g_strsplit(p->path + 1, ":", -1);
                for (guint i = 0; parts[i]; ++i) {
                    g_ptr_array_add(args, parts[i]);
                }
            } else {
                g_ptr_array_add(args, *p->path ? "pair" : "single");
                g_ptr_array_add(args, p->selection_id);
                if (*p->path) {
                    g_ptr_array_add(args, p->path);
                }
            }
        } else {
            if (scope == SOURCE || scope == FOLDER || scope == ENTRY) {
                g_ptr_array_add(args, p->selection_id);
            }
            if (scope == ENTRY || scope == FOLDER || scope == RESULTS || scope == PLAN) {
                g_ptr_array_add(args, p->path);
            }
            if (scope == FOLDER) {
                g_ptr_array_add(args, p->folder_filter ? p->folder_filter : "");
                g_ptr_array_add(args, p->usage_treemap ? "eligible" : "all");
            }
        }
    }
    g_ptr_array_add(args, NULL);
    return g_strdupv((GStrv)args->pdata);
}

static void submit_scope(struct page *p)
{
    g_auto(GStrv) args = statistics_request(p);
    if (!args)
        return;
    cc_statistics_stop(p->summary, p, "Reading indexed evidence…");
    submit(p->desk, p, cc_statistics_display, (const char **)args);
    g_object_set_data_full(G_OBJECT(p->summary), "statistics-request", g_steal_pointer(&args),
                           (GDestroyNotify)g_strfreev);
}

/* Pin the worker predicate, not a page of displayed paths. The original
 * offset is deliberately absent. A contribution summary means all its files. */
GStrv cc_statistics_files(struct page *p)
{
    if (!cc_usage_transferable(p) || p->type != statistics)
        return NULL;
    if (p->usage_scope == MARKS) {
        g_autofree char *token = search_publication(p->desk);
        if (!*token || g_strcmp0(token, p->publication) || !g_hash_table_size(p->marks))
            return NULL;
    }
    g_auto(GStrv) request = statistics_request(p);
    if (!request)
        return NULL;
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, p->desk->snapshot);
    g_ptr_array_add(args, "statistic");
    g_ptr_array_add(args, p->usage_mode ? request[4] : "logical");
    for (guint i = 6; request[i]; ++i)
        g_ptr_array_add(args, request[i]);
    g_ptr_array_add(args, NULL);
    return g_strdupv((GStrv)args->pdata);
}

static void open_contribution(GtkWidget *button, gpointer data)
{
    struct page *src = data;
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    struct desk *d = src->desk;
    struct page *p = new_panel(d);
    reset(p, CONTRIBUTION, id, NULL);
    p->pinned = TRUE;
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        if (strcmp(s[uuid], id) &&
            (src->type != compare || !g_hash_table_contains(src->omit, s[uuid])))
            g_hash_table_add(p->omit, g_strdup(s[uuid]));
    }
    render(p);
}

void cc_contribution_button(GtkWidget *box, struct page *p, const char *id)
{
    GtkWidget *b = action(box, "Contribution", "link", G_CALLBACK(open_contribution), p);
    g_object_set_data_full(G_OBJECT(b), "uuid", g_strdup(id), g_free);
    gtk_widget_set_tooltip_text(b, "Compare this source with all other selected sources");
}

void cc_statistics_page(struct page *p)
{
    struct desk *d = p->desk;
    guint scope = p->usage_scope;
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    action(p->header, p->pinned ? "Follow" : "Pin", "border", G_CALLBACK(toggle_pin), p);
    action(p->header, "Refresh", "link", G_CALLBACK(refresh), p);
    shortcut(p, PROJECT);
    if (scope == ENTRY || scope == FOLDER) {
        shortcut(p, SOURCE);
    }
    shortcut(p, PLAN);
    shortcut(p, ARCHIVE);
    if (scope >= N_SUBJECTS || !cc_statistics_key(p->usage_mode)) {
        caption(p->content, "gold", "This saved scope is unavailable. Choose a new subject.");
        return;
    }
    char **s = lookup(d, p->selection_id);
    g_autofree char *path = cc_display_path(p->path);
    caption(p->header, "sub", "%s    /    %s", p->pinned ? "Pinned" : "Following", names[scope]);
    if (cc_usage_transferable(p)) {
        cc_usage_button(p->actions, p);
        if (p->usage_mode || scope == CONTRIBUTION)
            report_menu(p, p->actions);
    }
    if (scope == ARCHIVE) {
        p->entry = input(p->actions, "Archive root or .ccr", p->path);
        choose(p->actions, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        choose(p->actions, p->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
        action(p->actions, "Read index", "border", G_CALLBACK(apply), p);
        g_signal_connect(p->entry, "activate", G_CALLBACK(apply), p);
    } else if (scope == FOLDER) {
        action(p->actions, p->usage_treemap ? "Show all paths" : "Exclude rejected paths", "border",
               G_CALLBACK(apply), p);
        caption(p->actions, "sub", "%s",
                g_object_get_data(G_OBJECT(p->box), "unsecured-mask") ? "Unsecured at Files check"
                : p->usage_treemap                                    ? "Eligible paths"
                                                                      : "All paths");
    }
    if (scope == MARKS) {
        g_autofree char *token = search_publication(p->desk);
        guint included = g_hash_table_size(p->marks);
        if (!*token || g_strcmp0(token, p->publication) || (!included && !p->hidden_excluded)) {
            caption(p->content, "gold", "Selection expired. Mark paths in the current catalogs.");
            return;
        }
        if (p->hidden_excluded) {
            caption(p->content, "gold", "Visible marks    %u    /    Hidden marks excluded    %u",
                    included, p->hidden_excluded);
            GtkWidget *hint = caption(p->content, "sub",
                                      "Choose Include hidden in Files or Find. Reopen Statistics "
                                      "if this panel is pinned.");
            gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
            gtk_label_set_ellipsize(GTK_LABEL(hint), PANGO_ELLIPSIZE_NONE);
            if (!included)
                return;
        }
        caption(p->content, "strong", "%u marked paths   /   nested marks count once", included);
    } else if (scope == CHART_SCOPE) {
        g_auto(GStrv) result = cc_captured_matches(p);
        if (result && g_strv_length(result) >= 7) {
            char **source = lookup(d, result[1]);
            caption(p->content, "strong", "%s    /%s", source ? source[label] : p->path, result[2]);
            if (*result[5])
                caption(p->content, "sub", "%s    /    %s", result[3], result[5]);
            if (!strcmp(result[4], "eligible"))
                caption(p->content, "sub", "Project rejections excluded");
            if (!strcmp(result[6], "search") && result[7])
                caption(p->content, "mono", "%s", result[7]);
        }
    } else if (scope == MARKED_RESULTS) {
        caption(p->content, "strong", "All marked results    /    Omitted paths excluded");
    } else if (scope == CONTRIBUTION) {
        if (!s) {
            caption(p->content, "gold", "Selected source unavailable.");
            return;
        }
        caption(p->content, "strong", "%s    /    Compared with %u other sources", s[label],
                g_hash_table_size(p->omit));
        caption(p->content, "sub", "New names and relative paths refer to already known content.");
        caption(p->content, "sub",
                "One basename per content key. Path counts include local repeats.");
    } else if (scope == SOURCES) {
        caption(p->content, "strong", "%u selected sources", g_hash_table_size(p->omit));
    } else if (scope == COMPARED && g_str_has_prefix(p->path, "@groups:")) {
        g_auto(GStrv) fields = g_strsplit(p->path, ":", 4);
        if (g_strv_length(fields) < 4) {
            caption(p->content, "gold", "Comparison filter unavailable.");
            return;
        }
        caption(p->content, "strong", "Comparison filter    %s    %s", fields[1], fields[2]);
    } else if (scope == COMPARED) {
        char **other = lookup(d, p->path);
        caption(p->content, "strong", "%s    /    %s", s ? s[label] : "Unavailable",
                other ? other[label] : "Single source outside plan");
    } else if (scope == SOURCE || scope == FOLDER || scope == ENTRY) {
        if (!s) {
            caption(p->content, "gold", "Selected source unavailable.");
            return;
        }
        caption(p->content, "strong", "%s    /    %s", s[label], *path ? path : "Root");
        if (scope == SOURCE)
            cc_contribution_button(p->actions, p, s[uuid]);
        if (p->folder_filter && *p->folder_filter) {
            caption(p->content, "sub", "Child name contains “%s” and includes descendants",
                    p->folder_filter);
        }
    } else {
        caption(p->content, "strong", "%s    /    %s", names[scope],
                scope == PROJECT ? d->name
                : *path          ? path
                                 : "Root");
    }
    p->summary = column(p->content, 6);
    g_object_set_data(G_OBJECT(p->header), "proof", NULL);
    submit_scope(p);
}

static void source_metric(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    const char *metric = g_object_get_data(G_OBJECT(button), "metric");
    struct page *p = new_panel(d);
    reset(p, id ? SOURCE : PROJECT, id, NULL);
    p->usage_mode = cc_statistics_index(metric);
    p->pinned = TRUE;
    render(p);
}

GtkWidget *cc_statistics_link(struct desk *d, const char *id, const char *key, const char *value)
{
    GtkWidget *button = action(NULL, value, "metric-link", G_CALLBACK(source_metric), d);
    g_object_set_data_full(G_OBJECT(button), "uuid", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(button), "metric", g_strdup(key), g_free);
    g_autofree char *hint =
        g_strdup_printf("Show files    /    %s    /    %s", cc_statistics_metric(key), value);
    cc_control_name(button, hint);
    return button;
}

enum { BOTH, SIZES, COUNTS };

/* Changing units does not launch a comparison or rebuild the tree. Each
 * metric retains its original source and action, including while loading. */
static void display_units(GtkWidget *button, guint units)
{
    const char *name = g_object_get_data(G_OBJECT(button), "measure");
    if (!name)
        return;
    const char *size = g_object_get_data(G_OBJECT(button), "size-text");
    const char *count = g_object_get_data(G_OBJECT(button), "count-text");
    const char *key = g_object_get_data(G_OBJECT(button), "metric");
    gboolean grouped =
        !strcmp(key, "distinct") || !strcmp(key, "shared") || !strcmp(key, "exclusive");
    gboolean one = count && !strcmp(count, "1");
    const char *unit = grouped ? (one ? "group" : "groups") : (one ? "path" : "paths");
    g_autofree char *full = g_strdup_printf("%s    %s %s    /    %s", name, count ? count : "…",
                                            count ? unit : "", size ? size : "…");
    g_autofree char *shorter = NULL;
    if (units == SIZES)
        shorter = g_strdup_printf("%s    %s", name, size ? size : "…");
    if (units == COUNTS)
        shorter = g_strdup_printf("%s    %s %s", name, count ? count : "…", count ? unit : "");
    gtk_button_set_label(GTK_BUTTON(button), shorter ? shorter : full);
    GtkWidget *label_widget = gtk_button_get_child(GTK_BUTTON(button));
    gtk_label_set_xalign(GTK_LABEL(label_widget), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label_widget), PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(button, full);
}

static void switch_units(GObject *control, GParamSpec *spec, gpointer data)
{
    (void)spec;
    struct desk *d = data;
    guint units = gtk_drop_down_get_selected(GTK_DROP_DOWN(control));
    g_object_set_data(G_OBJECT(d->tree), "source-units", GUINT_TO_POINTER(units));
    GHashTableIter iter;
    gpointer parent;
    g_hash_table_iter_init(&iter, d->stats);
    while (g_hash_table_iter_next(&iter, NULL, &parent)) {
        for (GtkWidget *child = gtk_widget_get_first_child(parent); child;
             child = gtk_widget_get_next_sibling(child))
            display_units(child, units);
    }
}

void cc_statistics_units(struct desk *d, GtkWidget *line)
{
    gboolean partial = d->unavailable;
    for (guint i = 0; i < d->sources->len && !partial; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        partial = strcmp(s[pending], "0") != 0;
    }
    g_object_set_data(G_OBJECT(d->tree), "partial", GINT_TO_POINTER(partial));
    const char *choices[] = {"Both", "Sizes", "Counts", NULL};
    GtkWidget *control = put(line, gtk_drop_down_new_from_strings(choices), "branch");
    gtk_drop_down_set_selected(GTK_DROP_DOWN(control), GPOINTER_TO_UINT(g_object_get_data(
                                                           G_OBJECT(d->tree), "source-units")));
    gtk_widget_set_tooltip_text(control, "Source statistics    /    Sizes, counts or both");
    gtk_accessible_update_property(GTK_ACCESSIBLE(control), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Source statistics units", -1);
    g_object_set_data(G_OBJECT(d->tree), "source-units-control", control);
    g_signal_connect(control, "notify::selected", G_CALLBACK(switch_units), d);
}

static void source_link(GtkWidget *parent, struct desk *d, const char *id, const char *key,
                        const char *name, const char *count, const char *size)
{
    GtkWidget *button = action(parent, name, "link", G_CALLBACK(source_metric), d);
    g_object_set_data_full(G_OBJECT(button), "uuid", g_strdup(id), g_free);
    g_object_set_data(G_OBJECT(button), "metric", (char *)key);
    g_object_set_data(G_OBJECT(button), "measure", (char *)name);
    g_object_set_data_full(G_OBJECT(button), "count-text", g_strdup(count), g_free);
    g_object_set_data_full(G_OBJECT(button), "size-text", g_strdup(size), g_free);
    display_units(button, GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(d->tree), "source-units")));
}

void cc_statistics_overlap(struct desk *d, char **s, const struct cc_overlap_row *shared)
{
    GtkWidget *box = g_hash_table_lookup(d->stats, s[uuid]);
    if (!box || g_strv_length(s) <= empty_files) {
        return;
    }
    if (shared) {
        g_object_set_data(G_OBJECT(d->tree), "statistics-ready", GINT_TO_POINTER(1));
    }
    clear_box(box);
    guint64 bytes = g_ascii_strtoull(s[logical], NULL, 10);
    guint64 unique = g_ascii_strtoull(s[distinct], NULL, 10);
    guint64 paths = g_ascii_strtoull(s[n_files], NULL, 10);
    guint64 sets = g_ascii_strtoull(s[groups], NULL, 10);
    guint64 empties = g_ascii_strtoull(s[empty_files], NULL, 10);
    guint64 unresolved = g_ascii_strtoull(s[pending], NULL, 10);
    guint64 unknown = shared ? shared->unresolved : 0;
    gboolean known = !unresolved || shared;
    if (unique > bytes || unknown > bytes - unique || sets > paths || empties > paths - sets ||
        unresolved > paths - sets - empties ||
        (shared && (shared->groups > sets || shared->bytes > unique))) {
        caption(box, "gold", "Inconsistent source inventory");
        return;
    }
    g_autofree char *n = g_strdup_printf("%" G_GUINT64_FORMAT, paths - sets - empties - unresolved);
    g_autofree char *only =
        shared ? g_strdup_printf("%" G_GUINT64_FORMAT, sets - shared->groups) : NULL;
    g_autofree char *local =
        shared ? g_format_size_full(unique - shared->bytes, G_FORMAT_SIZE_IEC_UNITS) : NULL;
    g_autofree char *common =
        shared ? g_format_size_full(shared->bytes, G_FORMAT_SIZE_IEC_UNITS) : NULL;
    g_autofree char *overlap =
        shared ? g_strdup_printf("%" G_GUINT64_FORMAT, shared->groups) : NULL;
    g_autofree char *distinct_size = size_text(s[distinct]);
    g_autofree char *repeat_size =
        g_format_size_full(bytes - unique - unknown, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *pending_size = g_format_size_full(unknown, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *all = size_text(s[logical]);
    gint64 stamp = g_ascii_strtoll(s[scan_timestamp], NULL, 10);
    g_autoptr(GDateTime) scanned = stamp > 0 ? g_date_time_new_from_unix_local(stamp) : NULL;
    g_autofree char *when = scanned ? g_date_time_format(scanned, "%Y-%m-%d %H:%M") : NULL;
    if (when)
        caption(box, "sub", "Full scan    %s", when);
    caption(box, unresolved ? "gold" : "sub", "Verified    %" G_GUINT64_FORMAT " of %s files",
            paths - unresolved, s[n_files]);
    caption(box, "small", "PROJECT    /    %u %s", d->sources->len,
            d->sources->len == 1 ? "SOURCE" : "SOURCES");
    source_link(box, d, s[uuid], "summary", "Statistics", s[n_files], all);
    source_link(box, d, s[uuid], "distinct", "Distinct", s[groups], distinct_size);
    source_link(box, d, s[uuid], "repeats", "Extra paths", n, known ? repeat_size : NULL);
    source_link(box, d, s[uuid], "shared", "Shared", overlap, common);
    if (g_object_get_data(G_OBJECT(d->tree), "partial"))
        caption(box, "gold", "Exclusive coverage unknown");
    else
        source_link(box, d, s[uuid], "exclusive", "Only here", only, local);
    source_link(box, d, s[uuid], "pending", "Unverified", s[pending], known ? pending_size : NULL);
}

static void overlaps_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    (void)lines;
    const struct cc_overview *result = d->overview_reply;
    if (error || d->closing || !result)
        return;
    for (size_t i = 0; i < result->count; ++i) {
        const struct cc_overlap_row *row = result->sources + i;
        char **source = lookup(d, row->uuid);
        if (source)
            cc_statistics_overlap(d, source, row);
    }
}

/* Reopening a workspace without Overview must still resolve Explorer values.
 * Request at most one cached project comparison when a source becomes visible. */
static void source_visible(GtkWidget *widget, gpointer data)
{
    (void)widget;
    struct desk *d = data;
    if (!d->closing && !g_object_get_data(G_OBJECT(d->tree), "statistics-ready")) {
        g_object_set_data(G_OBJECT(d->tree), "statistics-ready", GINT_TO_POINTER(1));
        request(d, NULL, overlaps_ready, "compare", d->project, "--explorer", NULL);
    }
}

void cc_statistics_source(GtkWidget *parent, struct desk *d, char **s)
{
    if (!g_hash_table_size(d->stats)) {
        g_object_set_data(G_OBJECT(d->tree), "statistics-ready", NULL);
    }
    GtkWidget *box = column(parent, 0);
    g_hash_table_insert(d->stats, g_strdup(s[uuid]), box);
    cc_statistics_overlap(d, s, NULL);
    g_signal_connect(box, "map", G_CALLBACK(source_visible), d);
    if (gtk_widget_get_mapped(box)) {
        source_visible(box, d);
    }
}
