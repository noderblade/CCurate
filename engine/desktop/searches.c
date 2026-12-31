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

/* Leave the applied query as plain, editable text so the same expression can
 * be recalled, exported and run from the command line. */
static const struct {
    const char *name, *key, *example;
    const char *choices[7];
} criteria[] = {{"File name contains", "name", "holiday", {NULL}},
                {"Path contains", "path", "Photos/Trips", {NULL}},
                {"Extension", "ext", "raw,jpg,heic", {NULL}},
                {"Source", "source", "Linked catalog", {NULL}},
                {"Size", "size", "10MiB..2GiB", {NULL}},
                {"Modified date · UTC", "date", "2020-01-01..2024-12-31", {NULL}},
                {"Created · UTC", "created", "2008..2015", {NULL}},
                {"Source count", "sources", "2..", {NULL}},
                {"Path count", "paths", "3..", {NULL}},
                {"Status",
                 "status",
                 NULL,
                 {"verified", "unverified", "empty", "reviewed", "unreviewed", "rejected", NULL}},
                {"Virtual output", "plan", NULL, {"in", "out", NULL}},
                {"Entry type", "kind", NULL, {"file", "dir", "link", "special", NULL}},
                {"Detected format", "format", "jpeg,png,heif", {NULL}},
                {"One row per verified content", "distinct", NULL, {"yes", NULL}}};

struct filter_form {
    GtkEditable *query;
    struct page *page;
    GtkDropDown *field;
    GtkWidget *editor, *value;
};

static void change_field(GtkDropDown *field, GParamSpec *spec, gpointer data)
{
    (void)spec;
    struct filter_form *form = data;
    guint index = gtk_drop_down_get_selected(field);
    if (index >= G_N_ELEMENTS(criteria))
        return;
    clear_box(form->editor);
    if (!strcmp(criteria[index].key, "source")) {
        GPtrArray *sources = form->page->desk->sources;
        g_autoptr(GtkStringList) names = gtk_string_list_new(NULL);
        for (guint i = 0; i < sources->len; i++) {
            char **s = g_ptr_array_index(sources, i);
            g_autofree char *text = g_strdup_printf("%s    /    %.8s", s[label], s[uuid]);
            gtk_string_list_append(names, text);
        }
        form->value =
            put(form->editor, gtk_drop_down_new(G_LIST_MODEL(g_object_ref(names)), NULL), NULL);
    } else if (criteria[index].choices[0]) {
        form->value =
            put(form->editor, gtk_drop_down_new_from_strings(criteria[index].choices), NULL);
    } else {
        form->value = input(form->editor, criteria[index].example, NULL);
        caption(form->editor, "sub", "Example    %s", criteria[index].example);
    }
}

static void append_term(GString *text, const char *key, const char *value)
{
    g_string_append_printf(text, " %s:\"", key);
    for (; *value; value++) {
        if (*value == '\\' || *value == '"')
            g_string_append_c(text, '\\');
        g_string_append_c(text, *value);
    }
    g_string_append_c(text, '"');
}

GString *search_expression(const char *query)
{
    if (g_str_has_prefix(query, "? "))
        return g_string_new(query);
    GString *text = g_string_new("?");
    if (*query) {
        size_t marks = strspn(query, "?");
        append_term(text, "path", query + (marks > 1 && query[marks] == ' '));
    }
    return text;
}

static void apply_criterion(GtkWidget *button, gpointer data)
{
    struct filter_form *form = data;
    GtkEditable *query = form->query;
    const char *previous = gtk_editable_get_text(query);
    guint index = gtk_drop_down_get_selected(form->field);
    if (index >= G_N_ELEMENTS(criteria))
        return;
    const char *value = NULL;
    if (GTK_IS_DROP_DOWN(form->value)) {
        guint which = gtk_drop_down_get_selected(GTK_DROP_DOWN(form->value));
        if (which == GTK_INVALID_LIST_POSITION)
            return;
        if (!strcmp(criteria[index].key, "source")) {
            GPtrArray *sources = form->page->desk->sources;
            if (which >= sources->len)
                return;
            char **s = g_ptr_array_index(sources, which);
            value = s[uuid];
        } else
            value = criteria[index].choices[which];
    } else
        value = gtk_editable_get_text(GTK_EDITABLE(form->value));
    if (!value || !*value) {
        gtk_widget_grab_focus(form->value);
        return;
    }
    g_autoptr(GString) text = search_expression(previous);
    append_term(text, criteria[index].key, value);
    gtk_editable_set_text(query, text->str);
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    g_signal_emit_by_name(query, "activate");
}

static void reset_query(GtkWidget *button, gpointer data)
{
    gtk_editable_set_text(GTK_EDITABLE(data), "");
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    g_signal_emit_by_name(data, "activate");
}

static void filter_button(struct page *p, GtkWidget *parent, GtkWidget *entry)
{
    GtkWidget *button = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(button), "Filters");
    GtkWidget *menu = gtk_popover_new();
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 340, -1);
    caption(box, "small", "FILTER ALL CATALOGS");
    caption(box, "sub", "One condition per field. Edit the query to change a filter.");
    const char *names[G_N_ELEMENTS(criteria) + 1] = {NULL};
    for (guint i = 0; i < G_N_ELEMENTS(criteria); i++)
        names[i] = criteria[i].name;
    struct filter_form *form = g_new0(struct filter_form, 1);
    g_object_set_data_full(G_OBJECT(menu), "form", form, g_free);
    form->page = p;
    form->query = GTK_EDITABLE(entry);
    form->field = GTK_DROP_DOWN(put(box, gtk_drop_down_new_from_strings(names), NULL));
    form->editor = column(box, 4);
    g_signal_connect(form->field, "notify::selected", G_CALLBACK(change_field), form);
    change_field(form->field, NULL, form);
    GtkWidget *buttons = row(box, 6);
    action(buttons, "Clear all", "border", G_CALLBACK(reset_query), entry);
    stretch(action(buttons, "Add filter and search", "primary", G_CALLBACK(apply_criterion), form));
    gtk_popover_set_child(GTK_POPOVER(menu), box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), menu);
}

void saved_searches(struct page *p, GtkWidget *parent, GtkWidget *entry)
{
    filter_button(p, parent, entry);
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
