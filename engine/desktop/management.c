#include "row_window.h"
#include "confirmation.h"

/* A review owns only its two choices. Do not steal navigation keys from the
 * selectable text or activate a choice from another tab or an earlier review. */
static gboolean choice_key(GtkEventControllerKey *keys, guint key, guint code,
                           GdkModifierType modifiers, gpointer data)
{
    (void)code;
    (void)data;
    GtkWidget *scope = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    GtkRoot *window = scope ? gtk_widget_get_root(scope) : NULL;
    if (!window || (modifiers & (GDK_CONTROL_MASK | GDK_ALT_MASK)))
        return FALSE;
    GtkWidget *focus = gtk_root_get_focus(window);
    GtkWidget *cancel = g_object_get_data(G_OBJECT(keys), "cancel");
    GtkWidget *apply = g_object_get_data(G_OBJECT(keys), "apply");
    if (!focus || !gtk_widget_is_ancestor(focus, scope))
        return FALSE;
    if (key == GDK_KEY_Escape)
        focus = cancel;
    else if (focus != cancel && focus != apply)
        return FALSE;
    else if (key == GDK_KEY_Left || key == GDK_KEY_KP_Left ||
             (focus == apply && (key == GDK_KEY_ISO_Left_Tab ||
                                (key == GDK_KEY_Tab && (modifiers & GDK_SHIFT_MASK)))))
        return gtk_widget_grab_focus(cancel);
    else if (key == GDK_KEY_Right || key == GDK_KEY_KP_Right ||
             (focus == cancel && key == GDK_KEY_Tab && !(modifiers & GDK_SHIFT_MASK)))
        return gtk_widget_grab_focus(apply);
    else if ((modifiers & GDK_SHIFT_MASK) ||
             (key != GDK_KEY_space && key != GDK_KEY_Return && key != GDK_KEY_KP_Enter))
        return FALSE;
    if (gtk_widget_is_sensitive(focus))
        g_signal_emit_by_name(focus, "clicked");
    return TRUE;
}

void cc_review_choices(GtkWidget *scope, GtkWidget *cancel, GtkWidget *apply)
{
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_object_set_data(G_OBJECT(keys), "cancel", cancel);
    g_object_set_data(G_OBJECT(keys), "apply", apply);
    g_object_set_data(G_OBJECT(cancel), "review-keys", keys);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(choice_key), NULL);
    gtk_widget_add_controller(scope, keys);
    gtk_widget_set_focusable(cancel, TRUE);
    gtk_widget_set_focusable(apply, TRUE);
    gtk_widget_grab_focus(cancel);
}

static void reset_review(GtkWidget *field, gpointer data)
{
    struct page *p = data;
    (void)field;
    g_object_set_data(G_OBJECT(p->box), "management-links", NULL);
    g_object_set_data(G_OBJECT(p->box), "maintenance-action", NULL);
    g_object_set_data(G_OBJECT(p->box), "maintenance", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "maintenance-review"));
}

static void collapse_review(GtkExpander *expander, GParamSpec *spec, gpointer data)
{
    (void)spec;
    if (!gtk_expander_get_expanded(expander))
        reset_review(NULL, data);
}

static void clear_item(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    GObject *obj = G_OBJECT(p->box);
    GtkEditable *from = g_object_get_data(obj, "recorded");
    g_object_set_data(G_OBJECT(from), "raw-destination", NULL);
    gtk_editable_set_editable(from, TRUE);
    gtk_editable_set_text(from, "");
    gtk_editable_set_text(g_object_get_data(obj, "actual"), "");
    reset_review(NULL, p);
}

