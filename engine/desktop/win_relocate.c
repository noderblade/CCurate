/* Each confirmation belongs to an explicit live check. The reader performs
 * the authoritative path, publication, content and review-token checks. */
#include "win_relocate.h"
#include <string.h>

struct move_form {
    GtkWidget *archive_path, *from, *to, *summary, *confirm;
    cc_relocate_launch launch;
    gpointer owner;
    char *ticket;
    gboolean checking;
};

static void release(gpointer data)
{
    struct move_form *form = data;
    g_free(form->ticket);
    g_free(form);
}

static GtkWidget *move_message(GtkWidget *parent, const char *text)
{
    GtkWidget *notice = caption(parent, "sub", "%s", text);
    gtk_label_set_ellipsize(GTK_LABEL(notice), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(notice), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(notice), PANGO_WRAP_WORD_CHAR);
    return notice;
}

static void edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct move_form *form = g_object_get_data(G_OBJECT(data), "move-form");
    if (!form)
        return;
    form->checking = FALSE;
    g_clear_pointer(&form->ticket, g_free);
    gtk_widget_set_sensitive(form->confirm, FALSE);
    gtk_button_set_label(GTK_BUTTON(form->confirm), "Move file and update ledger");
    gtk_label_set_text(GTK_LABEL(form->summary), "Review both paths before confirming.");
}

static void submit_relocation(GtkWidget *button, gpointer data)
{
    struct move_form *form = data;
    const char *archive_path = gtk_editable_get_text(GTK_EDITABLE(form->archive_path));
    const char *from = gtk_editable_get_text(GTK_EDITABLE(form->from));
    const char *to = gtk_editable_get_text(GTK_EDITABLE(form->to));
    gboolean checking = button != form->confirm;
    if (!checking && !form->ticket)
        return;
    g_autofree char *ticket = g_steal_pointer(&form->ticket);
    gtk_widget_set_sensitive(form->confirm, FALSE);
    if (!g_path_is_absolute(archive_path)) {
        gtk_label_set_text(GTK_LABEL(form->summary), "Choose the live archive folder above.");
        gtk_widget_grab_focus(form->archive_path);
    } else if (!*from || !*to || g_path_is_absolute(from) || g_path_is_absolute(to) ||
               !strcmp(from, to)) {
        gtk_label_set_text(GTK_LABEL(form->summary), "Enter two different relative file paths.");
        gtk_widget_grab_focus(!*from || g_path_is_absolute(from) ? form->from : form->to);
    } else {
        g_autofree char *original = g_uri_escape_string(from, "/", TRUE);
        g_autofree char *destination = g_uri_escape_string(to, "/", TRUE);
        form->checking = checking;
        gtk_label_set_text(GTK_LABEL(form->summary), checking ? "Checking both paths…"
                                                              : "Applying reviewed relocation…");
        form->launch(form->owner, archive_path, original, destination, checking ? NULL : ticket);
    }
}

GtkWidget *cc_win_relocate_form(GtkWidget *parent, GtkWidget *archive_root,
                                cc_relocate_launch launch, gpointer owner)
{
    GtkWidget *panel = put(parent, gtk_expander_new("Relocate an archive file"), NULL);
    GtkWidget *box = column(NULL, 5);
    gtk_expander_set_child(GTK_EXPANDER(panel), box);
    struct move_form *form = g_new0(struct move_form, 1);
    g_object_set_data_full(G_OBJECT(panel), "move-form", form, release);
    form->archive_path = archive_root;
    form->launch = launch;
    form->owner = owner;
    move_message(box, "Move one verified nonempty file within the selected archive. Use / between "
                 "folders. The new parent must exist. No file will be overwritten.");
    form->from = input(box, "Recorded path, e.g. Photos/day.jpg", "");
    form->to = input(box, "New path, e.g. Trips/day.jpg", "");
    action(box, "Review relocation", "border", G_CALLBACK(submit_relocation), form);
    form->summary = move_message(box, "Review both paths before confirming.");
    gtk_label_set_selectable(GTK_LABEL(form->summary), TRUE);
    form->confirm = action(box, "Move file and update ledger", "primary", G_CALLBACK(submit_relocation), form);
    gtk_widget_set_sensitive(form->confirm, FALSE);
    move_message(box, "If interrupted after the file moved, reopen the old ledger and review the same "
                 "two paths to recover the new location.");
    GtkWidget *entries[] = {archive_root, form->from, form->to};
    for (size_t i = 0; i < G_N_ELEMENTS(entries); ++i)
        g_signal_connect_object(entries[i], "changed", G_CALLBACK(edited), panel, 0);
    return panel;
}

void cc_win_relocate_prefill(GtkWidget *panel, const char *recorded)
{
    if (!panel || !recorded)
        return;
    struct move_form *form = g_object_get_data(G_OBJECT(panel), "move-form");
    g_autofree char *from = g_uri_unescape_string(recorded, NULL);
    gtk_expander_set_expanded(GTK_EXPANDER(panel), TRUE);
    gtk_editable_set_text(GTK_EDITABLE(form->from), from && g_utf8_validate(from, -1, NULL) ? from : "");
    gtk_editable_set_text(GTK_EDITABLE(form->to), "");
    gtk_widget_grab_focus(form->to);
}

gboolean cc_win_relocate_result(GtkWidget *panel, const char *response, gboolean checking,
                                gboolean success)
{
    if (!panel)
        return FALSE;
    struct move_form *form = g_object_get_data(G_OBJECT(panel), "move-form");
    gboolean current = form->checking;
    form->checking = FALSE;
    g_clear_pointer(&form->ticket, g_free);
    gtk_widget_set_sensitive(form->confirm, FALSE);
    GtkLabel *summary = GTK_LABEL(form->summary);
    if (!success || !checking || !current) {
        gtk_label_set_text(summary, checking ? "Review required. Check the archive and both paths."
                                             : "Reopen the ledger and check the recorded location.");
        return FALSE;
    }
    g_auto(GStrv) lines = g_strsplit(response ? response : "", "\n", -1);
    const char *mode = NULL, *bytes = NULL, *ticket = NULL;
    for (guint i = 0; lines[i]; ++i) {
        char *line = g_strchomp(lines[i]);
        if (g_str_has_prefix(line, "action\t"))
            mode = line + 7;
        else if (g_str_has_prefix(line, "bytes\t"))
            bytes = line + 6;
        else if (g_str_has_prefix(line, "review\t"))
            ticket = line + 7;
    }
    gboolean recover = !g_strcmp0(mode, "recover");
    if ((!recover && g_strcmp0(mode, "move")) || !bytes ||
        !g_ascii_string_to_unsigned(bytes, 10, 1, G_MAXUINT64, NULL, NULL) || !ticket ||
        strlen(ticket) != 64 || strspn(ticket, "0123456789abcdef") != 64) {
        gtk_label_set_text(summary, "Incomplete relocation review. Check both paths again.");
        return FALSE;
    }
    g_autofree char *details = g_strdup_printf(
        "%s\n%s bytes\nFrom  %s\nTo  %s",
        recover ? "Verified at the new location. Update the ledger only."
                : "Verified at the recorded location. Move and update the ledger.",
        bytes, gtk_editable_get_text(GTK_EDITABLE(form->from)),
        gtk_editable_get_text(GTK_EDITABLE(form->to)));
    form->ticket = g_strdup(ticket);
    gtk_label_set_text(summary, details);
    gtk_button_set_label(GTK_BUTTON(form->confirm),
                         recover ? "Recover ledger record" : "Move file and update ledger");
    gtk_widget_set_sensitive(form->confirm, TRUE);
    return TRUE;
}
