#include "appearance_io.h"
#include "ccurate/base.h"
#include "shortcuts.h"
#include "ui.h"
#include <math.h>

/* A portable file is a complete appearance snapshot. A project layout also
 * has a [ui] section but must never become an appearance import. */
static const char *validate(GKeyFile *key)
{
    static const struct {
        const char *name;
        int min, max;
    } ranges[] = {{"palette", 0, CC_PRESET_COUNT - 1},
                  {"accent", 0, 4},
                  {"font", 0, 4},
                  {"font-style", 0, 2},
                  {"font-weight", 0, 1000},
                  {"grip", 8, 20},
                  {"ui-size", 9, 28},
                  {"tree-size", 9, 28},
                  {"file-size", 9, 28},
                  {"icon-scale", 50, 250}};
    static const char *const flags[] = {"compact",         "high-edges", "stripes",
                                        "custom-enabled",  "file-icons", "toolbar-labels",
                                        "integrated-title"};
    static const struct {
        const char *width, *always;
    } scrollbars[] = {{"file-scroll-width", "file-scroll-always"},
                      {"ui-scroll-width", "ui-scroll-always"}};
    static const char *const others[] = {"scale", "custom-colors", "shortcuts", "toolbar"};
    gsize sections = 0, count = 0;
    g_auto(GStrv) sections_list = g_key_file_get_groups(key, &sections);
    g_auto(GStrv) keys = g_key_file_get_keys(key, "ui", &count, NULL);
    gboolean family = g_key_file_has_key(key, "ui", "font-name", NULL);
    /* Older appearance exports have no sampling preference. */
    gboolean interval = g_key_file_has_key(key, "ui", "scan-progress-ms", NULL);
    /* Accept an older export without scrollbar preferences, but never
     * silently apply a partial or malformed set to the current preview. */
    gsize supplied = 0;
    for (guint i = 0; i < G_N_ELEMENTS(scrollbars); ++i) {
        supplied += g_key_file_has_key(key, "ui", scrollbars[i].width, NULL);
        supplied += g_key_file_has_key(key, "ui", scrollbars[i].always, NULL);
    }
    if (supplied && supplied != 2 * G_N_ELEMENTS(scrollbars))
        return "Include widths and visibility for both sets of scrollbars.";
    gsize expected = G_N_ELEMENTS(ranges) + G_N_ELEMENTS(flags) + G_N_ELEMENTS(others) +
                     family + interval + supplied;
    if (sections != 1 || strcmp(sections_list[0], "ui") || count != expected)
        return "Choose a complete CCurate appearance file with only the [ui] section.";
    for (guint i = 0; supplied && i < G_N_ELEMENTS(scrollbars); ++i) {
        g_autofree char *value = g_key_file_get_value(key, "ui", scrollbars[i].width, NULL);
        gint64 width;
        if (!value || !g_ascii_string_to_signed(value, 10, CC_SCROLL_MIN_WIDTH,
                                                CC_SCROLL_MAX_WIDTH, &width, NULL))
            return "Scrollbar widths must be between 8 and 36 pixels.";
        g_autoptr(GError) error = NULL;
        g_key_file_get_boolean(key, "ui", scrollbars[i].always, &error);
        if (error)
            return "Scrollbar visibility must be true or false.";
    }
    for (guint i = 0; i < G_N_ELEMENTS(others); ++i)
        if (!g_key_file_has_key(key, "ui", others[i], NULL))
            return "This file is missing required appearance settings.";
    for (guint i = 0; i < G_N_ELEMENTS(flags); ++i) {
        g_autoptr(GError) error = NULL;
        g_key_file_get_boolean(key, "ui", flags[i], &error);
        if (error)
            return "A switch setting is missing or invalid. Use true or false.";
    }
    for (guint i = 0; i < G_N_ELEMENTS(ranges); ++i) {
        g_autofree char *value = g_key_file_get_value(key, "ui", ranges[i].name, NULL);
        gint64 number;
        if (!value ||
            !g_ascii_string_to_signed(value, 10, ranges[i].min, ranges[i].max, &number, NULL))
            return "A size, font, theme or accent setting is missing or outside its allowed range.";
        if (!strcmp(ranges[i].name, "font-weight") && number && number < 100)
            return "Use a font weight of zero or a value from 100 to 1000.";
    }
    if (interval) {
        g_autofree char *value = g_key_file_get_value(key, "ui", "scan-progress-ms", NULL);
        gint64 ms;
        if (!value || !g_ascii_string_to_signed(value, 10, CC_SCAN_MIN_MS, CC_SCAN_MAX_MS, &ms, NULL))
            return "Scan updates must be between 100 and 5000 milliseconds.";
    }
    double scale = g_key_file_get_double(key, "ui", "scale", NULL);
    if (!isfinite(scale) || scale < 50 || scale > 400)
        return "Text scale must be between 50 and 400 percent.";
    if (!cc_palette_load(NULL, key))
        return "Custom colors are incomplete, malformed or too low in contrast.";
    if (!cc_toolbar_load(NULL, key))
        return "The toolbar contains an unknown or duplicate action.";
    if (!cc_shortcuts_load(NULL, key))
        return "A keyboard shortcut is invalid or conflicts with another action.";
    return NULL;
}

