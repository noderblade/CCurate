#include "exposure.h"
#include "marks.h"
#include "statistics.h"
#include "usage.h"

/* A population is independent of the remove-source checkboxes. Keep arguments
 * and the publication they came from. A tab can close or move after capture. */
struct choices {
    GtkStringList *names;
    GPtrArray *queries;
};

static void add(struct choices *c, const char *name, const char *id, const char *path,
                const char *subject, char **args)
{
    g_autoptr(GPtrArray) query = g_ptr_array_new();
    if (subject) {
        g_ptr_array_add(query, "--scope");
        g_ptr_array_add(query, (char *)id);
        g_ptr_array_add(query, (char *)path);
        g_ptr_array_add(query, "all");
        g_ptr_array_add(query, (char *)subject);
        for (guint i = 0; args && args[i]; ++i)
            g_ptr_array_add(query, args[i]);
    }
    g_ptr_array_add(query, NULL);
    g_ptr_array_add(c->queries, g_strdupv((GStrv)query->pdata));
    gtk_string_list_append(c->names, name);
}

static void marks(struct choices *c, struct page *p, const char *name)
{
    if (cc_whole_marks(p)) {
        if (!cc_whole_valid(p) || !cc_whole_count(p))
            return;
        g_auto(GStrv) result = cc_result_scope(p);
        g_autofree char *title =
            g_strdup_printf("Marked matches (%" G_GUINT64_FORMAT ", %u excluded) · %s",
                            cc_whole_count(p), cc_whole_excluded(p), name);
        add(c, title, "-", "", "matches", result + 1);
        return;
    }
    if (!g_hash_table_size(p->marks))
        return;
    char **s = lookup(p->desk, p->id);
    g_autofree char *project = p->type == search ? search_publication(p->desk) : NULL;
    const char *token = project                                     ? project
                        : s && g_strv_length(s) > publication_token ? s[publication_token]
                                                                    : "";
    if (!*token || g_strcmp0(token, p->publication))
        return;
    g_autoptr(GHashTable) visible = cc_visible_marks(p);
    if (!g_hash_table_size(visible))
        return;
    g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
    GHashTableIter iter;
    gpointer key;
    g_hash_table_iter_init(&iter, visible);
    while (g_hash_table_iter_next(&iter, &key, NULL)) {
        const char *path = key;
        if (p->type == search) {
            if (strlen(path) < 38 || path[36] != ':')
                return;
            g_ptr_array_add(args, g_strndup(path, 36));
            path += 37;
        } else
            g_ptr_array_add(args, g_strdup(p->id));
        g_ptr_array_add(args, g_strdup(path));
    }
    g_ptr_array_add(args, NULL);
    g_autofree char *title =
        g_strdup_printf("Marked paths (%u of %u) · %s", g_hash_table_size(visible),
                        g_hash_table_size(p->marks), name);
    add(c, title, "-", "", "selection", (char **)args->pdata);
}

static void open_tab(struct choices *c, struct page *p, int group, int tab)
{
    if ((p->type == files || p->type == search) && p->table && !p->impact_pending) {
        g_auto(GStrv) result = cc_plain_scope(p);
        g_autofree char *path = cc_display_path(p->path);
        char **s = lookup(p->desk, p->id);
        g_autofree char *filter = cc_display_path(p->folder_filter ? p->folder_filter : "");
        g_autofree char *title =
            p->type == files
                ? g_strdup_printf(
                      "Folder %s /%s · %s %s [%d.%d]", s ? s[label] : p->id, path,
                      *filter ? filter : "All names",
                      g_object_get_data(G_OBJECT(p->box), "pending-only") ? "· Unsecured" : "",
                      group, tab)
                : g_strdup_printf("Find · %s [%d.%d]", *path ? path : result[1], group, tab);
        add(c, title, "-", "", "matches", result + 1);
        marks(c, p, title);
    } else if (p->type == output && *p->path) {
        g_autofree char *path = cc_display_path(p->path);
        g_autofree char *title = g_strdup_printf("Virtual output /%s", path);
        add(c, title, "-", p->path, "plan", NULL);
    } else if (p->type == statistics && cc_usage_transferable(p) &&
               (p->usage_mode || p->usage_scope == CONTRIBUTION) &&
               !g_object_get_data(G_OBJECT(p->box), "unsecured-mask")) {
        g_auto(GStrv) result = cc_statistics_files(p);
        if (!result)
            return;
        g_autofree char *title =
            g_strdup_printf("Statistics · %s [%d.%d]", cc_statistics_metric(result[2]), group, tab);
        add(c, title, "-", "", "matches", result + 1);
    }
}

static void refresh(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkDropDown *picker = g_object_get_data(G_OBJECT(p->box), "population-picker");
    struct choices c = {gtk_string_list_new(NULL),
                        g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev)};
    add(&c, "Entire project", NULL, NULL, NULL, NULL);
    add(&c, "Current virtual output", "-", "", "plan", NULL);
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        g_autofree char *title = g_strdup_printf("Source · %s [%.8s]", s[label], s[uuid]);
        add(&c, title, s[uuid], "", "source", NULL);
    }
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *src = g_object_get_data(G_OBJECT(w), "page");
            if (src)
                open_tab(&c, src, i + 1, j + 1);
        }
    }
    gtk_drop_down_set_model(picker, G_LIST_MODEL(c.names));
    gtk_drop_down_set_selected(picker, button ? GTK_INVALID_LIST_POSITION : 0);
    g_object_unref(c.names);
    g_object_set_data_full(G_OBJECT(picker), "queries", c.queries,
                           (GDestroyNotify)g_ptr_array_unref);
    g_object_set_data_full(G_OBJECT(picker), "snapshot", g_strdup(d->snapshot), g_free);
}

void cc_loss_picker(struct page *p, GtkWidget *box)
{
    GtkWidget *line = row(box, 6);
    caption(line, "strong", "Population");
    GtkWidget *picker = stretch(put(line, gtk_drop_down_new(NULL, NULL), NULL));
    gtk_drop_down_set_enable_search(GTK_DROP_DOWN(picker), TRUE);
    g_object_set_data(G_OBJECT(p->box), "population-picker", picker);
    action(line, "Refresh populations", "border", G_CALLBACK(refresh), p);
    caption(box, "sub",
            "Refresh to include applied Files and Find filters or marks. "
            "All project sources count as possible surviving copies.");
    caption(box, "strong", "Sources to lose together");
    refresh(NULL, p);
}

gboolean cc_loss_population(struct page *p, GPtrArray *args)
{
    GtkDropDown *picker = g_object_get_data(G_OBJECT(p->box), "population-picker");
    GPtrArray *queries = g_object_get_data(G_OBJECT(picker), "queries");
    guint index = gtk_drop_down_get_selected(picker);
    if (index >= queries->len ||
        g_strcmp0(g_object_get_data(G_OBJECT(picker), "snapshot"), p->desk->snapshot)) {
        message(p->desk, "Refresh populations and select a current population.");
        return FALSE;
    }
    GStrv query = g_ptr_array_index(queries, index);
    for (guint i = 0; query[i]; ++i)
        g_ptr_array_add(args, query[i]);
    const char *name = gtk_string_object_get_string(gtk_drop_down_get_selected_item(picker));
    g_object_set_data_full(G_OBJECT(p->box), "loss-population", g_strdup(name), g_free);
    return TRUE;
}
