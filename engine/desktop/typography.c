#include "typography.h"
#include "icons.h"

enum { min_size = 9, normal_size = 14, max_size = 28 };

static guint base_size(guint size)
{
    return size >= min_size && size <= max_size ? size : normal_size;
}

static guint icon_zoom(guint scale)
{
    return scale >= 50 && scale <= 250 ? scale : 100;
}

void cc_typography_load(struct desk *d, GKeyFile *key)
{
    d->ui_size = base_size(g_key_file_get_integer(key, "ui", "ui-size", NULL));
    d->tree_size = base_size(g_key_file_get_integer(key, "ui", "tree-size", NULL));
    d->file_size = base_size(g_key_file_get_integer(key, "ui", "file-size", NULL));
    d->icon_scale = icon_zoom(g_key_file_get_integer(key, "ui", "icon-scale", NULL));
    g_autoptr(GError) error = NULL;
    gboolean show = g_key_file_get_boolean(key, "ui", "file-icons", &error);
    d->hide_file_icons = !error && !show;
}

void cc_typography_save(const struct desk *d, GKeyFile *key)
{
    g_key_file_set_integer(key, "ui", "ui-size", base_size(d->ui_size));
    g_key_file_set_integer(key, "ui", "tree-size", base_size(d->tree_size));
    g_key_file_set_integer(key, "ui", "file-size", base_size(d->file_size));
    g_key_file_set_integer(key, "ui", "icon-scale", icon_zoom(d->icon_scale));
    g_key_file_set_boolean(key, "ui", "file-icons", !d->hide_file_icons);
}

static void size_field(GObject *form, GtkWidget *box, const char *name, const char *title,
                       GCallback changed_callback)
{
    GtkWidget *line = row(box, 8);
    stretch(caption(line, NULL, "%s", title));
    GtkWidget *spin = put(line, gtk_spin_button_new_with_range(min_size, max_size, 1), NULL);
    gtk_editable_set_width_chars(GTK_EDITABLE(spin), 3);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), TRUE);
    cc_control_name(spin, title);
    g_object_set_data(form, name, spin);
    g_signal_connect_object(spin, "notify::value", changed_callback, form, 0);
}

static void reset_icon_scale(GtkWidget *button, gpointer data)
{
    (void)button;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(data), 100);
}

void cc_typography_controls(GObject *form, GtkWidget *box, GtkWidget *icons_box,
                            GCallback changed_callback)
{
    caption(box, "sub", "Base sizes at 100%% text scale");
    size_field(form, box, "ui-size", "Interface (px)", changed_callback);
    size_field(form, box, "tree-size", "Explorer (px)", changed_callback);
    size_field(form, box, "file-size", "File lists (px)", changed_callback);
    GtkWidget *line = row(icons_box, 8);
    stretch(caption(line, NULL, "Icon scale (%%)"));
    GtkWidget *spin = put(line, gtk_spin_button_new_with_range(50, 250, 1), NULL);
    gtk_editable_set_width_chars(GTK_EDITABLE(spin), 4);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), TRUE);
    cc_control_name(spin, "Icon scale (%)");
    g_object_set_data(form, "icon-scale", spin);
    g_signal_connect_object(spin, "notify::value", changed_callback, form, 0);
    GtkWidget *reset = action(line, "Reset", "border", G_CALLBACK(reset_icon_scale), spin);
    cc_control_name(reset, "Reset icon scale to 100%");
    GtkAdjustment *adjustment = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(spin));
    GtkWidget *slider = put(icons_box, gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, adjustment), NULL);
    gtk_scale_set_digits(GTK_SCALE(slider), 0);
    gtk_range_set_round_digits(GTK_RANGE(slider), 0);
    cc_control_name(slider, "Icon scale (%)");
    GtkWidget *icons =
        put(icons_box, gtk_check_button_new_with_label("Show file type icons"), NULL);
    g_object_set_data(form, "file-icons", icons);
    g_signal_connect_object(icons, "notify::active", changed_callback, form, 0);
}

void cc_typography_sync(GObject *form, const struct desk *d)
{
    gtk_spin_button_set_value(g_object_get_data(form, "ui-size"), base_size(d->ui_size));
    gtk_spin_button_set_value(g_object_get_data(form, "tree-size"), base_size(d->tree_size));
    gtk_spin_button_set_value(g_object_get_data(form, "file-size"), base_size(d->file_size));
    gtk_spin_button_set_value(g_object_get_data(form, "icon-scale"), icon_zoom(d->icon_scale));
    gtk_check_button_set_active(g_object_get_data(form, "file-icons"), !d->hide_file_icons);
}

void cc_typography_update(GObject *form)
{
    gtk_spin_button_update(g_object_get_data(form, "ui-size"));
    gtk_spin_button_update(g_object_get_data(form, "tree-size"));
    gtk_spin_button_update(g_object_get_data(form, "file-size"));
    gtk_spin_button_update(g_object_get_data(form, "icon-scale"));
}

void cc_typography_read(GObject *form, struct desk *d)
{
    d->ui_size = gtk_spin_button_get_value_as_int(g_object_get_data(form, "ui-size"));
    d->tree_size = gtk_spin_button_get_value_as_int(g_object_get_data(form, "tree-size"));
    d->file_size = gtk_spin_button_get_value_as_int(g_object_get_data(form, "file-size"));
    d->icon_scale = gtk_spin_button_get_value_as_int(g_object_get_data(form, "icon-scale"));
    d->hide_file_icons = !gtk_check_button_get_active(g_object_get_data(form, "file-icons"));
}

