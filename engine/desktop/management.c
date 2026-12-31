#include "ui.h"

static void reset_review(GtkWidget *field, gpointer data)
{
    struct page *p = data;
    (void)field;
    g_object_set_data(G_OBJECT(p->box), "maintenance", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "maintenance-review"));
}

static void completed_edit(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    (void)d;
    if (!p) {
        return;
    }
    reset_review(NULL, p);
    GtkWidget *review = g_object_get_data(G_OBJECT(p->box), "maintenance-review");
    if (error) {
        caption(review, "gold", "%s", error);
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "inventory", NULL);
    g_object_set_data(G_OBJECT(p->box), "archive-scope", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "archive-list"));
    g_object_set_data(G_OBJECT(p->box), "archive-verified", NULL);
    g_object_set_data(G_OBJECT(p->box), "archive-file", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "archive-preview"));
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    caption(review, "mint", "Operation completed. Inspect the archive for current mappings.");
}

static void apply_change(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    char **args = g_object_get_data(G_OBJECT(p->box), "maintenance");
    if (!args || d->busy || d->loading || !gtk_expander_get_expanded(
            g_object_get_data(G_OBJECT(p->box), "manage"))) {
        message(d, "Review this file in Manage files before confirming.");
        return;
    }
    gtk_widget_set_sensitive(button, FALSE);
    submit(d, p, completed_edit, (const char **)args);
}

static void reviewed(struct desk *d, struct page *p, char **lines, const char *error)
{
    GObject *obj = G_OBJECT(p->box);
    char **pending_args = g_object_get_data(obj, "maintenance");
    if (!pending_args) {
        return;
    }
    GtkWidget *review = g_object_get_data(obj, "maintenance-review");
    clear_box(review);
    g_auto(GStrv) result = !error && lines[0] ? fields(lines[0], 4) : NULL;
    if (!result || strcmp(result[0], "review") || strlen(result[1]) != 64) {
        g_object_set_data(obj, "maintenance", NULL);
        caption(review, "gold", "%s", error ? error : "Review expired. Check the file again.");
        return;
    }
    gboolean folder = !strcmp(pending_args[1], "archive-folder");
    gboolean removal = !folder && !strcmp(pending_args[4], "remove");
    gboolean move = !folder && !strcmp(pending_args[4], "relocate");
    gsize n = g_strv_length(pending_args);
    char **args = g_renew(char *, g_object_steal_data(obj, "maintenance"), n + 2);
    args[n] = g_strdup(result[1]);
    args[n + 1] = NULL;
    g_object_set_data_full(obj, "maintenance", args, (GDestroyNotify)g_strfreev);
    caption(review, "strong", "%s    /    %s", args[3], result[3]);
    const char *confirm;
    if (folder) {
        caption(review, "gold", "Create or finish this physical archive folder?    %s", args[4]);
        confirm = "Create physical folder";
    } else if (removal) {
        caption(review, "gold", "Permanently remove this physical file?    %s", args[5]);
        caption(review, "sub", "A live original matched. Both copies will be checked again.");
        confirm = "Remove physical copy";
    } else {
        caption(review, "strong", "%s mappings    %s → %s", result[2], args[5], args[6]);
        if (move) {
            caption(review, "gold", "Move the physical item and update its recorded paths?");
            confirm = "Move physical item";
        } else {
            caption(review, "sub", "Only the recorded path changes. The transfer history stays intact.");
            confirm = "Update mappings";
        }
    }
    if (lines[1] && *lines[1]) {
        g_autoptr(GString) links = g_string_new(NULL);
        for (size_t i = 1; lines[i]; ++i) {
            g_auto(GStrv) entry = fields(lines[i], 4);
            if (entry && !strcmp(entry[0], "link")) {
                g_autofree char *path = cc_display_path(entry[2]);
                g_autofree char *target = cc_display_path(entry[3]);
                g_string_append_printf(links, "%s    %s → %s\n", entry[1], path, target);
            }
        }
        caption(review, "small", "AFFECTED ORIGINALS    /    SOURCE AND ARCHIVE PATH");
        GtkWidget *scroll = put(review, gtk_scrolled_window_new(), NULL);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 92);
        GtkWidget *text = gtk_label_new(links->str);
        gtk_label_set_selectable(GTK_LABEL(text), TRUE);
        gtk_label_set_xalign(GTK_LABEL(text), 0);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), text);
    }
    GtkWidget *buttons = row(review, 8);
    GtkWidget *cancel = action(buttons, "Cancel", "primary", G_CALLBACK(reset_review), p);
    action(buttons, confirm, "border", G_CALLBACK(apply_change), p);
    gtk_widget_set_focusable(cancel, TRUE);
    gtk_widget_grab_focus(cancel);
    (void)d;
}

