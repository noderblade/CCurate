#include "replacement.h"
#include "issues.h"

static void free_reference(gpointer data)
{
    g_weak_ref_clear(data);
    g_free(data);
}

static void accept_change(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    if (!cc_issue_current(p, button))
        return;
    GtkWidget *menu = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    const char *path = g_object_get_data(G_OBJECT(menu), "destination");
    const char *target = g_object_get_data(G_OBJECT(menu), "target");
    const char *token = g_object_get_data(G_OBJECT(menu), "token");
    GtkEditable *entry = g_object_get_data(G_OBJECT(menu), "entry");
    if (d->busy || d->loading || !token || g_strcmp0(target, gtk_editable_get_text(entry)) ||
        g_strcmp0(g_object_get_data(G_OBJECT(menu), "snapshot"), d->snapshot)) {
        message(d, "The project or archive selection changed. Review the current file again.");
        return;
    }
    if (g_object_get_data(G_OBJECT(button), "omit")) {
        request(d, NULL, changed, "remove", d->project, path, NULL);
    } else {
        request(d, NULL, changed, "replace-current", d->project, path, token,
                *target ? target : NULL, NULL);
    }
    gtk_popover_popdown(GTK_POPOVER(menu));
}

static void proposal(struct desk *d, struct page *p, char **lines, const char *error)
{
    GWeakRef *ref = g_object_get_data(G_OBJECT(p->box), "replacement");
    g_autoptr(GObject) object = ref ? g_weak_ref_get(ref) : NULL;
    if (!object || !gtk_widget_get_visible(GTK_WIDGET(object))) {
        return;
    }
    GtkWidget *box = g_object_get_data(object, "proposal");
    clear_box(box);
    GtkEditable *entry = g_object_get_data(object, "entry");
    if (g_strcmp0(gtk_editable_get_text(entry), g_object_get_data(object, "target"))) {
        caption(box, "gold", "The target changed. Repeat the check.");
        return;
    }
    g_auto(GStrv) result = !error && lines[0] ? fields(lines[0], 11) : NULL;
    if (!result || strcmp(result[0], "replacement")) {
        caption(box, "gold", "%s", error ? error : "Cannot review this path.");
        return;
    }
    g_object_set_data_full(object, "snapshot", g_strdup(d->snapshot), g_free);
    g_object_set_data_full(object, "token", g_strdup(result[1]), g_free);
    caption(box, "strong", "Changed content    /    %s → %s bytes", result[2], result[3]);
    caption(box, "mono", "Mode %s    /    Modified %s ns", result[6], result[7]);
    caption(box, "mono", "%s attribute bytes    /    SHA-512 %s", result[8], result[9]);
    if (*result[10]) {
        caption(box, "gold", "New content already planned at /%s", result[10]);
        caption(box, "sub", "After omission    /    %s → %s bytes", result[4], result[5]);
    } else {
        caption(box, "sub", "After replacement    /    %s → %s bytes", result[4], result[5]);
    }
    caption(box, "gold", "Both edits withdraw approval. Existing files are unchanged.");
    GtkWidget *line = row(box, 6);
    if (!*result[10]) {
        action(line, "Use current file", "primary", G_CALLBACK(accept_change), p);
    }
    GtkWidget *omit = action(line, "Omit from plan", "border", G_CALLBACK(accept_change), p);
    g_object_set_data(G_OBJECT(omit), "omit", GINT_TO_POINTER(1));
}

static void review_change(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    if (!cc_issue_current(p, button))
        return;
    GtkWidget *menu = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    GObject *obj = G_OBJECT(menu);
    GtkEditable *entry = g_object_get_data(obj, "entry");
    const char *target = gtk_editable_get_text(entry);
    const char *path = g_object_get_data(obj, "destination");
    GtkWidget *box = g_object_get_data(obj, "proposal");
    clear_box(box);
    if (d->busy || d->loading || (*target && !g_path_is_absolute(target))) {
        caption(box, "gold", "Wait for pending edits and use an absolute archive root.");
        return;
    }
    GWeakRef *ref = g_new0(GWeakRef, 1);
    g_weak_ref_init(ref, obj);
    g_object_set_data_full(G_OBJECT(p->box), "replacement", ref, free_reference);
    g_object_set_data_full(obj, "target", g_strdup(target), g_free);
    caption(box, "sub", "Checking the catalog and any bound archive…");
    request(d, p, proposal, "replacement", d->project, path, *target ? target : NULL, NULL);
}

static void reset_menu(GtkWidget *menu, gpointer data)
{
    (void)data;
    clear_box(g_object_get_data(G_OBJECT(menu), "proposal"));
    g_object_set_data(G_OBJECT(menu), "token", NULL);
}

void replacement_menu(GtkWidget *parent, struct page *p, const char *path)
{
    GtkWidget *button = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(button), "Changed file");
    GtkWidget *menu = gtk_popover_new();
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 390, -1);
    cc_menu_content(menu, box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), menu);
    g_autofree char *display = cc_display_path(path);
    caption(box, "strong", "Review corrected source    /    %s", display);
    caption(box, "sub", "If copying has started, reconnect the bound archive.");
    GtkWidget *line = row(box, 6);
    GtkWidget *entry = input(line, "Bound archive root", p->desk->target);
    choose(line, entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    g_object_set_data(G_OBJECT(menu), "entry", entry);
    g_object_set_data_full(G_OBJECT(menu), "destination", g_strdup(path), g_free);
    action(box, "Review current file", "border", G_CALLBACK(review_change), p);
    g_object_set_data(G_OBJECT(menu), "proposal", column(box, 6));
    g_signal_connect(menu, "closed", G_CALLBACK(reset_menu), NULL);
}
