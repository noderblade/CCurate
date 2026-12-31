#include "ui.h"

static void saved_query(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *query = g_object_get_data(G_OBJECT(button), "query");
    GtkPopover *menu = GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER));
    if (g_object_get_data(G_OBJECT(button), "recall")) {
        replace(&p->path, query);
        replace(&p->selection, "");
        replace(&p->selection_id, "");
        p->offset = 0;
        gtk_popover_popdown(menu);
        render(p);
        return;
    }
    if (d->busy || d->loading || d->restoring) {
        message(d, "Wait for the current project operation before saving a search.");
        return;
    }
    if (query)
        g_hash_table_remove(d->searches, query);
    else {
        GtkEditable *entry = g_object_get_data(G_OBJECT(button), "entry");
        const char *text = gtk_editable_get_text(entry);
        if (!*text) {
            message(d, "Enter a search term first.");
            return;
        }
        g_hash_table_add(d->searches, g_strdup(text));
    }
    gtk_popover_popdown(menu);
    save_layout(d);
}

static void saved_menu(GtkWidget *menu, gpointer data)
{
    struct page *p = data;
    GtkWidget *box = column(NULL, 6);
    GtkWidget *add = action(box, "Save current search", "border", G_CALLBACK(saved_query), p);
    g_object_set_data(G_OBJECT(add), "entry", g_object_get_data(G_OBJECT(menu), "entry"));
    g_autoptr(GList) names =
        g_list_sort(g_hash_table_get_keys(p->desk->searches), (GCompareFunc)g_strcmp0);
    if (!names)
        caption(box, "sub", "No saved searches in this project");
    else {
        GtkWidget *list = column(NULL, 4);
        GtkWidget *pane = scroll(box, list);
        gtk_widget_set_size_request(pane, 340, 210);
        for (GList *it = names; it; it = it->next) {
            GtkWidget *line = row(list, 4);
            GtkWidget *open = stretch(action(line, it->data, "link", G_CALLBACK(saved_query), p));
            g_object_set_data(G_OBJECT(open), "recall", GINT_TO_POINTER(1));
            g_object_set_data_full(G_OBJECT(open), "query", g_strdup(it->data), g_free);
            GtkWidget *remove = action(line, "Forget", "border", G_CALLBACK(saved_query), p);
            g_object_set_data_full(G_OBJECT(remove), "query", g_strdup(it->data), g_free);
        }
    }
    gtk_popover_set_child(GTK_POPOVER(menu), box);
}

void saved_searches(struct page *p, GtkWidget *parent, GtkWidget *entry)
{
    GtkWidget *button = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(button), "Saved");
    GtkWidget *menu = gtk_popover_new();
    g_object_set_data(G_OBJECT(menu), "entry", entry);
    g_signal_connect(menu, "show", G_CALLBACK(saved_menu), p);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), menu);
}

void store_searches(struct desk *d, GKeyFile *key)
{
    if (!g_hash_table_size(d->searches))
        return;
    guint count;
    g_autofree gpointer *terms = g_hash_table_get_keys_as_array(d->searches, &count);
    g_key_file_set_string_list(key, "ui", "searches", (const gchar *const *)terms, count);
}

void restore_searches(struct desk *d, GKeyFile *key)
{
    g_auto(GStrv) searches = g_key_file_get_string_list(key, "ui", "searches", NULL, NULL);
    g_hash_table_remove_all(d->searches);
    for (guint i = 0; searches && searches[i]; ++i)
        if (*searches[i])
            g_hash_table_add(d->searches, g_strdup(searches[i]));
}