enum { max_bytes = 64 * 1024 };

static GKeyFile *read_settings(GFile *file, GCancellable *cancel, GError **error)
{
    g_autoptr(GFileInfo) info =
        g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE,
                          G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, error);
    if (!info)
        return NULL;
    if (g_file_info_get_file_type(info) != G_FILE_TYPE_REGULAR ||
        g_file_info_get_size(info) > max_bytes) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "Choose a regular appearance file of at most 64 KiB.");
        return NULL;
    }
    g_autoptr(GFileInputStream) stream = g_file_read(file, cancel, error);
    if (!stream)
        return NULL;
    g_autofree char *bytes = g_malloc(max_bytes + 1);
    gsize count;
    if (!g_input_stream_read_all(G_INPUT_STREAM(stream), bytes, max_bytes + 1, &count, cancel,
                                 error))
        return NULL;
    g_autoptr(GKeyFile) key = g_key_file_new();
    if (!count || count > max_bytes || !g_utf8_validate(bytes, count, NULL) ||
        !g_key_file_load_from_data(key, bytes, count, G_KEY_FILE_NONE, NULL)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "Choose a UTF-8 appearance file exported by CCurate.");
        return NULL;
    }
    return g_steal_pointer(&key);
}

static gboolean write_settings(GFile *file, const char *contents, GCancellable *cancel,
                               GError **error)
{
    g_autoptr(GFileOutputStream) stream = g_file_create(file, G_FILE_CREATE_PRIVATE, cancel, error);
    if (!stream)
        return FALSE;
    GOutputStream *out = G_OUTPUT_STREAM(stream);
    gboolean written =
        g_output_stream_write_all(out, contents, strlen(contents), NULL, cancel, error);
    if (!g_output_stream_close(out, NULL, written ? error : NULL) || !written) {
        g_file_delete(file, NULL, NULL);
        return FALSE;
    }
    return TRUE;
}

static void transfer_file(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    GFile *file = G_FILE(source);
    g_autoptr(GError) error = NULL;
    if (data) {
        if (write_settings(file, data, cancel, &error))
            g_task_return_boolean(task, TRUE);
        else
            g_task_return_error(task, g_steal_pointer(&error));
    } else {
        GKeyFile *key = read_settings(file, cancel, &error);
        if (key)
            g_task_return_pointer(task, key, (GDestroyNotify)g_key_file_unref);
        else
            g_task_return_error(task, g_steal_pointer(&error));
    }
}

static void file_status(GObject *form, const char *text, gboolean error)
{
    GtkWidget *detail_text = g_object_get_data(form, "file-status");
    gtk_label_set_text(GTK_LABEL(detail_text), text);
    if (error)
        gtk_widget_add_css_class(detail_text, "gold");
    else
        gtk_widget_remove_css_class(detail_text, "gold");
}

static void busy(GObject *form, gboolean active)
{
    struct page *p = g_object_get_data(form, "page");
    gtk_widget_set_sensitive(p->content, !active);
    gtk_widget_set_sensitive(g_object_get_data(form, "apply"), !active && cc_palette_valid(form));
    gtk_widget_set_sensitive(g_object_get_data(form, "reset"), !active);
}

