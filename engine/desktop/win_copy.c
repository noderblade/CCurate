#include "win_copy.h"

struct copy_input {
    char *file, *publication;
    GtkWidget *folder;
};

struct copy_form {
    GtkWidget *source_rows, *instruction, *target, *bound, *review, *confirm;
    char *reader, *project, *publication, *ticket;
    GPtrArray *inputs;
    cc_copy_launch launch;
    gpointer owner;
};

static void free_input(gpointer data)
{
    struct copy_input *in = data;
    g_free(in->file);
    g_free(in->publication);
    g_free(in);
}

static void free_form(gpointer data)
{
    struct copy_form *form = data;
    g_free(form->reader);
    g_free(form->project);
    g_free(form->publication);
    g_free(form->ticket);
    g_ptr_array_unref(form->inputs);
    g_free(form);
}

static void invalidate_copy(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct copy_form *form = g_object_get_data(G_OBJECT(data), "copy-form");
    if (form) {
        gtk_widget_set_sensitive(form->confirm, FALSE);
        g_clear_pointer(&form->ticket, g_free);
        gtk_label_set_text(GTK_LABEL(form->review), "Review the current roots before copying.");
    }
}

static void copy_action(GtkWidget *button, gpointer data)
{
    struct copy_form *form = data;
    gboolean execute = button == form->confirm;
    if (execute && !form->ticket)
        return;
    const char *target = gtk_editable_get_text(GTK_EDITABLE(form->target));
    const char *bound = form->bound ? gtk_editable_get_text(GTK_EDITABLE(form->bound)) : "-";
    if (!g_path_is_absolute(target)) {
        gtk_label_set_text(GTK_LABEL(form->review), "Select an existing, absolute destination.");
        gtk_widget_grab_focus(form->target);
        return;
    }
    if (form->bound && !g_path_is_absolute(bound)) {
        gtk_label_set_text(GTK_LABEL(form->review), "Choose an unused absolute .ccp filename.");
        gtk_widget_grab_focus(form->bound);
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, form->reader);
    g_ptr_array_add(args, execute ? "execute-copy" : "review-copy");
    g_ptr_array_add(args, form->project);
    g_ptr_array_add(args, form->publication);
    g_ptr_array_add(args, (gpointer)target);
    g_ptr_array_add(args, (gpointer)bound);
    if (execute)
        g_ptr_array_add(args, form->ticket);
    for (guint i = 0; i < form->inputs->len; ++i) {
        struct copy_input *in = g_ptr_array_index(form->inputs, i);
        const char *path = gtk_editable_get_text(GTK_EDITABLE(in->folder));
        if (*path && !g_path_is_absolute(path)) {
            gtk_label_set_text(GTK_LABEL(form->review),
                               "Select an absolute folder or leave it blank for an offline source.");
            gtk_widget_grab_focus(in->folder);
            return;
        }
        g_ptr_array_add(args, "--source");
        g_ptr_array_add(args, in->file);
        g_ptr_array_add(args, in->publication);
        g_ptr_array_add(args, (gpointer)(*path ? path : "-"));
    }
    g_ptr_array_add(args, NULL);
    gtk_widget_set_sensitive(form->confirm, FALSE);
    gtk_label_set_text(GTK_LABEL(form->review),
                       execute ? "Copying and verifying files…" : "Reviewing the selected roots…");
    form->launch(form->owner, (const char *const *)args->pdata, execute);
    /* Each launch consumes the previous ticket even when the child fails. */
    g_clear_pointer(&form->ticket, g_free);
}

static GtkWidget *message_label(GtkWidget *parent, const char *text)
{
    GtkWidget *item = caption(parent, "sub", "%s", text);
    gtk_label_set_selectable(GTK_LABEL(item), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(item), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(item), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(item), PANGO_WRAP_WORD_CHAR);
    return item;
}

static GtkWidget *location_entry(GtkWidget *parent, GtkWidget *panel, const char *placeholder,
                                 GtkFileChooserAction mode)
{
    GtkWidget *line = row(parent, 5);
    GtkWidget *entry = input(line, placeholder, "");
    choose(line, entry, mode);
    g_signal_connect_object(entry, "changed", G_CALLBACK(invalidate_copy), panel, 0);
    return entry;
}

