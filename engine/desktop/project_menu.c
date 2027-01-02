#include "path_check.h"
#include "ui.h"
#include "ccurate/status.h"

/* A popover has a private request lifetime, just like a tab. An old response
 * cannot populate another project's notes after reset_tabs changes generation. */
static void free_editor(gpointer data)
{
    struct page *p = data;
    g_free(p->selection);
    g_free(p);
}

static GtkTextBuffer *notes_buffer(struct page *p)
{
    return gtk_text_view_get_buffer(GTK_TEXT_VIEW(p->content));
}

static char *notes_text(struct page *p)
{
    GtkTextBuffer *buffer = notes_buffer(p);
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    return gtk_text_buffer_get_text(buffer, &start, &end, TRUE);
}

static void notes_loaded(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_status *result = d->status_reply;
    if (!error && result && strcmp(result->revision, d->source_revision))
        error = "Project revision changed. Refresh the project before reloading notes.";
    if (error || !result || !result->notes || !g_utf8_validate(result->notes, -1, NULL)) {
        gtk_label_set_text(GTK_LABEL(p->summary), error ? error : "Cannot read project notes.");
        /* Keep a previously loaded draft accessible if reload failed. */
        gtk_widget_set_sensitive(p->content, p->selection != NULL);
        gtk_widget_set_sensitive(p->apply, p->selection != NULL);
        return;
    }
    replace(&p->selection, result->notes);
    gtk_text_buffer_set_text(notes_buffer(p), result->notes, -1);
    gtk_text_buffer_set_modified(notes_buffer(p), FALSE);
    gtk_widget_set_sensitive(p->content, TRUE);
    gtk_widget_set_sensitive(p->apply, TRUE);
    gtk_label_set_text(GTK_LABEL(p->summary), "Notes stay with this project.");
}

static void notes_saved(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    gtk_widget_set_sensitive(p->content, TRUE);
    gtk_widget_set_sensitive(p->apply, TRUE);
    gtk_label_set_text(GTK_LABEL(p->summary), error ? error : "Saved in this project.");
    if (!error) {
        g_free(p->selection);
        p->selection = notes_text(p);
        gtk_text_buffer_set_modified(notes_buffer(p), FALSE);
    }
}

static void save_notes(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    (void)button;
    if (d->busy || d->loading || d->restoring || !p->selection) {
        gtk_label_set_text(GTK_LABEL(p->summary), "Wait for the current task before saving.");
        return;
    }
    g_autofree char *text = notes_text(p);
    gtk_widget_set_sensitive(p->apply, FALSE);
    gtk_widget_set_sensitive(p->content, FALSE);
    gtk_label_set_text(GTK_LABEL(p->summary), "Saving…");
    request(d, p, notes_saved, "set-notes", d->project, text, p->selection, NULL);
}

static void reload_notes(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (p->desk->busy) {
        return;
    }
    if (button && gtk_text_buffer_get_modified(notes_buffer(p)) &&
        !g_object_get_data(G_OBJECT(button), "discard")) {
        gtk_button_set_label(GTK_BUTTON(button), "Discard changes?");
        g_object_set_data(G_OBJECT(button), "discard", GINT_TO_POINTER(1));
        return;
    }
    if (button) {
        gtk_button_set_label(GTK_BUTTON(button), "Reload");
        g_object_set_data(G_OBJECT(button), "discard", NULL);
    }
    gtk_widget_set_sensitive(p->content, FALSE);
    gtk_widget_set_sensitive(p->apply, FALSE);
    request(p->desk, p, notes_loaded, "notes", p->desk->project, NULL);
}

static struct page *editor(struct desk *d)
{
    GtkWidget *box = cc_menu_get_content(d->project_menu);
    return box ? g_object_get_data(G_OBJECT(box), "page") : NULL;
}

gboolean cc_notes_pending(struct desk *d)
{
    struct page *p = editor(d);
    if (!p || !gtk_text_buffer_get_modified(notes_buffer(p))) {
        return FALSE;
    }
    gtk_label_set_text(GTK_LABEL(p->summary), "Save the notes or reload to discard changes.");
    cc_toolbar_popup(g_object_get_data(G_OBJECT(d->window), "tool-project"));
    return TRUE;
}

static void switch_checked(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    if (cc_notes_pending(p->desk))
        return;
    cc_switch_project(p->desk, gtk_editable_get_text(GTK_EDITABLE(p->entry)), NULL, p->summary);
    gtk_popover_popdown(GTK_POPOVER(p->desk->project_menu));
}

static void switch_project(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    if (d->busy || d->loading || d->restoring || cc_notes_pending(d)) {
        return;
    }
    const char *file = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!g_path_is_absolute(file)) {
        gtk_label_set_text(GTK_LABEL(p->summary), "Choose an existing project file.");
        return;
    }
    const struct cc_path_input field = {p->entry, CC_EXISTING_FILE,
                                        "Choose an existing project file."};
    cc_check_paths(d, button, p->summary, &field, 1, switch_checked, p);
}

static void populate(GtkWidget *menu, gpointer data)
{
    struct desk *d = data;
    if (editor(d)) {
        return;
    }
    struct page *p = g_new0(struct page, 1);
    p->desk = d;
    p->type = commands;
    p->box = column(NULL, 8);
    gtk_widget_set_size_request(p->box, 430, -1);
    g_object_set_data_full(G_OBJECT(p->box), "page", p, free_editor);
    cc_menu_content(menu, p->box);
    caption(p->box, "strong", "%s", d->name);
    GtkWidget *location = caption(p->box, "sub", "%s", d->project);
    gtk_label_set_selectable(GTK_LABEL(location), TRUE);
    caption(p->box, "small", "PROJECT NOTES");
    p->content = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(p->content), GTK_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(scroll(p->box, p->content), -1, 150);
    GtkWidget *buttons = row(p->box, 6);
    p->apply = action(buttons, "Save notes", "primary", G_CALLBACK(save_notes), p);
    action(buttons, "Reload", "border", G_CALLBACK(reload_notes), p);
    p->summary = caption(p->box, "sub", "Reading notes…");
    gtk_label_set_wrap(GTK_LABEL(p->summary), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(p->summary), 52);
    gtk_label_set_ellipsize(GTK_LABEL(p->summary), PANGO_ELLIPSIZE_NONE);
    put(p->box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(p->box, "small", "SWITCH PROJECT    /    Ctrl+O");
    GtkWidget *path = row(p->box, 6);
    p->entry = input(path, "Existing project file", NULL);
    choose(path, p->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    action(p->box, "Save workspace and switch", "border", G_CALLBACK(switch_project), p);
    reload_notes(NULL, p);
}

void cc_project_menu(GtkWidget *parent, struct desk *d)
{
    GtkWidget *button = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(button), "Project");
    d->project_menu = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), d->project_menu);
    g_signal_connect(d->project_menu, "show", G_CALLBACK(populate), d);
}
