#include <glib/gstdio.h>
#include "scrollbars.h"

/* Exercise the native editor and its async file controls through public signals.
 * Every case starts in an isolated folder and leaves the project unchanged. */
static void settings_file(GObject *form, const char *path, gboolean save, gboolean success)
{
    GtkEditable *entry = g_object_get_data(form, save ? "export-path" : "import-path");
    gtk_editable_set_text(entry, path);
    g_signal_emit_by_name(g_object_get_data(form, save ? "export" : "import"), "clicked");
    while (g_object_get_data(form, "transfer"))
        pump("appearance file");
    GtkWidget *status = g_object_get_data(form, "file-status");
    if (gtk_widget_has_css_class(status, "gold") == success)
        g_error("Unexpected appearance file result   %s", gtk_label_get_text(GTK_LABEL(status)));
}

static void check_custom_appearance(struct desk *d)
{
    g_autoptr(GKeyFile) original = capture_layout(d, TRUE);
    g_autoptr(GKeyFile) defaults = g_key_file_new();
    restore_appearance(d, defaults);
    check_scrollbar_appearance(d);
    g_autofree char *folder = g_dir_make_tmp("ccurate-settings-XXXXXX", NULL);
    g_assert_nonnull(folder);
    g_autofree char *path = g_build_filename(folder, "appearance.ini", NULL);
    g_autofree char *edited = g_build_filename(folder, "other.ini", NULL);

    cc_open_appearance(d, "color-bg");
    GObject *form = G_OBJECT(current(d, d->active)->box);
    GtkNotebook *book = g_object_get_data(form, "preferences");
    GtkWidget *editor = gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book));
    g_assert_true(gtk_widget_is_ancestor(g_object_get_data(form, "colors-page"), editor));
    GtkEditable *bg = g_object_get_data(form, "color-bg");
    GtkEditable *text = g_object_get_data(form, "color-fg");
    GtkWidget *apply = g_object_get_data(form, "apply");
    GtkWidget *swatch = gtk_widget_get_prev_sibling(GTK_WIDGET(bg));
    GdkRGBA color;
    g_assert_true(gdk_rgba_parse(&color, "#121212"));
    g_object_set(swatch, "rgba", &color, NULL);
    g_assert_cmpstr(gtk_editable_get_text(bg), ==, "#121212");
    gtk_editable_set_text(bg, "#151515");
    g_assert_true(d->custom_palette.enabled);
    g_assert_cmpstr(d->custom_palette.colors[0], ==, "#151515");
    gtk_editable_set_text(text, "#151515");
    g_assert_false(gtk_widget_is_sensitive(apply));
    g_assert_true(gtk_widget_get_visible(g_object_get_data(form, "color-warning")));
    g_assert_false(gtk_widget_is_sensitive(g_object_get_data(form, "export")));
    g_assert_nonnull(
        strstr(gtk_label_get_text(g_object_get_data(form, "color-status")), "contrast"));
    g_signal_emit_by_name(apply, "clicked");
    g_assert_true(form == G_OBJECT(current(d, d->active)->box));
    gtk_editable_set_text(bg, "#000000; color: red");
    g_assert_cmpstr(d->custom_palette.colors[0], ==, "#151515");
    gtk_check_button_set_active(g_object_get_data(form, "custom-enabled"), FALSE);
    g_assert_cmpstr(gtk_editable_get_text(bg), ==, "#151515");
    g_assert_true(gtk_widget_is_sensitive(apply));
    g_signal_emit_by_name(g_object_get_data(form, "reset-colors"), "clicked");
    g_assert_true(gtk_widget_is_sensitive(apply));
    g_assert_false(d->custom_palette.enabled);
    gtk_editable_set_text(bg, "#171717");
    gtk_check_button_set_active(g_object_get_data(form, "custom-enabled"), FALSE);
    gtk_spin_button_set_value(g_object_get_data(form, "icon-scale"), 175);
    gtk_spin_button_set_value(g_object_get_data(form, "scan-progress-ms"), 650);
    gtk_spin_button_set_value(g_object_get_data(form, "file-scroll-width"), 8);
    gtk_spin_button_set_value(g_object_get_data(form, "ui-scroll-width"), 36);
    gtk_check_button_set_active(g_object_get_data(form, "ui-scroll-always"), TRUE);
    gtk_spin_button_set_value(g_object_get_data(form, "file-size"), 17);
    gtk_check_button_set_active(g_object_get_data(form, "toolbar-labels"), FALSE);
    cc_open_appearance(d, "export-path");
    settings_file(form, "relative.ini", TRUE, FALSE);
    settings_file(form, path, TRUE, TRUE);
    gtk_spin_button_set_value(g_object_get_data(form, "icon-scale"), 130);
    settings_file(form, path, TRUE, FALSE);
    g_autoptr(GKeyFile) exported = g_key_file_new();
    g_assert_true(g_key_file_load_from_file(exported, path, G_KEY_FILE_NONE, NULL));
    g_assert_cmpint(g_key_file_get_integer(exported, "ui", "icon-scale", NULL), ==, 175);
    g_assert_cmpint(g_key_file_get_integer(exported, "ui", "scan-progress-ms", NULL), ==, 650);
    g_assert_cmpint(g_key_file_get_integer(exported, "ui", "file-scroll-width", NULL), ==, 8);
    g_assert_cmpint(g_key_file_get_integer(exported, "ui", "ui-scroll-width", NULL), ==, 36);
    g_assert_false(g_key_file_get_boolean(exported, "ui", "file-scroll-always", NULL));
    g_assert_true(g_key_file_get_boolean(exported, "ui", "ui-scroll-always", NULL));
    g_assert_false(g_key_file_get_boolean(exported, "ui", "custom-enabled", NULL));
    g_assert_false(g_key_file_has_group(exported, "group0"));
    g_autoptr(GKeyFile) layout = capture_layout(d, TRUE);
    g_assert_cmpint(g_key_file_get_integer(layout, "ui", "icon-scale", NULL), ==, 100);
    g_assert_true(cc_appearance_escape(d));
    g_assert_cmpuint(d->icon_scale, ==, 100);

    cc_open_appearance(d, "import-path");
    form = G_OBJECT(current(d, d->active)->box);
    settings_file(form, path, FALSE, TRUE);
    g_assert_cmpuint(d->icon_scale, ==, 175);
    g_assert_cmpuint(d->file_size, ==, 17);
    g_assert_cmpuint(d->scan_progress_ms, ==, 650);
    check_scrollbar_values(d, 8, 36, FALSE, TRUE);
    g_autoptr(GKeyFile) legacy = g_key_file_new();
    g_assert_true(g_key_file_load_from_file(legacy, path, G_KEY_FILE_NONE, NULL));
    g_key_file_remove_key(legacy, "ui", "file-scroll-width", NULL);
    g_assert_true(g_key_file_save_to_file(legacy, edited, NULL));
    settings_file(form, edited, FALSE, FALSE);
    check_scrollbar_values(d, 8, 36, FALSE, TRUE);
    g_key_file_remove_key(legacy, "ui", "ui-scroll-width", NULL);
    g_key_file_remove_key(legacy, "ui", "file-scroll-always", NULL);
    g_key_file_remove_key(legacy, "ui", "ui-scroll-always", NULL);
    g_assert_true(g_key_file_save_to_file(legacy, edited, NULL));
    settings_file(form, edited, FALSE, TRUE);
    check_scrollbar_values(d, 16, 12, FALSE, FALSE);
    settings_file(form, path, FALSE, TRUE);
    check_scrollbar_values(d, 8, 36, FALSE, TRUE);
    g_assert_false(d->toolbar.labels);
    g_assert_false(d->custom_palette.enabled);
    gtk_check_button_set_active(g_object_get_data(form, "custom-enabled"), TRUE);
    g_assert_cmpstr(d->custom_palette.colors[0], ==, "#171717");
    g_assert_true(g_key_file_save_to_file(layout, edited, NULL));
    settings_file(form, edited, FALSE, FALSE);
    g_autofree char *oversized = g_strnfill(64 * 1024 + 1, 'a');
    g_assert_true(g_file_set_contents(edited, oversized, -1, NULL));
    settings_file(form, edited, FALSE, FALSE);
    g_assert_cmpuint(d->icon_scale, ==, 175);
    g_key_file_set_integer(exported, "ui", "icon-scale", 120);
    const char *bad[][2] = {{"scale", "nan"},         {"file-size", "29"},
                            {"font-name", "x\""},     {"custom-colors", "#ffffff;"},
                            {"toolbar", "find find"}, {"shortcuts", "help=F2;"},
                            {"compact", "sometimes"}, {"palette", "14"},
                            {"scan-progress-ms", "99"}, {"scan-progress-ms", "5001"},
                            {"file-scroll-width", "7"}, {"ui-scroll-width", "37"},
                            {"file-scroll-always", "maybe"}, {"ui-scroll-always", "maybe"}};
    for (guint i = 0; i < G_N_ELEMENTS(bad); ++i) {
        const char *name = bad[i][0];
        g_autofree char *old = g_key_file_get_value(exported, "ui", name, NULL);
        g_key_file_set_value(exported, "ui", name, bad[i][1]);
        g_assert_true(g_key_file_save_to_file(exported, edited, NULL));
        settings_file(form, edited, FALSE, FALSE);
        g_assert_cmpuint(d->icon_scale, ==, 175);
        check_scrollbar_values(d, 8, 36, FALSE, TRUE);
        g_assert_true(d->custom_palette.enabled);
        if (old)
            g_key_file_set_value(exported, "ui", name, old);
        else
            g_key_file_remove_key(exported, "ui", name, NULL);
    }
    g_key_file_set_string(exported, "ui", "shortcuts", "help=F12;");
    g_key_file_set_string(exported, "ui", "toolbar", "find actions");
    g_key_file_set_boolean(exported, "ui", "custom-enabled", TRUE);
    g_key_file_set_boolean(exported, "ui", "file-scroll-always", TRUE);
    g_assert_true(g_key_file_save_to_file(exported, edited, NULL));
    settings_file(form, edited, FALSE, TRUE);
    g_assert_cmpuint(d->toolbar.count, ==, 2);
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F12");
    g_assert_cmpuint(d->icon_scale, ==, 120);
    check_scrollbar_values(d, 8, 36, TRUE, TRUE);
    g_assert_true(cc_appearance_escape(d));
    check_scrollbar_values(d, 16, 12, FALSE, FALSE);
    g_assert_cmpuint(d->icon_scale, ==, 100);
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F1");

    cc_open_appearance(d, "import-path");
    form = G_OBJECT(current(d, d->active)->box);
    settings_file(form, edited, FALSE, TRUE);
    g_signal_emit_by_name(g_object_get_data(form, "apply"), "clicked");
    g_autoptr(GKeyFile) saved = capture_layout(d, TRUE);
    restore_appearance(d, defaults);
    restore_appearance(d, saved);
    check_scrollbar_values(d, 8, 36, TRUE, TRUE);
    g_assert_true(d->custom_palette.enabled);
    g_assert_cmpstr(d->custom_palette.colors[0], ==, "#171717");
    g_assert_cmpuint(d->icon_scale, ==, 120);
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F12");
    g_key_file_set_string(saved, "ui", "toolbar", "invalid");
    g_key_file_set_string(saved, "ui", "shortcuts", "help=F2;");
    g_key_file_set_string(saved, "ui", "custom-colors", "#121212;");
    restore_appearance(d, saved);
    g_assert_false(d->custom_palette.enabled);
    g_assert_cmpstr(cc_shortcut_label(d, "F1"), ==, "F1");
    g_assert_cmpuint(d->toolbar.count, !=, 2);
    restore_appearance(d, original);
    g_assert_cmpint(g_remove(path), ==, 0);
    g_assert_cmpint(g_remove(edited), ==, 0);
    g_assert_cmpint(g_rmdir(folder), ==, 0);
}