void cc_select_archive_item(struct page *p, const char *path, const char *candidate)
{
    GObject *obj = G_OBJECT(p->box);
    GtkExpander *manage = g_object_get_data(obj, "manage");
    if (!manage || !path || !*path || p->desk->busy || p->desk->loading)
        return;
    clear_item(NULL, p);
    gtk_expander_set_expanded(manage, TRUE);
    GtkEditable *from = g_object_get_data(obj, "recorded");
    gboolean raw = !g_utf8_validate(path, -1, NULL) || strpbrk(path, "\r\n\t");
    g_autofree char *escaped = raw ? g_uri_escape_string(path, "/", FALSE) : NULL;
    gtk_editable_set_text(from, raw ? escaped : path);
    gtk_editable_set_editable(from, !raw);
    if (raw)
        g_object_set_data_full(G_OBJECT(from), "raw-destination", g_strdup(path), g_free);
    if (candidate)
        gtk_editable_set_text(g_object_get_data(obj, "actual"), candidate);
    gtk_widget_grab_focus(g_object_get_data(obj, candidate ? "actual" : "relocate-action"));
    message(p->desk, raw ? "Escaped recorded path selected. Clear selection to type another path."
                         : "Review the selected archive item before making any change.");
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
    if (!args || d->busy || d->loading || !gtk_widget_is_sensitive(button) ||
        button != g_object_get_data(G_OBJECT(p->box), "maintenance-action") ||
        g_strcmp0(g_object_get_data(G_OBJECT(button), "snapshot"), d->snapshot) ||
        !gtk_expander_get_expanded(
            g_object_get_data(G_OBJECT(p->box), "manage"))) {
        message(d, "Review this file in Manage files before confirming.");
        return;
    }
    gtk_widget_set_sensitive(gtk_widget_get_parent(button), FALSE);
    submit(d, p, completed_edit, (const char **)args);
}

static void incomplete_links(struct page *p)
{
    reset_review(NULL, p);
    GtkWidget *review = g_object_get_data(G_OBJECT(p->box), "maintenance-review");
    caption(review, "gold", "Incomplete list of affected originals. Check the selection again.");
}

#ifdef G_OS_UNIX
/* The worker streams every affected path exactly once. Scrolling this view
 * cannot recheck the archive, change the token or perform a write. */
struct mapping_pages {
    struct page *owner;
    FILE *restore;
    guint64 count;
    GtkWidget *body;
};

static void free_pages(gpointer data)
{
    struct mapping_pages *pages = data;
    if (pages->restore)
        fclose(pages->restore);
    g_free(pages);
}

static void more_mappings(struct page *p, GtkWidget *list, guint64 first);

