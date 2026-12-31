#include "ui.h"
#include <math.h>

static const char *const families[] = {
    "Sans", "Monospace", "DejaVu Sans Mono", "Liberation Mono", "Noto Sans Mono", NULL};

/* Persist an installed family by name. Font enumeration order varies between
 * desktops and a project can move to a machine with a different font set. */
static gboolean safe_family(const char *name)
{
    if (!name || !*name || strlen(name) > 200 || !g_utf8_validate(name, -1, NULL)) {
        return FALSE;
    }
    for (const char *s = name; *s; ++s) {
        if (*s == '"' || *s == '\\' || (guchar)*s < 32) {
            return FALSE;
        }
    }
    return TRUE;
}

static GtkWidget *font_menu(GtkWidget *box, struct desk *d)
{
    g_autoptr(GtkStringList) names = gtk_string_list_new(families);
    PangoContext *context = gtk_widget_get_pango_context(d->window);
    PangoFontFamily **fonts = NULL;
    int count = 0;
    pango_context_list_families(context, &fonts, &count);
    guint active = d->family;
    for (int i = 0; i < count; ++i) {
        const char *name = pango_font_family_get_name(fonts[i]);
        if (!pango_font_family_is_monospace(fonts[i]) || !safe_family(name) ||
            g_strv_contains(families, name)) {
            continue;
        }
        if (!g_strcmp0(d->custom_font, name)) {
            active = g_list_model_get_n_items(G_LIST_MODEL(names));
        }
        gtk_string_list_append(names, name);
    }
    g_free(fonts);
    GtkWidget *menu =
        put(box, gtk_drop_down_new(G_LIST_MODEL(g_steal_pointer(&names)), NULL), NULL);
    gtk_drop_down_set_enable_search(GTK_DROP_DOWN(menu), TRUE);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(menu), active);
    return menu;
}

void restore_appearance(struct desk *d, GKeyFile *key)
{
    double scale = g_key_file_get_double(key, "ui", "scale", NULL);
    d->scale = isfinite(scale) && scale ? CLAMP(scale, 50, 400) : 100;
    d->compact = g_key_file_get_boolean(key, "ui", "compact", NULL);
    d->palette = g_key_file_get_integer(key, "ui", "palette", NULL);
    if (d->palette > 9)
        d->palette = 0;
    d->family = g_key_file_get_integer(key, "ui", "font", NULL);
    if (d->family >= G_N_ELEMENTS(families) - 1)
        d->family = 0;
    g_clear_pointer(&d->custom_font, g_free);
    g_autofree char *name = g_key_file_get_string(key, "ui", "font-name", NULL);
    if (safe_family(name)) {
        d->custom_font = g_steal_pointer(&name);
        d->family = 1;
    }
    theme(d);
}

void save_appearance(const struct desk *d, GKeyFile *key)
{
    g_key_file_set_integer(key, "ui", "palette", d->palette);
    g_key_file_set_integer(key, "ui", "font", d->family);
    if (d->custom_font) {
        g_key_file_set_string(key, "ui", "font-name", d->custom_font);
    }
    g_key_file_set_double(key, "ui", "scale", d->scale);
    g_key_file_set_boolean(key, "ui", "compact", d->compact);
}

static int px(const struct desk *d, int normal)
{
    return MAX(1, (int)((normal * d->scale + 50) / 100));
}

char *appearance_css(struct desk *d)
{
    if (!d->scale)
        d->scale = 100;
    g_autoptr(GString) css = g_string_new(NULL);
    if (d->family)
        g_string_append_printf(css, ".cc, .cc * {font-family:\"%s\",monospace;}",
                               d->custom_font ? d->custom_font : families[d->family]);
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
    if (d->scale >= 250)
        g_string_append(css, ".cc .pad,.cc .card,.cc .band,.cc .side {padding:2px 3px;}"
                            ".cc button,.cc button.primary,.cc entry {padding:1px 5px;}"
                            ".cc notebook tab {padding:0 2px;}");
    if (d->compact)
        g_string_append(
            css, ".cc button, .cc entry, .cc button.primary {padding:2px 6px;min-height:16px;}"
                 ".cc .pad, .cc .card, .cc .side, .cc .band {padding:5px;}"
                 ".cc notebook tab {min-height:24px;padding:1px 3px;}");
    if (d->palette == 3)
        g_string_append(
            css, ".cc button,.cc entry {border:1px solid @line;}"
                 ".cc button:focus-visible, .cc entry:focus-within {outline:3px solid @blue;}"
                 ".cc button.primary:focus-visible {outline:3px solid white;}");
    return g_string_free(g_steal_pointer(&css), FALSE);
}

void zoom(struct desk *d, double amount)
{
    double scale = d->scale + amount;
    d->scale = amount ? CLAMP(scale, 50, 400) : 100;
    theme(d);
    g_autofree char *notice = g_strdup_printf("Text scale    /    %g%%", d->scale);
    message(d, notice);
}

