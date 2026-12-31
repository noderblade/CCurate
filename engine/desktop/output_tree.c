#include "ui.h"

static void enter_folder(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    replace(&p->path, g_object_get_data(G_OBJECT(button), "path"));
    p->offset = 0;
    render(p);
}

static void step_folder(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (g_object_get_data(G_OBJECT(button), "next"))
        p->offset += 100;
    else
        p->offset -= MIN(p->offset, 100);
    render(p);
}

static void pin_here(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    if (!g_utf8_validate(p->path, -1, NULL)) {
        message(p->desk, "This folder name cannot be entered as a UTF-8 destination.");
        return;
    }
    replace(&p->desk->dest, p->path);
    gtk_editable_set_text(GTK_EDITABLE(p->entry), p->path);
    message(p->desk, "Pinned for new selections. Existing marked batches keep their folder.");
}

static void inspect_original(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(button), "source-path");
    const char *id = g_object_get_data(G_OBJECT(button), "source-id");
    if (!lookup(p->desk, id)) {
        message(p->desk, "Original source unavailable.");
        return;
    }
    replace(&p->selection, path);
    replace(&p->selection_id, id);
    preview_selected(p);
}

static void change_output(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkPopover *menu = GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER));
    const char *old = g_object_get_data(G_OBJECT(menu), "dest");
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "entry");
    const char *dest = entry ? gtk_editable_get_text(entry) : NULL;
    if (d->busy || d->loading) {
        message(d, "Wait for pending project changes before editing the output.");
        return;
    }
    if (entry && (!*dest || !strcmp(old, dest))) {
        message(d, "Choose a different relative destination.");
        return;
    }
    const char *confirmed = g_object_get_data(G_OBJECT(button), "confirm");
    if (g_strcmp0(confirmed, dest ? dest : old)) {
        g_object_set_data_full(G_OBJECT(button), "confirm", g_strdup(dest ? dest : old), g_free);
        gtk_button_set_label(GTK_BUTTON(button), entry ? "Confirm move" : "Confirm removal");
        return;
    }
    request(d, NULL, changed, entry ? "move" : "remove", d->project, old, dest, NULL);
    gtk_popover_popdown(menu);
}

static void edit_actions(GtkWidget *menu, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(menu), "dest");
    const char *count = g_object_get_data(G_OBJECT(menu), "count");
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 340, -1);
    gtk_popover_set_child(GTK_POPOVER(menu), box);
    caption(box, "small", "EDIT VIRTUAL OUTPUT");
    caption(box, "mono", "%s", path);
    if (count)
        caption(box, "gold", "%s planned entries affected", count);
    else
        caption(box, "gold", "Also affects all planned entries below this path.");
    caption(box, "sub", "Originals and physical copies stay unchanged.");
    if (p->desk->approved)
        caption(box, "gold", "This edit requires a new approval.");
    GtkWidget *entry =
        input(box, "Full relative output path", g_utf8_validate(path, -1, NULL) ? path : "");
    GtkWidget *line = row(box, 6);
    GtkWidget *move = action(line, "Move or rename", "border", G_CALLBACK(change_output), p);
    g_object_set_data(G_OBJECT(move), "entry", entry);
    action(line, "Remove from plan", "border", G_CALLBACK(change_output), p);
}

void output_actions(GtkWidget *parent, struct page *p, const char *path, const char *count)
{
    GtkWidget *menu = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Edit");
    GtkWidget *popover = gtk_popover_new();
    g_object_set_data_full(G_OBJECT(popover), "dest", g_strdup(path), g_free);
    g_object_set_data_full(G_OBJECT(popover), "count", g_strdup(count), g_free);
    g_signal_connect(popover, "show", G_CALLBACK(edit_actions), p);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
}

static void tree_rows(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = p->content;
    g_auto(GStrv) head = !error && lines[0] ? fields(lines[0], 2) : NULL;
    if (!head || strcmp(head[0], "folder")) {
        caption(box, "gold", "%s", error ? error : "Virtual folder unavailable");
        return;
    }
    if (!d->approved && !d->unavailable)
        gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(p->box), "validate"), TRUE);
    guint64 total = g_ascii_strtoull(head[1], NULL, 10);
    if (p->offset && p->offset >= total) {
        p->offset = total ? (total - 1) / 100 * 100 : 0;
        render(p);
        return;
    }
    GtkWidget *nav = row(box, 8);
    stretch(caption(nav, "small", "%" G_GUINT64_FORMAT " ENTRIES    /    PAGE %" G_GUINT64_FORMAT,
                    total, p->offset / 100 + 1));
    if (p->offset)
        action(nav, "Previous", "border", G_CALLBACK(step_folder), p);
    if (total - p->offset > 100) {
        GtkWidget *next = action(nav, "Next", "border", G_CALLBACK(step_folder), p);
        g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
    }
    GtkWidget *rows = column(box, 2);
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 7);
        if (!entry || strcmp(entry[0], "child"))
            continue;
        GtkWidget *line = row(rows, 8);
        gboolean folder = !strcmp(entry[1], "dir");
        g_autofree char *leaf = g_path_get_basename(entry[2]);
        g_autofree char *title = g_strconcat(folder ? "›   " : "", leaf, NULL);
        GtkWidget *open =
            stretch(action(line, title, folder ? "gold" : "mono",
                           folder ? G_CALLBACK(enter_folder) : G_CALLBACK(inspect_original), p));
        g_object_set_data_full(G_OBJECT(open), "path", g_strdup(entry[2]), g_free);
        if (folder)
            caption(line, "sub", "%s items", entry[4]);
        else {
            char **s = lookup(d, entry[5]);
            g_object_set_data_full(G_OBJECT(open), "source-path", g_strdup(entry[6]), g_free);
            g_object_set_data_full(G_OBJECT(open), "source-id", g_strdup(entry[5]), g_free);
            GtkWidget *name =
                caption(line, s && *s[root] ? "mint" : "sub", "%s", s ? s[label] : "Unavailable");
            gtk_label_set_max_width_chars(GTK_LABEL(name), 18);
            g_autofree char *details =
                g_strdup_printf("Output    %s\nPreview original    %s    /    %s", entry[2],
                                s ? s[label] : entry[5], entry[6]);
            g_autofree char *safe = g_utf8_make_valid(details, -1);
            gtk_widget_set_tooltip_text(open, safe);
        }
        g_autofree char *size = size_text(entry[3]);
        caption(line, "mono", "%s", size);
        if (!folder && strcmp(entry[3], "0")) {
            GtkWidget *btn = action(line, "Originals", "link", G_CALLBACK(inspect_originals), p);
            g_object_set_data_full(G_OBJECT(btn), "dest", g_strdup(entry[2]), g_free);
        }
        output_actions(line, p, entry[2], entry[4]);
    }
}

void output_tree(struct page *p)
{
    GtkWidget *line = row(p->content, 6);
    if (*p->path) {
        action(line, "Root", "border", G_CALLBACK(enter_folder), p);
        g_autofree char *parent = g_path_get_dirname(p->path);
        GtkWidget *up = action(line, "Up", "border", G_CALLBACK(enter_folder), p);
        g_object_set_data_full(G_OBJECT(up), "path", g_strdup(!strcmp(parent, ".") ? "" : parent),
                               g_free);
    }
    stretch(caption(line, "strong", "/%s", p->path));
    action(line, "Pin here", "link", G_CALLBACK(pin_here), p);
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    request(p->desk, p, tree_rows, "plan-tree", p->desk->project, p->path, offset, "100", NULL);
}