static void finished(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    GWeakRef *ref = data;
    g_autoptr(GObject) form = g_weak_ref_get(ref);
    g_weak_ref_clear(ref);
    g_free(ref);
    GTask *task = G_TASK(result);
    if (!form || !gtk_widget_get_root(GTK_WIDGET(form)) ||
        g_object_get_data(form, "transfer") != g_task_get_cancellable(task))
        return;
    g_autoptr(GError) error = NULL;
    if (g_task_get_task_data(task)) {
        if (g_task_propagate_boolean(task, &error))
            file_status(form, "Preview exported. Use Apply to keep the settings here.", FALSE);
    } else {
        g_autoptr(GKeyFile) key = g_task_propagate_pointer(task, &error);
        if (key) {
            const char *issue = validate(key);
            if (!issue && !cc_appearance_preview(form, key))
                issue = "The font family name is invalid.";
            file_status(form,
                        issue ? issue : "Preview loaded. Apply to keep it or Cancel to revert.",
                        issue != NULL);
        }
    }
    if (error)
        file_status(form,
                    g_error_matches(error, G_IO_ERROR, G_IO_ERROR_EXISTS)
                        ? "This file already exists. Choose a new name to export."
                        : error->message,
                    TRUE);
    g_object_set_data(form, "transfer", NULL);
    busy(form, FALSE);
    if (gtk_widget_get_mapped(GTK_WIDGET(form)) &&
        !gtk_root_get_focus(gtk_widget_get_root(GTK_WIDGET(form))))
        gtk_widget_grab_focus(
            g_object_get_data(form, g_task_get_task_data(task) ? "export" : "import"));
}

static void cancel_transfer(gpointer data)
{
    g_cancellable_cancel(data);
    g_object_unref(data);
}

static void start(GtkWidget *button, gpointer data)
{
    GObject *form = data;
    gboolean save = button == g_object_get_data(form, "export");
    if (g_object_get_data(form, "transfer") || (save && !cc_palette_valid(form)))
        return;
    GtkEditable *entry = g_object_get_data(form, save ? "export-path" : "import-path");
    const char *path = gtk_editable_get_text(entry);
    if (!g_path_is_absolute(path)) {
        file_status(form, "Browse for a file or enter an absolute path.", TRUE);
        gtk_widget_grab_focus(GTK_WIDGET(entry));
        return;
    }
    g_autoptr(GFile) file = g_file_new_for_path(path);
    GCancellable *cancel = g_cancellable_new();
    g_object_set_data_full(form, "transfer", cancel, cancel_transfer);
    GWeakRef *ref = g_new0(GWeakRef, 1);
    g_weak_ref_init(ref, form);
    g_autoptr(GTask) task = g_task_new(file, cancel, finished, ref);
    if (save) {
        g_autoptr(GKeyFile) key = cc_appearance_snapshot(form);
        g_task_set_task_data(task, g_key_file_to_data(key, NULL, NULL), g_free);
    }
    file_status(form, save ? "Exporting…" : "Loading…", FALSE);
    /* Disabling a focused GtkText without a focus-out leaves the input
     * method active. Move focus out before suspending the preview. */
    GtkRoot *focus_root = gtk_widget_get_root(GTK_WIDGET(form));
    GtkWidget *focus = focus_root ? gtk_root_get_focus(focus_root) : NULL;
    if (focus && gtk_widget_is_ancestor(focus, GTK_WIDGET(form)))
        gtk_root_set_focus(focus_root, NULL);
    busy(form, TRUE);
    cc_background(task, transfer_file);
}

void cc_appearance_files(GtkWidget *box, GObject *form)
{
    caption(box, "strong", "Import settings");
    GtkWidget *line = row(box, 8);
    GtkWidget *entry = input(line, "Path to an appearance .ini file", "");
    g_object_set_data(form, "import-path", entry);
    choose(line, entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    GtkWidget *load = action(line, "Preview", "border", G_CALLBACK(start), form);
    cc_button_icon(load, "document-open-symbolic");
    g_object_set_data(form, "import", load);

    caption(box, "strong", "Export current preview");
    line = row(box, 8);
    entry = input(line, "New .ini file path", "");
    g_object_set_data(form, "export-path", entry);
    choose(line, entry, GTK_FILE_CHOOSER_ACTION_SAVE);
    GtkWidget *save = action(line, "Export", "border", G_CALLBACK(start), form);
    cc_button_icon(save, "document-save-as-symbolic");
    g_object_set_data(form, "export", save);
    GtkWidget *detail_text =
        caption(box, "sub",
                "Includes pending changes, toolbar and shortcuts. Existing files are preserved.");
    gtk_label_set_ellipsize(GTK_LABEL(detail_text), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(detail_text), TRUE);
    GtkWidget *status = caption(box, NULL, "%s", "");
    gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(status), TRUE);
    g_object_set_data(form, "file-status", status);
}
