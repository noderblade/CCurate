#include "ui.h"

static const char *const rules[] = {"metadata", "name", "path"};

static void choose_rule(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkDropDown *list = g_object_get_data(G_OBJECT(button), "list");
    guint index = gtk_drop_down_get_selected(list);
    if (index < G_N_ELEMENTS(rules))
        replace(&p->selection, rules[index]);
    else if (index - G_N_ELEMENTS(rules) < p->desk->sources->len) {
        char **s = g_ptr_array_index(p->desk->sources, index - G_N_ELEMENTS(rules));
        replace(&p->selection, s[uuid]);
    } else
        return;
    p->offset = 0;
    render(p);
}

static void browse_origins(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (g_object_get_data(G_OBJECT(button), "next"))
        p->offset += 100;
    else
        p->offset -= MIN(p->offset, 100);
    render(p);
}

static void prefer(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    if (p->desk->busy || p->desk->loading) {
        message(p->desk, "Wait for the project to finish updating.");
        return;
    }
    request(p->desk, NULL, changed, "prefer", p->desk->project, p->path, id, path, NULL);
}

static void propose(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkWidget *confirm = g_object_get_data(G_OBJECT(p->header), "confirmation");
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    char **s = lookup(p->desk, id);
    clear_box(confirm);
    caption(confirm, "gold", "Take metadata from %s    /    %s", s ? s[label] : id, path);
    caption(confirm, "sub",
            "Keep the output name and content. Any current approval will be withdrawn.");
    GtkWidget *apply = action(confirm, "Use this original", "primary", G_CALLBACK(prefer), p);
    g_object_set_data_full(G_OBJECT(apply), "source", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(apply), "path", g_strdup(path), g_free);
}

static void results(struct desk *d, struct page *p, char **lines, const char *error)
{
    clear_box(p->content);
    g_auto(GStrv) h = !error && lines && *lines ? fields(*lines, 5) : NULL;
    if (!h || strcmp(h[0], "originals")) {
        caption(p->content, "gold", "%s", error ? error : "Originals unavailable");
        return;
    }
    char **selected = lookup(d, h[2]);
    g_autofree char *bytes = size_text(h[4]);
    caption(p->content, "strong", "Selected    /    %s    /    %s",
            selected ? selected[label] : h[2], h[3]);
    caption(p->content, "sub",
            "%s    ·    %s locations    ·    Identical content may be read from a different "
            "eligible source.",
            bytes, h[1]);
    GtkWidget *confirm = column(p->content, 6);
    g_object_set_data(G_OBJECT(p->header), "confirmation", confirm);
    GtkWidget *pager = row(p->content, 6);
    if (p->offset)
        action(pager, "Previous", "border", G_CALLBACK(browse_origins), p);
    if (g_ascii_strtoull(h[1], NULL, 10) > p->offset + 100) {
        GtkWidget *next = action(pager, "Next", "border", G_CALLBACK(browse_origins), p);
        g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 8);
        if (!f || strcmp(f[0], "origin"))
            continue;
        char **s = lookup(d, f[1]);
        GtkWidget *line = row(p->content, 8);
        stretch(caption(line, "strong", "%s    /    %s", s ? s[label] : f[1], f[2]));
        gboolean chosen = !strcmp(f[3], "selected"), rejected = !strcmp(f[3], "rejected");
        caption(line, chosen ? "mint" : rejected ? "gold" : "sub", "%s", f[3]);
        if (!chosen && !rejected && strcmp(f[3], "partial") && s) {
            GtkWidget *b = action(line, "Review choice", "border", G_CALLBACK(propose), p);
            g_object_set_data_full(G_OBJECT(b), "source", g_strdup(f[1]), g_free);
            g_object_set_data_full(G_OBJECT(b), "path", g_strdup(f[2]), g_free);
        }
        caption(p->content, "link", "%s", f[7]);
        caption(p->content, "mono", "Mode %s    /    Modified %s ns    /    Attributes %s B", f[4],
                f[5], f[6]);
    }
}

void originals_page(struct page *p)
{
    struct desk *d = p->desk;
    caption(p->header, "strong", "Preferred original");
    stretch(caption(p->header, "mono", "/%s", p->path));
    if (!*p->path)
        return;
    GtkWidget *bar = row(p->actions, 8);
    const char *choices[] = {"Metadata present", "Name", "Path", NULL};
    g_autoptr(GtkStringList) names = gtk_string_list_new(choices);
    guint index = 0;
    for (guint i = 0; i < G_N_ELEMENTS(rules); i++)
        if (!g_strcmp0(p->selection, rules[i]))
            index = i;
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        g_autofree char *name = g_strdup_printf("Source    /    %s", s[label]);
        gtk_string_list_append(names, name);
        if (!g_strcmp0(s[uuid], p->selection))
            index = G_N_ELEMENTS(rules) + i;
    }
    GtkWidget *list = put(bar, gtk_drop_down_new(G_LIST_MODEL(g_object_ref(names)), NULL), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(list), index);
    GtkWidget *rank = action(bar, "Rank originals", "border", G_CALLBACK(choose_rule), p);
    g_object_set_data(G_OBJECT(rank), "list", list);
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    const char *rule = index < G_N_ELEMENTS(rules) ? rules[index] : p->selection;
    request(d, p, results, "originals", d->project, p->path, rule, offset, "100", NULL);
}

void inspect_originals(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct page *tab = show(p->desk, originals, NULL, main_group);
    replace(&tab->path, g_object_get_data(G_OBJECT(button), "dest"));
    tab->offset = 0;
    render(tab);
}
