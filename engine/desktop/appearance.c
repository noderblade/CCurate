#include "ui.h"

static const char *const families[] = {
    "Sans", "Monospace", "DejaVu Sans Mono", "Liberation Mono", "Noto Sans Mono", NULL};

void restore_appearance(struct desk *d, GKeyFile *key)
{
    int scale = g_key_file_get_integer(key, "ui", "scale", NULL);
    d->scale = scale ? CLAMP(scale, 50, 400) : 100;
    d->compact = g_key_file_get_boolean(key, "ui", "compact", NULL);
    d->palette = g_key_file_get_integer(key, "ui", "palette", NULL);
    if (d->palette > 3)
        d->palette = 0;
    d->family = g_key_file_get_integer(key, "ui", "font", NULL);
    if (d->family >= G_N_ELEMENTS(families) - 1)
        d->family = 0;
    theme(d);
}

void save_appearance(const struct desk *d, GKeyFile *key)
{
    g_key_file_set_integer(key, "ui", "palette", d->palette);
    g_key_file_set_integer(key, "ui", "font", d->family);
    g_key_file_set_integer(key, "ui", "scale", d->scale);
    g_key_file_set_boolean(key, "ui", "compact", d->compact);
}

static int px(const struct desk *d, int normal)
{
    return MAX(1, (normal * (int)d->scale + 50) / 100);
}

char *appearance_css(struct desk *d)
{
    if (!d->scale)
        d->scale = 100;
    g_autoptr(GString) css = g_string_new(NULL);
    if (d->family)
        g_string_append_printf(css, ".cc, .cc * {font-family:\"%s\",monospace;}",
                               families[d->family]);
    if (d->scale != 100) {
        g_string_append_printf(
            css,
            "window.cc, .cc notebook, .cc stack, .cc button, .cc entry, .cc dropdown "
            "{font-size:%dpx;}"
            ".cc .small {font-size:%dpx;} .cc .mono {font-size:%dpx;}"
            ".cc .title {font-size:%dpx;} .cc .brand {font-size:%dpx;}"
            ".cc .lead {font-size:%dpx;} .cc .strong,.cc button.strong {font-size:%dpx;}"
            ".cc .welcome button {font-size:%dpx;}",
            px(d, 14), px(d, 12), px(d, 13), px(d, 26), px(d, 48), px(d, 20), px(d, 16), px(d, 18));
    }
    if (d->compact)
        g_string_append(
            css, ".cc button, .cc entry, .cc button.primary {padding:2px 6px;min-height:16px;}"
                 ".cc .pad, .cc .card, .cc .side, .cc .band {padding:5px;}"
                 ".cc notebook tab {min-height:24px;padding:1px 3px;}");
    if (d->palette == 3)
        g_string_append(
            css, ".cc button,.cc entry {border:1px solid @line;}"
                 ".cc button:focus-visible, .cc entry:focus-within {outline:3px solid @blue;}");
    return g_string_free(g_steal_pointer(&css), FALSE);
}

void zoom(struct desk *d, int amount)
{
    int scale = (int)d->scale + amount;
    d->scale = amount ? CLAMP(scale, 50, 400) : 100;
    theme(d);
    g_autofree char *notice = g_strdup_printf("Text scale    /    %u%%", d->scale);
    message(d, notice);
}

static void apply_appearance(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    GObject *obj = G_OBJECT(button);
    d->family = gtk_drop_down_get_selected(g_object_get_data(obj, "family"));
    d->palette = gtk_drop_down_get_selected(g_object_get_data(obj, "palette"));
    d->scale = gtk_spin_button_get_value_as_int(g_object_get_data(obj, "scale"));
    d->compact = gtk_check_button_get_active(g_object_get_data(obj, "compact"));
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    theme(d);
}

static void appearance_menu(GtkWidget *popover, gpointer data)
{
    struct desk *d = data;
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 295, -1);
    caption(box, "small", "COLOR THEME");
    const char *options[] = {"Graphite", "Daylight", "Tango", "High contrast", NULL};
    GtkWidget *palette = put(box, gtk_drop_down_new_from_strings(options), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(palette), d->palette);
    caption(box, "small", "TYPEFACE");
    GtkWidget *family = put(box, gtk_drop_down_new_from_strings(families), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(family), d->family);
    GtkWidget *line = row(box, 8);
    stretch(caption(line, "strong", "Text scale"));
    GtkWidget *scale = put(line, gtk_spin_button_new_with_range(50, 400, 10), NULL);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(scale), d->scale);
    caption(line, "mono", "%%");
    GtkWidget *compact = put(box, gtk_check_button_new_with_label("Compact spacing"), NULL);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(compact), d->compact);
    caption(box, "sub", "Zoom with Ctrl + / −    ·    Reset with Ctrl 0");
    GtkWidget *apply = action(box, "Apply appearance", "primary", G_CALLBACK(apply_appearance), d);
    g_object_set_data(G_OBJECT(apply), "family", family);
    g_object_set_data(G_OBJECT(apply), "palette", palette);
    g_object_set_data(G_OBJECT(apply), "scale", scale);
    g_object_set_data(G_OBJECT(apply), "compact", compact);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
}

void appearance_button(GtkWidget *parent, struct desk *d)
{
    GtkWidget *menu = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Appearance");
    GtkWidget *popover = gtk_popover_new();
    g_signal_connect(popover, "show", G_CALLBACK(appearance_menu), d);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
}