static void request_edit(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GObject *obj = G_OBJECT(p->box);
    const char *root_path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    const char *from = gtk_editable_get_text(g_object_get_data(obj, "recorded"));
    const char *to = gtk_editable_get_text(g_object_get_data(obj, "actual"));
    const char *op = g_object_get_data(G_OBJECT(button), "verb");
    gboolean folder = !strcmp(op, "archive-folder");
    gboolean relocate = !strcmp(op, "review-relocate");
    gboolean moving = relocate || !strcmp(op, "review-move");
    if (d->busy || d->loading) {
        message(d, "Wait for the current archive operation.");
        return;
    }
    reset_review(NULL, p);
    GtkWidget *review = g_object_get_data(obj, "maintenance-review");
    if (!g_path_is_absolute(root_path) || (!folder && !*from) || ((folder || moving) && !*to)) {
        caption(review, "gold", "Choose the archive root and enter the required relative paths.");
        return;
    }
    if (!strcmp(op, "recover")) {
        request(d, p, completed_edit, "archive-manage", d->project, root_path, op, from, NULL);
        return;
    }
    const char *effect = relocate ? "relocate" : moving ? "accept-move" : "remove";
    const char *pending_args[] = {d->cli, folder ? "archive-folder" : "archive-manage", d->project,
                                  root_path, folder ? to : effect, folder ? NULL : from,
                                  moving ? to : NULL, NULL};
    g_object_set_data_full(obj, "maintenance", g_strdupv((char **)pending_args),
                           (GDestroyNotify)g_strfreev);
    caption(review, "sub", "Checking recorded paths and live content…");
    if (folder) {
        request(d, p, reviewed, "archive-folder", d->project, root_path, to, NULL);
    } else {
        request(d, p, reviewed, "archive-manage", d->project, root_path, op, from,
                moving ? to : "--links", moving ? "--links" : NULL, NULL);
    }
}

void cc_archive_management(GtkWidget *parent, struct page *p)
{
    GObject *obj = G_OBJECT(p->box);
    g_object_set_data(obj, "maintenance", NULL);
    GtkWidget *expand = put(parent, gtk_expander_new("Manage files    /    Physical archive"), NULL);
    g_object_set_data(obj, "manage", expand);
    GtkWidget *form = column(NULL, 6);
    gtk_expander_set_child(GTK_EXPANDER(expand), form);
    caption(form, "sub", "Ctrl+E finds moved files. Ctrl+A audits recorded outputs.");
    GtkWidget *from = input(form, "Recorded relative path", "");
    GtkWidget *to = input(form, "New relative path or current path after a move", "");
    g_object_set_data(obj, "recorded", from);
    g_object_set_data(obj, "actual", to);
    GtkWidget *relocate = action(form, "Review physical move    F6", "border",
                                 G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(relocate), "verb", "review-relocate");
    g_object_set_data(obj, "relocate-action", relocate);
    GtkWidget *folder = action(form, "Review new folder    F7", "border",
                               G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(folder), "verb", "archive-folder");
    g_object_set_data(obj, "folder-action", folder);
    GtkWidget *move = action(form, "Check moved file or folder", "border",
                             G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(move), "verb", "review-move");
    GtkWidget *remove_btn = action(form, "Review removal    Ctrl+Delete", "border",
                                   G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(remove_btn), "verb", "review-remove");
    g_object_set_data(obj, "remove-action", remove_btn);
    GtkWidget *recover = action(form, "Recover staged file without overwrite", "border",
                                G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(recover), "verb", "recover");
    g_object_set_data(obj, "maintenance-review", column(form, 6));
    g_signal_connect(from, "changed", G_CALLBACK(reset_review), p);
    g_signal_connect(to, "changed", G_CALLBACK(reset_review), p);
    g_signal_connect(p->entry, "changed", G_CALLBACK(reset_review), p);
}

gboolean cc_archive_key(struct page *p, guint key, GdkModifierType state)
{
    if (p->type != archive ||
        state & (GDK_SHIFT_MASK | GDK_ALT_MASK)) {
        return FALSE;
    }
    GObject *obj = G_OBJECT(p->box);
    gboolean ctrl = (state & GDK_CONTROL_MASK) != 0;
    if (ctrl && (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) &&
        gtk_expander_get_expanded(g_object_get_data(obj, "archive-index")) &&
        g_object_get_data(obj, "archive-verified")) {
        cc_preview_archive(p, TRUE);
        return TRUE;
    }
    const char *name = ctrl && key == GDK_KEY_e ? "inspect-action" :
                       ctrl && key == GDK_KEY_a ? "audit-action" : NULL;
    if (p->desk->project && *p->desk->project &&
        gtk_expander_get_expanded(g_object_get_data(obj, "manage"))) {
        if (ctrl && key == GDK_KEY_Delete) {
            name = "remove-action";
        } else if (!ctrl && key == GDK_KEY_F6) {
            name = "relocate-action";
        } else if (!ctrl && key == GDK_KEY_F7) {
            name = "folder-action";
        }
    }
    GtkWidget *button = name ? g_object_get_data(obj, name) : NULL;
    if (!button) {
        return FALSE;
    }
    g_signal_emit_by_name(button, "clicked");
    return TRUE;
}