static gboolean show_mappings(struct mapping_pages *pages, GtkWidget *list, guint64 start)
{
    enum { batch = 50 };
    FILE *stream = pages->restore ? pages->restore
                                  : g_object_get_data(G_OBJECT(pages->owner->box), "management-links");
    guint64 end = MIN(start + batch, pages->count);
    g_autoptr(GtkWidget) rows = g_object_ref_sink(column(NULL, 4));
    if (!list) {
        g_object_set_data(G_OBJECT(rows), "mapping-data", pages);
        g_object_set_data(G_OBJECT(pages->body), "mapping-rows", rows);
    }
    if (start >= end || !cc_rows_seek(list ? list : rows, stream, start, batch, 0))
        return FALSE;
    g_autoptr(GString) text = g_string_new(NULL);
    g_autofree char *line = NULL;
    size_t size = 0;
    for (guint64 i = start; i < end; i++) {
        ssize_t n = getline(&line, &size, stream);
        if (n <= 0 || line[n - 1] != '\n')
            return FALSE;
        line[n - 1] = 0;
        g_auto(GStrv) entry = fields(line, pages->restore ? 12 : 4);
        gboolean omitted = pages->restore && entry && !strcmp(entry[0], "restore-omitted");
        if (!entry || (!omitted && strcmp(entry[0], pages->restore ? "restore-path" : "link")))
            return FALSE;
        g_autofree char *path = cc_display_path(entry[2]);
        g_autofree char *target = cc_display_path(entry[3]);
        g_string_truncate(text, 0);
        if (pages->restore) {
            gint64 ns = g_ascii_strtoll(entry[8], NULL, 10);
            gint64 seconds = ns / 1000000000 - (ns % 1000000000 < 0);
            g_autoptr(GDateTime) time = g_date_time_new_from_unix_local(seconds);
            g_autofree char *date = g_date_time_format(time, "%Y-%m-%d %H:%M:%S %z");
            g_string_append_printf(text,
                "%s    %s → %s    /    %s bytes\n"
                "    Mode %s    UID %s    GID %s    Modified %s (%s ns)\n"
                "    Archive %s    Destination %s    Metadata %s\n",
                omitted ? "Omitted (rejected)" : entry[1], target, path, entry[4], entry[5], entry[6], entry[7], date, entry[8],
                entry[9], entry[10], entry[11]);
        } else {
            g_string_append_printf(text, "%s    %s → %s\n", entry[1], path, target);
        }
        GtkWidget *value = caption(rows, "mono", "%s", text->str);
        gtk_label_set_selectable(GTK_LABEL(value), TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(value), PANGO_ELLIPSIZE_NONE);
        gtk_label_set_wrap(GTK_LABEL(value), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(value), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_max_width_chars(GTK_LABEL(value), 65);
    }
    if (ferror(stream) ||
        !cc_rows_record(pages->owner, pages->body, list, rows, stream, start,
                        end - start, end < pages->count, more_mappings))
        return FALSE;
    g_object_set_data(G_OBJECT(pages->body), "mapping-end",
                      GINT_TO_POINTER(end == pages->count));
    return TRUE;
}

static void more_mappings(struct page *p, GtkWidget *list, guint64 first)
{
    (void)p;
    struct mapping_pages *pages = g_object_get_data(G_OBJECT(list), "mapping-data");
    if (show_mappings(pages, list, first))
        return;
    if (pages->restore) {
        GObject *obj = G_OBJECT(pages->owner->box);
        GtkWidget *report = g_object_get_data(obj, "report");
        g_object_set_data(obj, "checked-target", NULL);
        clear_box(report);
        caption(report, "gold", "Cannot read the restore preview. Check the destination again.");
    } else {
        incomplete_links(pages->owner);
    }
}

static gboolean mapping_pages_new(struct page *p, GtkWidget *panel, GtkWidget *body,
                                  guint64 count, FILE *restore)
{
    struct mapping_pages *pages = g_new0(struct mapping_pages, 1);
    g_object_set_data_full(G_OBJECT(panel), "mapping-pages", pages, free_pages);
    pages->owner = p;
    pages->restore = restore;
    pages->count = count;
    pages->body = body;
    caption(body, "small", "%s    /    %" G_GUINT64_FORMAT,
            restore ? "RESTORE PATHS    /    ARCHIVE → ORIGINAL"
                    : "AFFECTED ORIGINALS    /    SOURCE AND ARCHIVE PATH", count);
    return show_mappings(pages, NULL, 0);
}

static gboolean mapping_list(struct page *p, GtkWidget *panel, GtkWidget *body, char **lines)
{
    const char *total = lines[1];
    if (total && (g_str_has_prefix(total, "recovery\t") ||
                  g_str_has_prefix(total, "relocation\t")))
        total = lines[2];
    guint64 count;
    if (!total || !g_str_has_prefix(total, "links\t") ||
        !g_ascii_string_to_unsigned(total + 6, 10, 0, G_MAXUINT64, &count, NULL))
        return FALSE;
    if (!count) {
        g_object_set_data(G_OBJECT(p->box), "management-links", NULL);
        char **args = g_object_get_data(G_OBJECT(p->box), "maintenance");
        /* An archive-created folder has no source aliases. Require the
         * explicit zero count from the review, never a missing stream. */
        if (args && (!strcmp(args[4], "relocate") || !strcmp(args[4], "finish-move"))) {
            caption(body, "sub", "No original source names are attached to this folder.");
            return TRUE;
        }
        return !strcmp(lines[1], "recovery\tuntracked");
    }
    return mapping_pages_new(p, panel, body, count, NULL);
}

gboolean cc_restore_mappings(struct page *p, GtkWidget *box, guint64 count)
{
    FILE *stream = g_object_steal_data(G_OBJECT(p->box), "restore-paths");
    if (!stream)
        return FALSE;
    GtkWidget *expander = put(box, gtk_expander_new("Review restore paths and metadata"), NULL);
    GtkWidget *panel = column(NULL, 6);
    gtk_expander_set_child(GTK_EXPANDER(expander), panel);
    GtkWidget *frame = put(panel, cc_file_scroll(cc_scrolled_window_new()), NULL);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(frame), 120);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(frame), 230);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(frame), TRUE);
    GtkWidget *body = column(NULL, 6);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(frame), body);
    return mapping_pages_new(p, panel, body, count, stream);
}
#endif

