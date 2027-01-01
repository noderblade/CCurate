#include "attempts.h"

/* This section belongs to the project window, never to a Scan tab. Keep
 * unfinished work out of d->sources, which feeds every content query. */
static GtkWidget *section(struct desk *d)
{
    return g_object_get_data(G_OBJECT(d->tree), "incoming-scans");
}

static GHashTable *refreshes(struct desk *d)
{
    return g_object_get_data(G_OBJECT(d->tree), "source-refreshes");
}

static GtkWidget *find_scan(struct desk *d, const char *tag)
{
    GtkWidget *list = section(d);
    for (GtkWidget *w = list ? gtk_widget_get_first_child(list) : NULL; w;
         w = gtk_widget_get_next_sibling(w)) {
        if (!g_strcmp0(tag, g_object_get_data(G_OBJECT(w), "scan-tag")))
            return w;
    }
    return NULL;
}

static void remove_scan(GtkWidget *card)
{
    GtkWidget *list = gtk_widget_get_parent(card);
    gtk_box_remove(GTK_BOX(list), card);
    gtk_widget_set_visible(list, gtk_widget_get_first_child(list) != NULL);
}

void cc_scan_rows(struct desk *d)
{
    GtkWidget *list = section(d);
    if (!list) {
        list = column(NULL, 4);
        g_object_set_data_full(G_OBJECT(d->tree), "incoming-scans", g_object_ref_sink(list),
                               g_object_unref);
    }
    /* The source list has just been reread. Match successful registrations
     * by UUID only, including when several scans finished in one refresh. */
    for (GtkWidget *card = gtk_widget_get_first_child(list), *next; card; card = next) {
        next = gtk_widget_get_next_sibling(card);
        const char *id = g_object_get_data(G_OBJECT(card), "published");
        if (id && lookup(d, id))
            remove_scan(card);
    }
    gtk_widget_set_visible(list, gtk_widget_get_first_child(list) != NULL);
    put(d->tree, list, NULL);
    GHashTable *rows = refreshes(d);
    if (rows) {
        GHashTableIter iter;
        gpointer key;
        g_hash_table_iter_init(&iter, rows);
        while (g_hash_table_iter_next(&iter, &key, NULL)) {
            if (!lookup(d, key))
                g_hash_table_iter_remove(&iter);
        }
    }
}

void cc_clear_scan_rows(struct desk *d)
{
    GtkWidget *list = section(d);
    if (list)
        clear_box(list);
    g_object_set_data(G_OBJECT(d->tree), "source-refreshes", NULL);
}

void cc_scan_started(struct desk *d, const char *tag, char **args)
{
    GtkWidget *list = section(d);
    if (!list)
        return;
    for (GtkWidget *card = gtk_widget_get_first_child(list), *next; card; card = next) {
        next = gtk_widget_get_next_sibling(card);
        if (g_object_get_data(G_OBJECT(card), "finished") &&
            !g_strcmp0(args[3], g_object_get_data(G_OBJECT(card), "catalog")) &&
            !g_strcmp0(args[4], g_object_get_data(G_OBJECT(card), "folder")))
            remove_scan(card);
    }
    GtkWidget *card = column(NULL, 3);
    gtk_widget_add_css_class(card, "card");
    GtkWidget *line = row(card, 6);
    GtkWidget *spinner = put(line, gtk_spinner_new(), NULL);
    gtk_spinner_start(GTK_SPINNER(spinner));
    GtkWidget *open = stretch(link_view(line, d, scan, tag, args[5], "link"));
    /* Explorer uses natural width for deep branches. Do not pan it when
     * focus returns to a job whose root path is much wider than the pane. */
    gtk_widget_set_halign(open, GTK_ALIGN_START);
    gtk_label_set_max_width_chars(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(open))), 16);
    cc_initial_tooltip(open, "Open this scan without restarting it");
    GtkWidget *state = caption(line, "mint", "Scanning");
    GtkWidget *progress = caption(card, "mono", "Starting…");
    g_autofree char *path = cc_display_path(args[4]);
    GtkWidget *root_label = caption(card, "sub", "%s", path);
    gtk_label_set_ellipsize(GTK_LABEL(root_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(root_label), 22);
    gtk_label_set_max_width_chars(GTK_LABEL(progress), 24);
    g_object_set_data_full(G_OBJECT(card), "scan-tag", g_strdup(tag), g_free);
    g_object_set_data_full(G_OBJECT(card), "catalog", g_strdup(args[3]), g_free);
    g_object_set_data_full(G_OBJECT(card), "folder", g_strdup(args[4]), g_free);
    g_object_set_data(G_OBJECT(card), "state", state);
    g_object_set_data(G_OBJECT(card), "progress", progress);
    gtk_box_prepend(GTK_BOX(list), card);
    gtk_widget_set_visible(list, TRUE);
}

