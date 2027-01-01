#include "win_restore.h"

struct form {
    GtkWidget *archive_path, *id, *scope, *target, *review, *confirm;
    cc_restore_launch launch;
    gpointer owner;
    char *ticket;
};

static void release(gpointer data)
{
    struct form *form = data;
    g_free(form->ticket);
    g_free(form);
}

static void edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct form *form = g_object_get_data(G_OBJECT(data), "restore-form");
    if (form) {
        g_clear_pointer(&form->ticket, g_free);
        gtk_widget_set_sensitive(form->confirm, FALSE);
        gtk_label_set_text(GTK_LABEL(form->review), "Preview before restoring.");
    }
}

static void submit_restore(GtkWidget *button, gpointer data)
{
    struct form *form = data;
    const char *archive_path = gtk_editable_get_text(GTK_EDITABLE(form->archive_path));
    const char *id = gtk_editable_get_text(GTK_EDITABLE(form->id));
    const char *target = gtk_editable_get_text(GTK_EDITABLE(form->target));
    const char *folder = gtk_editable_get_text(GTK_EDITABLE(form->scope));
    const char *ticket = button == form->confirm ? form->ticket : NULL;
    if (button == form->confirm && !ticket)
        return;
    if (!g_path_is_absolute(archive_path)) {
        gtk_label_set_text(GTK_LABEL(form->review), "Choose the live archive folder above.");
        gtk_widget_grab_focus(form->archive_path);
    } else if (!g_uuid_string_is_valid(id)) {
        gtk_label_set_text(GTK_LABEL(form->review), "Enter the source UUID shown in Sources.");
        gtk_widget_grab_focus(form->id);
    } else if (!g_path_is_absolute(target)) {
        gtk_label_set_text(GTK_LABEL(form->review), "Choose a separate, existing working folder.");
        gtk_widget_grab_focus(form->target);
    } else {
        gtk_widget_set_sensitive(form->confirm, FALSE);
        gtk_label_set_text(GTK_LABEL(form->review), ticket ? "Restoring and verifying files…"
                                                           : "Checking paths and live bytes…");
        g_autofree char *scope = g_uri_escape_string(folder, "/", TRUE);
        form->launch(form->owner, archive_path, id, target, scope, ticket);
    }
}

GtkWidget *cc_win_restore_form(GtkWidget *parent, GtkWidget *archive_path, cc_restore_launch launch,
                               gpointer owner)
{
    GtkWidget *panel = put(parent, gtk_expander_new("Restore original tree"), NULL);
    GtkWidget *box = column(NULL, 5);
    gtk_expander_set_child(GTK_EXPANDER(panel), box);
    struct form *form = g_new0(struct form, 1);
    g_object_set_data_full(G_OBJECT(panel), "restore-form", form, release);
    form->archive_path = archive_path;
    form->launch = launch;
    form->owner = owner;
    form->id = input(box, "Original source UUID", "");
    form->scope = input(box, "Optional original subtree, for example Photos/2024", "");
    GtkWidget *line = row(box, 4);
    form->target = input(line, "Existing working folder", "");
    choose(line, form->target, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    form->review = caption(box, "sub", "Preview before restoring.");
    gtk_label_set_selectable(GTK_LABEL(form->review), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(form->review), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(form->review), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(form->review), PANGO_WRAP_WORD_CHAR);
    action(box, "Preview restore", "border", G_CALLBACK(submit_restore), form);
    form->confirm = action(box, "Restore and verify", "primary", G_CALLBACK(submit_restore), form);
    gtk_widget_set_sensitive(form->confirm, FALSE);
    GtkWidget *entries[] = {archive_path, form->id, form->target, form->scope};
    for (size_t i = 0; i < G_N_ELEMENTS(entries); ++i)
        g_signal_connect_object(entries[i], "changed", G_CALLBACK(edited), panel, 0);
    return panel;
}

void cc_win_restore_result(GtkWidget *panel, const char *response, gboolean checking,
                           gboolean success)
{
    if (!panel)
        return;
    struct form *form = g_object_get_data(G_OBJECT(panel), "restore-form");
    g_clear_pointer(&form->ticket, g_free);
    g_autoptr(GString) summary = g_string_new(NULL);
    g_auto(GStrv) lines = g_strsplit(response ? response : "", "\n", -1);
    for (guint i = 0; lines[i]; ++i) {
        size_t length = strlen(lines[i]);
        if (length && lines[i][length - 1] == '\r')
            lines[i][length - 1] = 0;
        g_auto(GStrv) entry = fields(lines[i], 2);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "review")) {
            if (checking && success && strlen(entry[1]) == 64)
                replace(&form->ticket, entry[1]);
            continue;
        }
        if (!strcmp(entry[0], "issue") && entry[2]) {
            g_autofree char *path = cc_display_path(entry[2]);
            g_string_append_printf(summary, "%s    %s\n", entry[1], path);
        } else if (!strcmp(entry[0], "result") || !strcmp(entry[0], "metadata")) {
            g_string_append_printf(summary, "%s\n", entry[1]);
        } else {
            const char *title = !strcmp(entry[0], "files")         ? "Files"
                                : !strcmp(entry[0], "folders")      ? "Folders"
                                : !strcmp(entry[0], "empty_files")  ? "Empty files"
                                : !strcmp(entry[0], "missing")      ? "Unavailable"
                                : !strcmp(entry[0], "conflicts")    ? "Conflicts"
                                : !strcmp(entry[0], "free_bytes")   ? "Free bytes"
                                                                    : "Required bytes";
            g_string_append_printf(summary, "%s    %s\n", title, entry[1]);
        }
    }
    if (!success)
        g_string_append(summary, checking ? "Restore blocked. Check the selection and run a new preview."
                                         : "Restore incomplete. Check the files already created.");
    else if (form->ticket)
        g_string_append(summary, "Restore these names to the selected folder without overwriting.");
    gtk_label_set_text(GTK_LABEL(form->review), summary->str);
    gtk_widget_set_sensitive(form->confirm, form->ticket != NULL);
}