static double role_scale(const struct desk *d, guint size)
{
    return (d->scale ? d->scale : 100.) * base_size(size) / normal_size;
}

double cc_file_scale(const struct desk *d)
{
    return role_scale(d, d->file_size);
}

static int px(double scale, int size)
{
    return MAX(1, (int)((size * scale + 50) / 100));
}

static void icon_rule(GString *css, const char *selector, int size)
{
    g_string_append_printf(css, "%s {-gtk-icon-size:%dpx;min-width:%dpx;min-height:%dpx;}",
                           selector, size, size, size);
}

/* Apply each role directly from the base so a large interface does not
 * magnify the Explorer or file lists a second time. Inherited labels and
 * the explicitly sized buttons and monospace cells must agree. */
char *cc_typography_css(const struct desk *d)
{
    double ui = role_scale(d, d->ui_size);
    double tree = role_scale(d, d->tree_size);
    double file_scale = cc_file_scale(d);
    g_autoptr(GString) css = g_string_new(NULL);
    g_string_append_printf(
        css,
        "window.cc, .cc notebook, .cc stack, .cc button, .cc entry, .cc dropdown, "
        ".cc spinbutton, .cc checkbutton {font-size:%dpx;}"
        ".cc spinbutton text selection {background:@blue;color:@tab;}"
        ".cc .small {font-size:%dpx;} .cc .mono {font-size:%dpx;}"
        ".cc .section-title {font-size:%dpx;} .cc .brand {font-size:%dpx;}"
        ".cc .lead {font-size:%dpx;} .cc .strong,.cc button.strong {font-size:%dpx;}"
        ".cc .welcome button {font-size:%dpx;}",
        px(ui, 14), px(ui, 12), px(ui, 13), px(ui, 21), px(ui, 48), px(ui, 20), px(ui, 16),
        px(ui, 16));
    g_string_append_printf(
        css,
        ".cc .side:not(.rail), .cc .side:not(.rail) button, .cc .side:not(.rail) .mono "
        "{font-size:%dpx;}"
        ".cc .side:not(.rail) .small {font-size:%dpx;}"
        ".cc .side:not(.rail) .strong {font-size:%dpx;}",
        px(tree, 14), px(tree, 12), px(tree, 16));
    g_string_append_printf(
        css,
        ".cc .file-rows, .cc .file-rows button, .cc .file-rows .mono, .cc .column-head button, "
        ".cc .file-tree, .cc .file-tree button, .cc .file-tree .mono {font-size:%dpx;}",
        px(file_scale, 14));
    double zoom = icon_zoom(d->icon_scale) / 100.;
    icon_rule(css, ".cc .cc-icon, .cc entry image", CLAMP(px(ui * zoom, 16), 8, 96));
    icon_rule(css, ".cc .rail .cc-icon", CLAMP(px(ui * zoom, 18), 8, 96));
    icon_rule(css, ".cc windowcontrols button image", CLAMP(px(ui * zoom, 16), 8, 32));
    icon_rule(css, ".cc menubutton arrow, .cc dropdown arrow", CLAMP(px(ui * zoom, 12), 8, 40));
    icon_rule(css, ".cc .side:not(.rail) .cc-icon", CLAMP(px(tree * zoom, 16), 8, 96));
    icon_rule(css, ".cc .file-rows .cc-icon, .cc .column-head .cc-icon, .cc .file-tree .cc-icon",
              CLAMP(px(file_scale * zoom, 16), 8, 96));
    /* A zero-size decorative drawing area drops out of the name button
     * without replacing the label or invalidating the current selection. */
    if (d->hide_file_icons)
        g_string_append(css, ".cc .file-rows .cc-icon.file-icon, .cc .file-tree .cc-icon.file-icon"
                             " {min-width:0;min-height:0;}");
    else
        g_string_append_printf(css, ".cc .file-icon {margin-right:%dpx;}",
                               CLAMP(px(file_scale, 6), 4, 16));
    g_string_append(css, ".cc .file-icon.cc-folder {color:@gold;}"
                         ".cc .file-icon.cc-audio, .cc .file-icon.cc-video {color:@rose;}"
                         ".cc .file-icon.cc-image, .cc .file-icon.cc-sheet {color:@mint;}"
                         ".cc .file-icon.cc-file, .cc .file-icon.cc-text {color:@sub;}");
    return g_string_free(g_steal_pointer(&css), FALSE);
}

void cc_type_icon_sample(GtkWidget *line, const char *name, gboolean folder)
{
    put(line, cc_icon(cc_file_symbol(name, folder)), NULL);
}

void cc_file_button_icon(GtkWidget *button, const char *path, gboolean folder)
{
    cc_button_icon(button, cc_file_symbol(path, folder));
    GtkWidget *line = gtk_button_get_child(GTK_BUTTON(button));
    gtk_box_set_spacing(GTK_BOX(line), 0);
    gtk_widget_set_hexpand(gtk_widget_get_last_child(line), TRUE);
}