static void reviewed(struct desk *d, struct page *p, char **lines, const char *error)
{
    GObject *obj = G_OBJECT(p->box);
    char **pending_args = g_object_get_data(obj, "maintenance");
    if (!pending_args || !gtk_expander_get_expanded(g_object_get_data(obj, "manage"))) {
        g_object_set_data(obj, "management-links", NULL);
        return;
    }
    GtkWidget *review = g_object_get_data(obj, "maintenance-review");
    clear_box(review);
    g_auto(GStrv) result = !error && lines[0] ? fields(lines[0], 4) : NULL;
    if (!result || strcmp(result[0], "review") || strlen(result[1]) != 64) {
        reset_review(NULL, p);
        caption(review, "gold", "%s", error ? error : "Review expired. Check the file again.");
        return;
    }
    gboolean folder = !strcmp(pending_args[1], "archive-folder");
    gboolean removal = !folder && !strcmp(pending_args[4], "remove");
    gboolean recovery = !folder && !strcmp(pending_args[4], "recover");
    gboolean move = !folder && !strcmp(pending_args[4], "relocate");
    gboolean interrupted = !folder && !strcmp(pending_args[4], "finish-move");
    g_auto(GStrv) receipt = interrupted && lines[1] ? fields(lines[1], 4) : NULL;
    if (interrupted && (!receipt || strcmp(receipt[0], "relocation") ||
                        (strcmp(receipt[1], "cancel") && strcmp(receipt[1], "mapping") &&
                         strcmp(receipt[1], "cleanup")))) {
        incomplete_links(p);
        return;
    }
    gsize n = g_strv_length(pending_args);
    char **args = g_renew(char *, g_object_steal_data(obj, "maintenance"), n + 2);
    args[n] = g_strdup(result[1]);
    args[n + 1] = NULL;
    g_object_set_data_full(obj, "maintenance", args, (GDestroyNotify)g_strfreev);
    GtkWidget *panel = column(review, 8);
    GtkWidget *frame = put(panel, cc_file_scroll(cc_scrolled_window_new()), NULL);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(frame), 92);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(frame), 240);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(frame), TRUE);
    GtkWidget *body = column(NULL, 6);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(frame), body);
    g_autofree char *from = cc_display_path(interrupted ? receipt[2] : folder ? args[4] : args[5]);
    caption(body, "strong", "%s    /    %s", args[3], result[3]);
    const char *confirm;
    if (folder) {
        caption(body, "gold", "Create or finish this physical archive folder?    %s", from);
        confirm = "Create physical folder";
    } else if (interrupted) {
        g_autofree char *to = cc_display_path(receipt[3]);
        caption(body, "strong", "%s mappings    %s → %s", result[2], from, to);
        if (!strcmp(receipt[1], "mapping")) {
            caption(body, "gold", "The item moved. Update the archive mappings at the new path?");
            confirm = "Finish mapping update";
        } else if (!strcmp(receipt[1], "cancel")) {
            caption(body, "gold", "The item stayed at its original path. Clear the unfinished move?");
            confirm = "Keep original path";
        } else {
            caption(body, "gold", "The move was recorded. Clear the remaining recovery markers?");
            confirm = "Finish cleanup";
        }
        caption(body, "sub", "No files will be moved or overwritten during recovery.");
    } else if (removal) {
        caption(body, "gold", "Permanently remove this physical file?    %s", from);
        caption(body, "sub", "A live original matched. Both copies will be checked again.");
        confirm = "Remove physical copy";
    } else if (recovery) {
        caption(body, "strong", "Recover the staged file at its original path?    %s", from);
        caption(body, "sub", "Existing files are never replaced. Recovery does not resume removal.");
        if (lines[1] && !strcmp(lines[1], "recovery\tuntracked"))
            caption(body, "gold", "The mapping was retired. The recovered file will be untracked.");
        confirm = "Recover staged file";
    } else {
        g_autofree char *to = cc_display_path(args[6]);
        caption(body, "strong", "%s mappings    %s → %s", result[2], from, to);
        if (move) {
            caption(body, "gold", "Move the physical item and update its recorded paths?");
            confirm = "Move physical item";
        } else {
            caption(body, "sub", "Only the recorded path changes. The transfer history stays intact.");
            confirm = "Update mappings";
        }
    }