GtkWidget *cc_win_copy_form(GtkWidget *parent, const char *reader, const char *project,
                            const char *publication, gboolean unbound, cc_copy_launch launch,
                            gpointer owner)
{
    GtkWidget *panel = put(parent, gtk_expander_new(unbound ? "Copy approved plan"
                                                           : "Resume approved copy"), NULL);
    GtkWidget *box = column(NULL, 5);
    gtk_expander_set_child(GTK_EXPANDER(panel), box);
    struct copy_form *form = g_new0(struct copy_form, 1);
    g_object_set_data_full(G_OBJECT(panel), "copy-form", form, free_form);
    form->launch = launch;
    form->owner = owner;
    form->reader = g_strdup(reader);
    form->project = g_strdup(project);
    form->publication = g_strdup(publication);
    form->inputs = g_ptr_array_new_with_free_func(free_input);
    form->instruction = message_label(box, "Open each linked catalog, choose Attach open catalog "
                                           "in the draft panel, then reopen this approved project.");
    form->source_rows = column(box, 5);
    form->target = location_entry(box, panel, "Local archive target", GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    if (unbound) {
        form->bound = location_entry(box, panel, "New bound project (.ccp)",
                                     GTK_FILE_CHOOSER_ACTION_SAVE);
        message_label(box, "Keep this new project for subsequent copy rounds. The open project "
                           "remains unchanged.");
    }
    message_label(box, "Only Start copy writes files. Existing names are never overwritten. "
                       "File times require 100 ns precision. ACLs and alternate streams are excluded.");
    form->review = message_label(box, "Review the current roots before copying.");
    action(box, "Review copy", "border", G_CALLBACK(copy_action), form);
    form->confirm = action(box, "Start copy", "primary", G_CALLBACK(copy_action), form);
    gtk_widget_set_sensitive(form->confirm, FALSE);
    return panel;
}

void cc_win_copy_source(GtkWidget *panel, const char *file, const char *publication)
{
    struct copy_form *form = g_object_get_data(G_OBJECT(panel), "copy-form");
    struct copy_input *in = g_new0(struct copy_input, 1);
    in->file = g_strdup(file);
    in->publication = g_strdup(publication);
    g_ptr_array_add(form->inputs, in);
    gtk_label_set_text(GTK_LABEL(form->instruction), "Check the catalog list. Attach all linked "
                       "catalogs before reopening the project. Leave disconnected roots blank.");
    g_autofree char *display = cc_display_path(file);
    message_label(form->source_rows, display);
    in->folder = location_entry(form->source_rows, panel, "Live source root or blank for offline",
                                GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
}

void cc_win_copy_result(GtkWidget *panel, const char *response, gboolean checking, gboolean success)
{
    if (!panel)
        return;
    struct copy_form *form = g_object_get_data(G_OBJECT(panel), "copy-form");
    g_clear_pointer(&form->ticket, g_free);
    g_autoptr(GString) summary = g_string_new(NULL);
    g_auto(GStrv) lines = g_strsplit(response ? response : "", "\n", -1);
    guint waiting = 0;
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
        if (!strcmp(entry[0], "waiting_for_verified_original")) {
            if (++waiting > 8)
                continue;
            g_autofree char *path = cc_display_path(entry[1]);
            g_string_append_printf(summary, "Waiting for    %s\n", path);
            continue;
        }
        const char *title = !strcmp(entry[0], "remaining_bytes")  ? "Remaining bytes"
                            : !strcmp(entry[0], "ledger_allowance") ? "Ledger allowance"
                            : !strcmp(entry[0], "verified")         ? "Verified"
                            : !strcmp(entry[0], "placements")       ? "Placements"
                            : !strcmp(entry[0], "completed")        ? "Completed"
                            : !strcmp(entry[0], "waiting")          ? "Waiting"
                            : !strcmp(entry[0], "bound_project")    ? "Open this project to resume"
                                                                    : "Scope";
        g_autofree char *display = cc_display_path(entry[1]);
        g_string_append_printf(summary, "%s    %s\n", title, display);
    }
    if (waiting > 8)
        g_string_append_printf(summary, "And %u more waiting paths.\n", waiting - 8);
    if (!success)
        g_string_append(summary, checking ? "Copy blocked. Correct the inputs and review again."
                                         : "Copy incomplete. Keep the bound project and check the archive.");
    else if (form->ticket)
        g_string_append(summary, "Start copy to write the approved outputs to the selected target.");
    gtk_label_set_text(GTK_LABEL(form->review), summary->str);
    gtk_widget_set_sensitive(form->confirm, form->ticket != NULL);
}
