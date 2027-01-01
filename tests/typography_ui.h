#include "../engine/desktop/icons.h"
#include "../engine/desktop/typography.h"

static gint64 first_paint(GtkWidget *widget);

static int effective_font_size(GtkWidget *widget)
{
    PangoContext *context = gtk_widget_get_pango_context(widget);
    return pango_font_description_get_size(pango_context_get_font_description(context));
}

static void check_typography(struct page *p)
{
    struct desk *d = p->desk;
    g_assert_cmpstr(cc_file_symbol("missing/Photo.JPG", TRUE), ==, "cc-folder");
    g_assert_cmpstr(cc_file_symbol("missing/Photo.JPG", FALSE), ==, "cc-image");
    g_assert_cmpstr(cc_file_symbol("missing/\xff.MP3", FALSE), ==, "cc-audio");
    g_assert_cmpstr(cc_file_symbol("a/b.tar.gz", FALSE), ==, "cc-archive");
    g_assert_cmpstr(cc_file_symbol("a/.png", FALSE), ==, "cc-file");
    g_assert_cmpstr(cc_file_symbol("a.png/no-extension", FALSE), ==, "cc-file");
    g_assert_cmpstr(cc_file_symbol("a.pngx", FALSE), ==, "cc-file");
    first_paint(p->table);
    GtkWidget *line = gtk_widget_get_first_child(p->table);
    GtkWidget *name = g_object_get_data(G_OBJECT(line), "name-button");
    GtkWidget *icon = gtk_widget_get_first_child(gtk_button_get_child(GTK_BUTTON(name)));
    GtkWidget *heading = gtk_widget_get_first_child(p->headings);
    g_assert_true(gtk_widget_has_css_class(icon, "file-icon"));
    g_assert_false(gtk_widget_get_can_target(icon));
    g_assert_cmpint(gtk_widget_get_width(icon), ==, 16);
    g_autofree char *tip = g_strdup(gtk_widget_get_tooltip_text(name));
    g_autofree char *selection = g_strdup(p->selection);
    int widths[file_column_count];
    memcpy(widths, p->widths, sizeof(widths));
    guint serial = p->serial;
    g_autoptr(GKeyFile) original = g_key_file_new();
    save_appearance(d, original);

    cc_open_appearance(d, "file-size");
    GtkWidget *settings = current(d, d->active)->box;
    GObject *form = G_OBJECT(settings);
    GtkWidget *sample = gtk_widget_get_prev_sibling(find_widget(settings, "Photo.jpg", FALSE));
    GtkWidget *symbol = gtk_widget_get_prev_sibling(find_widget(settings, "Text and fonts", FALSE));
    g_assert_true(GTK_IS_DRAWING_AREA(sample));
    g_assert_true(GTK_IS_IMAGE(symbol));
    GtkSpinButton *zoom_field = g_object_get_data(form, "icon-scale");
    GtkWidget *reset = gtk_widget_get_next_sibling(GTK_WIDGET(zoom_field));
    GtkWidget *slider = gtk_widget_get_next_sibling(gtk_widget_get_parent(GTK_WIDGET(zoom_field)));
    gtk_range_set_value(GTK_RANGE(slider), 150);
    first_paint(settings);
    g_assert_cmpuint(d->icon_scale, ==, 150);
    g_assert_cmpint(gtk_widget_get_width(symbol), ==, 24);
    g_assert_cmpint(gtk_widget_get_width(sample), ==, 24);
    g_signal_emit_by_name(reset, "clicked");
    g_assert_cmpuint(d->icon_scale, ==, 100);
    gtk_spin_button_set_value(zoom_field, 50);
    first_paint(settings);
    g_assert_cmpint(gtk_widget_get_width(symbol), ==, 8);
    g_assert_cmpint(gtk_widget_get_width(sample), ==, 8);

    gtk_spin_button_set_value(g_object_get_data(form, "ui-size"), 12);
    gtk_spin_button_set_value(g_object_get_data(form, "tree-size"), 18);
    gtk_spin_button_set_value(g_object_get_data(form, "file-size"), 21);
    gtk_spin_button_set_value(g_object_get_data(form, "scale"), 125);
    first_paint(settings);
    g_assert_cmpint(gtk_widget_get_width(sample), ==, 15);
    g_assert_cmpint(gtk_widget_get_width(symbol), ==, 9);
    GtkWidget *ui = find_widget(settings, "Base sizes", FALSE);
    GtkWidget *file = gtk_widget_get_next_sibling(sample);
    g_assert_cmpint(effective_font_size(file), >, effective_font_size(d->tree));
    g_assert_cmpint(effective_font_size(d->tree), >, effective_font_size(ui));
    int requested;
    gtk_widget_get_size_request(heading, &requested, NULL);
    g_assert_cmpint(requested, ==, (widths[0] * 15 + 4) / 8);
    check_table_columns(p);
    gtk_check_button_set_active(g_object_get_data(form, "file-icons"), FALSE);
    first_paint(settings);
    g_assert_cmpint(gtk_widget_get_width(sample), ==, 0);
    g_assert_cmpint(gtk_widget_get_width(symbol), ==, 9);
    g_autoptr(GKeyFile) during = g_key_file_new();
    save_appearance(d, during);
    g_assert_cmpint(g_key_file_get_integer(during, "ui", "icon-scale", NULL), ==, 100);
    g_assert_true(g_key_file_get_boolean(during, "ui", "file-icons", NULL));
    g_assert_cmpint(g_key_file_get_integer(during, "ui", "file-size", NULL), ==, 14);
    g_assert_true(cc_appearance_escape(d));
    first_paint(p->table);
    g_assert_cmpint(gtk_widget_get_width(icon), ==, 16);
    g_assert_cmpuint(d->icon_scale, ==, 100);
    g_assert_cmpuint(d->file_size, ==, 14);
    g_assert_cmpuint(d->ui_size, ==, 14);
    g_assert_cmpuint(d->tree_size, ==, 14);
    gtk_widget_get_size_request(heading, &requested, NULL);
    g_assert_cmpint(requested, ==, widths[0]);

    cc_open_appearance(d, "file-size");
    form = G_OBJECT(current(d, d->active)->box);
    gtk_spin_button_set_value(g_object_get_data(form, "ui-size"), 13);
    gtk_spin_button_set_value(g_object_get_data(form, "tree-size"), 15);
    gtk_spin_button_set_value(g_object_get_data(form, "file-size"), 17);
    gtk_spin_button_set_value(g_object_get_data(form, "icon-scale"), 175);
    gtk_check_button_set_active(g_object_get_data(form, "file-icons"), FALSE);
    g_signal_emit_by_name(g_object_get_data(form, "apply"), "clicked");
    first_paint(p->table);
    g_assert_cmpint(gtk_widget_get_width(icon), ==, 0);
    cc_columns(p, TRUE);
    check_table_columns(p);
    memcpy(p->widths, widths, sizeof(widths));
    g_autoptr(GKeyFile) saved = g_key_file_new();
    save_appearance(d, saved);
    restore_appearance(d, original);
    restore_appearance(d, saved);
    g_assert_cmpuint(d->ui_size, ==, 13);
    g_assert_cmpuint(d->tree_size, ==, 15);
    g_assert_cmpuint(d->file_size, ==, 17);
    g_assert_cmpuint(d->icon_scale, ==, 175);
    g_assert_true(d->hide_file_icons);
    restore_appearance(d, original);
    first_paint(p->table);
    g_assert_cmpint(gtk_widget_get_width(icon), ==, 16);
    g_assert_cmpstr(gtk_widget_get_tooltip_text(name), ==, tip);
    g_assert_cmpstr(p->selection, ==, selection);
    g_assert_cmpuint(p->serial, ==, serial);
    g_assert_true(line == gtk_widget_get_first_child(p->table));
    check_table_columns(p);
}