#ifdef G_OS_UNIX
    if (!folder && !mapping_list(p, panel, body, lines)) {
#else
    if (!folder) {
#endif
        incomplete_links(p);
        return;
    }
    for (GtkWidget *child = gtk_widget_get_first_child(body); child;
         child = gtk_widget_get_next_sibling(child)) {
        if (!GTK_IS_LABEL(child))
            continue;
        gtk_label_set_selectable(GTK_LABEL(child), TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(child), PANGO_ELLIPSIZE_NONE);
        gtk_label_set_wrap(GTK_LABEL(child), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(child), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_max_width_chars(GTK_LABEL(child), 65);
    }
    caption(panel, "sub", "Left and Right choose    ·    Space or Enter activates    ·    Esc cancels");
    GtkWidget *buttons = row(panel, 8);
    GtkWidget *cancel = action(buttons, "Cancel", "primary", G_CALLBACK(reset_review), p);
    GtkWidget *apply = action(buttons, confirm, "border", G_CALLBACK(apply_change), p);
    g_object_set_data_full(G_OBJECT(apply), "snapshot", g_strdup(d->snapshot), g_free);
    g_object_set_data(obj, "maintenance-action", apply);
    cc_review_choices(panel, cancel, apply);
}

static void request_edit(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GObject *obj = G_OBJECT(p->box);
    const char *root_path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    GtkEditable *recorded = g_object_get_data(obj, "recorded");
    const char *raw = g_object_get_data(G_OBJECT(recorded), "raw-destination");
    const char *from = raw ? raw : gtk_editable_get_text(recorded);
    const char *to = gtk_editable_get_text(g_object_get_data(obj, "actual"));
    const char *op = g_object_get_data(G_OBJECT(button), "verb");
    gboolean folder = !strcmp(op, "archive-folder");
    gboolean relocate = !strcmp(op, "review-relocate");
    gboolean interrupted = !strcmp(op, "review-interrupted-move");
    gboolean moving = relocate || !strcmp(op, "review-move");
    if (d->busy || d->loading) {
        message(d, "Wait for the current archive operation.");
        return;
    }
    reset_review(NULL, p);
    GtkWidget *review = g_object_get_data(obj, "maintenance-review");
    if (!g_path_is_absolute(root_path) || (!folder && !interrupted && !*from) ||
        ((folder || moving) && !*to)) {
        caption(review, "gold", "Choose the archive root and enter the required relative paths.");
        return;
    }
    const char *effect = interrupted ? "finish-move" : relocate ? "relocate" : moving ? "accept-move" :
                         !strcmp(op, "review-recover") ? "recover" : "remove";
    const char *pending_args[] = {d->cli, folder ? "archive-folder" : "archive-manage", d->project,
                                  root_path, folder ? to : effect, folder || interrupted ? NULL : from,
                                  moving ? to : NULL, NULL};
    g_object_set_data_full(obj, "maintenance", g_strdupv((char **)pending_args),
                           (GDestroyNotify)g_strfreev);
    caption(review, "sub", "Checking recorded paths and live content…");
    if (folder) {
        request(d, p, reviewed, "archive-folder", d->project, root_path, to, NULL);
    } else if (interrupted) {
        request(d, p, reviewed, "archive-manage", d->project, root_path, op, "--links", NULL);
    } else {
        request(d, p, reviewed, "archive-manage", d->project, root_path, op, from,
                moving ? to : "--links", moving ? "--links" : NULL, NULL);
    }
}

void cc_archive_management(GtkWidget *parent, struct page *p)
{
    GObject *obj = G_OBJECT(p->box);
    g_object_set_data(obj, "management-links", NULL);
    g_object_set_data(obj, "maintenance", NULL);
    GtkWidget *expand = put(parent, gtk_expander_new("Manage files    /    Physical archive"), NULL);
    g_object_set_data(obj, "manage", expand);
    GtkWidget *form = column(NULL, 6);
    gtk_expander_set_child(GTK_EXPANDER(expand), form);
    GtkWidget *tips = row(form, 12);
    cc_shortcut_hint(p->desk, caption(tips, "sub", "%s", ""), "Find moved files", "Ctrl+E", CC_HINT_PREFIX);
    cc_shortcut_hint(p->desk, caption(tips, "sub", "%s", ""), "Audit recorded outputs", "Ctrl+A", CC_HINT_PREFIX);
    GtkWidget *selection = row(form, 6);
    GtkWidget *from = input(selection, "Recorded relative path", "");
    action(selection, "Clear selection", "link", G_CALLBACK(clear_item), p);
    GtkWidget *to = input(form, "New relative path or current path after a move", "");
    g_object_set_data(obj, "recorded", from);
    g_object_set_data(obj, "actual", to);
    GtkWidget *relocate = action(form, "Review physical move", "border",
                                 G_CALLBACK(request_edit), p);
    cc_shortcut_hint(p->desk, relocate, "Review physical move", "F6", CC_HINT_SUFFIX);
    g_object_set_data(G_OBJECT(relocate), "verb", "review-relocate");
    g_object_set_data(obj, "relocate-action", relocate);
    GtkWidget *folder = action(form, "Review new folder", "border",
                               G_CALLBACK(request_edit), p);
    cc_shortcut_hint(p->desk, folder, "Review new folder", "F7", CC_HINT_SUFFIX);
    g_object_set_data(G_OBJECT(folder), "verb", "archive-folder");
    g_object_set_data(obj, "folder-action", folder);
    GtkWidget *move = action(form, "Check moved file or folder", "border",
                             G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(move), "verb", "review-move");
    GtkWidget *remove_btn = action(form, "Review removal", "border",
                                   G_CALLBACK(request_edit), p);
    cc_shortcut_hint(p->desk, remove_btn, "Review removal", "Ctrl+Delete", CC_HINT_SUFFIX);
    g_object_set_data(G_OBJECT(remove_btn), "verb", "review-remove");
    g_object_set_data(obj, "remove-action", remove_btn);
    GtkWidget *recover = action(form, "Review staged recovery without overwrite", "border",
                                G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(recover), "verb", "review-recover");
    GtkWidget *interrupted = action(form, "Review interrupted move", "border",
                                    G_CALLBACK(request_edit), p);
    g_object_set_data(G_OBJECT(interrupted), "verb", "review-interrupted-move");
    gtk_widget_set_tooltip_text(interrupted, "Read the recovery markers for an empty file or "
                                             "folder. No paths need to be entered.");
    g_object_set_data(obj, "maintenance-review", column(form, 6));
    g_signal_connect(from, "changed", G_CALLBACK(reset_review), p);
    g_signal_connect(to, "changed", G_CALLBACK(reset_review), p);
    g_signal_connect(p->entry, "changed", G_CALLBACK(clear_item), p);
    g_signal_connect(expand, "notify::expanded", G_CALLBACK(collapse_review), p);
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
            GtkWidget *manage = g_object_get_data(obj, "manage");
            GtkRoot *window = gtk_widget_get_root(manage);
            GtkWidget *focus = window ? gtk_root_get_focus(window) : NULL;
            if (!focus || !gtk_widget_is_ancestor(focus, manage) ||
                g_object_get_data(obj, "maintenance"))
                return FALSE;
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