static void read_controls(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    GObject *obj = G_OBJECT(button);
    GtkDropDown *font = g_object_get_data(obj, "family");
    d->family = gtk_drop_down_get_selected(font);
    g_clear_pointer(&d->custom_font, g_free);
    if (d->family >= G_N_ELEMENTS(families) - 1) {
        GtkStringObject *name = gtk_drop_down_get_selected_item(font);
        if (name) {
            d->custom_font = g_strdup(gtk_string_object_get_string(name));
        }
        d->family = 1;
    }
    d->palette = gtk_drop_down_get_selected(g_object_get_data(obj, "palette"));
    d->scale = gtk_spin_button_get_value(g_object_get_data(obj, "scale"));
    d->compact = gtk_check_button_get_active(g_object_get_data(obj, "compact"));
    theme(d);
}

static void preview_controls(GObject *control, GParamSpec *prop, gpointer data)
{
    (void)control;
    (void)prop;
    GtkWidget *apply = data;
    if (gtk_widget_get_mapped(apply)) {
        read_controls(apply, g_object_get_data(G_OBJECT(apply), "desk"));
    }
}

static void discard_preview(GtkPopover *popover, gpointer data)
{
    struct desk *d = data;
    g_autoptr(GKeyFile) saved = g_object_steal_data(G_OBJECT(popover), "original-style");
    if (saved && !d->closing) {
        restore_appearance(d, saved);
    }
}

static void apply_appearance(GtkWidget *button, gpointer data)
{
    GtkWidget *popover = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    read_controls(button, data);
    g_object_set_data(G_OBJECT(popover), "original-style", NULL);
    gtk_popover_popdown(GTK_POPOVER(popover));
}

static void reset_scale(GtkWidget *widget, gpointer data)
{
    (void)widget;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(data), 100);
}

static void appearance_menu(GtkWidget *popover, gpointer data)
{
    struct desk *d = data;
    GKeyFile *original = g_key_file_new();
    save_appearance(d, original);
    g_object_set_data_full(G_OBJECT(popover), "original-style", original,
                           (GDestroyNotify)g_key_file_unref);
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 295, -1);
    caption(box, "small", "COLOR THEME");
    const char *options[] = {
        "Graphite",       "Daylight",        "Tango",  "High contrast", "Carbon red", "Nord",
        "Solarized dark", "Solarized light", "Forest", "Paper",         NULL};
    GtkWidget *palette = put(box, gtk_drop_down_new_from_strings(options), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(palette), d->palette);
    caption(box, "small", "TYPEFACE");
    GtkWidget *family = font_menu(box, d);
    GtkWidget *line = row(box, 8);
    stretch(caption(line, "strong", "Text scale"));
    GtkWidget *scale = put(line, gtk_spin_button_new_with_range(50, 400, 12.5), NULL);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(scale), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(scale), d->scale);
    GtkAdjustment *adjustment = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(scale));
    GtkWidget *slider = put(box, gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, adjustment), NULL);
    gtk_scale_set_digits(GTK_SCALE(slider), 1);
    action(line, "Reset", "border", G_CALLBACK(reset_scale), scale);
    caption(line, "mono", "%%");
    GtkWidget *compact = put(box, gtk_check_button_new_with_label("Compact spacing"), NULL);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(compact), d->compact);
    caption(box, "sub", "Live preview    /    Esc to discard    ·    Ctrl+0 to reset zoom");
    GtkWidget *sample = row(box, 10);
    caption(sample, "mint", "Verified");
    caption(sample, "gold", "Pending");
    caption(sample, "link", "Planned");
    caption(sample, "mono", "0O  1Il  []  Żź");
    GtkWidget *apply = action(box, "Apply appearance", "primary", G_CALLBACK(apply_appearance), d);
    g_object_set_data(G_OBJECT(apply), "family", family);
    g_object_set_data(G_OBJECT(apply), "palette", palette);
    g_object_set_data(G_OBJECT(apply), "scale", scale);
    g_object_set_data(G_OBJECT(apply), "compact", compact);
    g_object_set_data(G_OBJECT(apply), "desk", d);
    g_object_set_data(G_OBJECT(popover), "font", family);
    g_object_set_data(G_OBJECT(popover), "palette", palette);
    g_object_set_data(G_OBJECT(popover), "scale", scale);
    cc_menu_content(popover, box);
    g_signal_connect_object(family, "notify::selected", G_CALLBACK(preview_controls), apply, 0);
    g_signal_connect_object(palette, "notify::selected", G_CALLBACK(preview_controls), apply, 0);
    g_signal_connect_object(scale, "notify::value", G_CALLBACK(preview_controls), apply, 0);
    g_signal_connect_object(compact, "notify::active", G_CALLBACK(preview_controls), apply, 0);
}

void appearance_button(GtkWidget *parent, struct desk *d)
{
    GtkWidget *menu = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Appearance");
    GtkWidget *popover = gtk_popover_new();
    g_signal_connect(popover, "show", G_CALLBACK(appearance_menu), d);
    g_signal_connect(popover, "closed", G_CALLBACK(discard_preview), d);
    g_object_set_data(G_OBJECT(d->window), "appearance", menu);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
}

void cc_open_appearance(struct desk *d, const char *control)
{
    GtkMenuButton *menu = g_object_get_data(G_OBJECT(d->window), "appearance");
    if (!menu) {
        return;
    }
    gtk_menu_button_popup(menu);
    GtkPopover *popover = gtk_menu_button_get_popover(menu);
    GtkWidget *field = g_object_get_data(G_OBJECT(popover), control);
    if (field) {
        gtk_widget_grab_focus(field);
    }
}