void cc_scan_progress_row(struct desk *d, const char *tag, const char *text, gboolean stopping)
{
    GtkWidget *card = find_scan(d, tag);
    if (!card || g_object_get_data(G_OBJECT(card), "finished"))
        return;
    if (stopping) {
        GtkWidget *state = g_object_get_data(G_OBJECT(card), "state");
        gtk_label_set_text(GTK_LABEL(state), "Stopping…");
        gtk_widget_set_tooltip_text(state, "Stopping…");
        text = "Waiting for a safe stop…";
    }
    if (text) {
        GtkWidget *progress = g_object_get_data(G_OBJECT(card), "progress");
        gtk_label_set_text(GTK_LABEL(progress), text);
        gtk_widget_set_tooltip_text(progress, text);
    }
}

static void dismiss_row(GtkWidget *button, gpointer data)
{
    (void)button;
    remove_scan(data);
}

static void reload_sources(GtkWidget *button, gpointer data)
{
    (void)button;
    update_project(data);
}

void cc_scan_ended(struct desk *d, const char *tag, char **args, const char *id,
                   const char *failure, gboolean stopped, GKeyFile *record)
{
    GtkWidget *card = find_scan(d, tag);
    if (!card)
        return;
    if (id && lookup(d, id)) {
        remove_scan(card);
        return;
    }
    g_object_set_data(G_OBJECT(card), "finished", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(card), "state", NULL);
    g_object_set_data(G_OBJECT(card), "progress", NULL);
    clear_box(card);
    GtkWidget *line = row(card, 6);
    stretch(caption(line, "strong", "%s", args[5]));
    if (id) {
        g_object_set_data_full(G_OBJECT(card), "published", g_strdup(id), g_free);
        caption(line, "mint", "Published");
        action(card, "Refresh sources", "link", G_CALLBACK(reload_sources), d);
        return;
    }
    caption(line, "gold", "%s", stopped ? "Stopped" : "Needs review");
    caption(card, "sub", "%s", failure ? failure : "No source identifier returned.");
    GtkWidget *buttons = row(card, 6);
    if (record)
        cc_review_attempt(d, buttons, record);
    else
        link_view(buttons, d, jobs, NULL, "Open Activity", "link");
    GtkWidget *hide = action(buttons, "Dismiss", "border", G_CALLBACK(dismiss_row), card);
    cc_initial_tooltip(hide, "Hide this row. Saved attempts remain in Activity.");
}

/* A refresh belongs to an existing UUID. Keep its progress alongside the
 * source even when collapsed, without replacing the last published record. */
void cc_attach_refresh(struct desk *d, const char *id, GtkWidget *expander)
{
    GHashTable *rows = refreshes(d);
    GtkWidget *button = rows ? g_hash_table_lookup(rows, id) : NULL;
    if (button)
        gtk_box_insert_child_after(GTK_BOX(d->tree), button, expander);
}

void cc_refresh_row(struct desk *d, const char *id, const char *text, gboolean failed)
{
    GHashTable *rows = refreshes(d);
    GtkWidget *button = rows ? g_hash_table_lookup(rows, id) : NULL;
    if (!text) {
        if (button) {
            if (gtk_widget_get_parent(button))
                gtk_box_remove(GTK_BOX(d->tree), button);
            g_hash_table_remove(rows, id);
        }
        return;
    }
    g_autofree char *safe = g_utf8_make_valid(text, -1);
    if (!button) {
        if (!rows) {
            rows = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
            g_object_set_data_full(G_OBJECT(d->tree), "source-refreshes", rows,
                                   (GDestroyNotify)g_hash_table_unref);
        }
        button = link_view(NULL, d, scan, id, safe, "link");
        gtk_widget_set_halign(button, GTK_ALIGN_START);
        gtk_label_set_max_width_chars(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(button))), 28);
        g_hash_table_insert(rows, g_strdup(id), g_object_ref_sink(button));
        for (GtkWidget *w = gtk_widget_get_first_child(d->tree); w;
             w = gtk_widget_get_next_sibling(w)) {
            if (!g_strcmp0(id, g_object_get_data(G_OBJECT(w), "source-id"))) {
                cc_attach_refresh(d, id, w);
                break;
            }
        }
    }
    if (failed)
        gtk_widget_add_css_class(button, "gold");
    else
        gtk_widget_remove_css_class(button, "gold");
    GtkWidget *label_widget = gtk_button_get_child(GTK_BUTTON(button));
    gtk_label_set_text(GTK_LABEL(label_widget), safe);
    gtk_widget_set_tooltip_text(button, safe);
}
