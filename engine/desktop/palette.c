#include "palette.h"
#include "ui.h"
#include <math.h>

G_STATIC_ASSERT(n_colors == G_N_ELEMENTS(((struct cc_custom_palette *)0)->colors));

static const char *const names[] = {"bg",    "surf", "line", "edge", "rose", "fg",   "sub",
                                    "panel", "tab",  "blue", "mint", "gold", "hover"};
static const char *const labels[] = {
    "Background", "Cards",          "Separators", "Controls",        "Emphasis",
    "Text",       "Secondary text", "Panels",     "Tabs and inputs", "Links and focus",
    "Success",    "Warning",        "Hover"};
static const char *const presets[][n_colors] = {
    {"#1b1f25", "#20252d", "#363e49", "#75859a", "#ff879d", "#f2f4f7", "#acbacb", "#161a20",
     "#101319", "#8fc4ff", "#71daba", "#ffce75", "#263545"},
    {"#f6f7fa", "#ffffff", "#d0d5df", "#707988", "#9c2047", "#192434", "#465569", "#edf0f5",
     "#e0e5ed", "#195ea5", "#006c55", "#8b5200", "#d8e7fa"},
    {"#2e3436", "#373e40", "#687174", "#96a0a4", "#ffb1c1", "#eeeeec", "#c8d0d2", "#252a2c",
     "#212526", "#a5c5ee", "#8ae234", "#fce94f", "#3f4e62"},
    {"#000000", "#111111", "#cccccc", "#cccccc", "#ff9ab0", "#ffffff", "#eeeeee", "#000000",
     "#121212", "#79dfff", "#72ffa1", "#ffe344", "#36365a"},
    {"#100e10", "#1c1719", "#65414b", "#aa7787", "#ff879d", "#fdf5f6", "#cfbfc2", "#130f11",
     "#090709", "#ffa9bc", "#7cdac0", "#ffc785", "#4c1b2b"},
    {"#2e3440", "#343d4c", "#67768f", "#92a4bf", "#ffb9c9", "#eceff4", "#d4deeb", "#292e3a",
     "#202532", "#aedaf7", "#a3dfbc", "#ffd892", "#405271"},
    {"#002b36", "#073642", "#50777f", "#75a4ad", "#ffb1c1", "#fdf6e3", "#b3c8c8", "#032831",
     "#00212b", "#80c6ff", "#81d5c9", "#f7c446", "#164b5c"},
    {"#fdf6e3", "#fffaf0", "#ada79b", "#777365", "#9c2047", "#073642", "#435f69", "#eee8d5",
     "#e4deca", "#0a5792", "#006849", "#824300", "#d5e6db"},
    {"#101f1c", "#192c26", "#476a5c", "#7aab93", "#ffb1c1", "#eaf7ed", "#b4ccbe", "#12251f",
     "#0a1714", "#95d3ff", "#89e7a9", "#ffce88", "#275042"},
    {"#faf8f3", "#fffefa", "#c3bdaf", "#746e62", "#9c2047", "#252422", "#55524a", "#eeece5",
     "#e4e0d9", "#184684", "#00624a", "#863c14", "#e5d8bb"},
    /* Restore the four classic dark palettes. The lighter control edge
     * and dark hover keep the same contrast rules as the custom editor. */
    {"#1e1e2e", "#313244", "#585b70", "#9399b2", "#f38ba8", "#cdd6f4", "#a6adc8", "#181825",
     "#11111b", "#cba6f7", "#a6e3a1", "#f9e2af", "#35364a"},
    {"#1a1b26", "#24283b", "#565f89", "#8992b4", "#f7768e", "#c0caf5", "#a9b1d6", "#16161e",
     "#11121a", "#7aa2f7", "#9ece6a", "#e0af68", "#283457"},
    {"#282a36", "#343746", "#6272a4", "#949dbb", "#ff79c6", "#f8f8f2", "#b5b9d3", "#21222c",
     "#191a21", "#bd93f9", "#50fa7b", "#f1fa8c", "#393b4e"},
    {"#282828", "#3c3836", "#665c54", "#a89984", "#ff9381", "#ebdbb2", "#bdae93", "#1d2021",
     "#181919", "#fabd2f", "#b8bb26", "#fecc72", "#3c3836"},
};
G_STATIC_ASSERT(G_N_ELEMENTS(presets) == CC_PRESET_COUNT);

/* Accent text must contrast with the workspace, while action button fills
 * must contrast with white. Custom themes can choose their own text tones. */
static const char *const accents[][4] = {{"#a3d6ff", "#104b86", "#125096", "#175eac"},
                                         {"#ffb8c5", "#941c37", "#a01a36", "#ba233d"},
                                         {"#88ebd8", "#00564e", "#006356", "#007667"},
                                         {"#ffcf84", "#713f00", "#864500", "#9d5500"}};

void cc_palette_buttons(const struct desk *d, GString *css)
{
    if (!d->accent && !d->custom_palette.enabled && d->palette >= 10)
        g_string_append(css, ".cc button.primary:not(:disabled), .cc .brandbar "
                             "{background:@blue;color:@tab;border-color:@blue;}"
                             ".cc button.primary:not(:disabled):hover {background:@rose;}"
                             ".cc button.primary:not(:disabled) .action-icon {color:@tab;}"
                             ".cc button.primary:focus-visible {outline-color:@tab;}");
    if (!d->accent || d->accent > G_N_ELEMENTS(accents))
        return;
    const char *const *tones = accents[d->accent - 1];
    g_string_append_printf(css,
                           ".cc button.primary:not(:disabled) {background:%s;}"
                           ".cc button.primary:not(:disabled):hover {background:%s;}",
                           tones[2], tones[3]);
}

static const char *base_color(const struct desk *d, guint role)
{
    if ((role == role_rose || role == role_blue) && d->accent &&
        d->accent <= G_N_ELEMENTS(accents)) {
        gboolean light = d->palette == 1 || d->palette == 7 || d->palette == 9;
        return accents[d->accent - 1][light];
    }
    return presets[d->palette][role];
}

const char *cc_palette_color(const struct desk *d, guint role)
{
    return d->custom_palette.enabled ? d->custom_palette.colors[role] : base_color(d, role);
}

char *cc_palette_css(const struct desk *d)
{
    GString *css = g_string_new(NULL);
    for (guint i = 0; i < n_colors; ++i) {
        const char *value = cc_palette_color(d, i);
        g_string_append_printf(css, "@define-color %s %s;", names[i], value);
    }
    return g_string_free(css, FALSE);
}

static gboolean parse_color(const char *text, GdkRGBA *color)
{
    if (!text || text[0] != '#' || strlen(text) != 7)
        return FALSE;
    for (guint i = 1; i < 7; ++i)
        if (!g_ascii_isxdigit(text[i]))
            return FALSE;
    return gdk_rgba_parse(color, text);
}

static double linear(double x)
{
    return x <= .04045 ? x / 12.92 : pow((x + .055) / 1.055, 2.4);
}

/* Check the same sRGB pairs that the GTK contrast fixture paints. A decorative
 * separator has no text or input affordance. The grip uses the control edge. */
static char *color_error(const char *const *values)
{
    double lum[n_colors];
    for (guint i = 0; i < n_colors; ++i) {
        GdkRGBA c;
        if (!parse_color(values[i], &c))
            return g_strdup_printf("%s needs six hex digits, for example #52687A.", labels[i]);
        lum[i] = .2126 * linear(c.red) + .7152 * linear(c.green) + .0722 * linear(c.blue) + .05;
    }
    static const guint surfaces[] = {role_bg, role_surf, role_tab, role_panel, role_hover};
    static const guint inks[] = {role_fg,   role_sub,  role_blue, role_rose,
                                 role_mint, role_gold, role_edge};
    for (guint i = 0; i < G_N_ELEMENTS(inks); ++i) {
        guint ink = inks[i];
        double minimum = ink == role_edge ? 3 : 4.5;
        for (guint j = 0; j < G_N_ELEMENTS(surfaces); ++j) {
            guint surface = surfaces[j];
            double ratio = MAX(lum[ink], lum[surface]) / MIN(lum[ink], lum[surface]);
            if (ratio < minimum)
                return g_strdup_printf(
                    "%s against %s has %.2f∶1 contrast. Adjust either color to reach %.1f∶1.",
                    labels[ink], labels[surface], floor(ratio * 100) / 100, minimum);
        }
    }
    return NULL;
}

void cc_palette_save(const struct desk *d, GKeyFile *key)
{
    const struct cc_custom_palette *custom = &d->custom_palette;
    const char *values[n_colors];
    for (guint i = 0; i < n_colors; ++i)
        values[i] = custom->colors[i];
    g_key_file_set_boolean(key, "ui", "custom-enabled", custom->enabled);
    g_key_file_set_string_list(key, "ui", "custom-colors", values,
                               custom->colors[0][0] ? n_colors : 0);
}

gboolean cc_palette_load(struct desk *d, GKeyFile *key)
{
    struct cc_custom_palette custom = {0};
    gsize count = 0;
    g_autoptr(GError) error = NULL;
    g_auto(GStrv) values = NULL;
    if (g_key_file_has_key(key, "ui", "custom-colors", NULL))
        values = g_key_file_get_string_list(key, "ui", "custom-colors", &count, &error);
    if (!error && g_key_file_has_key(key, "ui", "custom-enabled", NULL))
        custom.enabled = g_key_file_get_boolean(key, "ui", "custom-enabled", &error);
    if (error || (count != n_colors && (count || custom.enabled)))
        return FALSE;
    if (count) {
        g_autofree char *reason = color_error((const char *const *)values);
        if (reason)
            return FALSE;
        for (guint i = 0; i < n_colors; ++i)
            g_strlcpy(custom.colors[i], values[i], sizeof custom.colors[i]);
    }
    if (d)
        d->custom_palette = custom;
    return TRUE;
}

struct editor {
    GtkWidget *entries[n_colors], *swatches[n_colors];
    GtkWidget *status;
    GtkCheckButton *enabled;
    gboolean changing, invalid;
};

gboolean cc_palette_valid(GObject *form)
{
    struct editor *e = g_object_get_data(form, "color-editor");
    return !e || !e->invalid;
}

static void status(GObject *form, const char *error)
{
    struct editor *e = g_object_get_data(form, "color-editor");
    struct page *p = g_object_get_data(form, "page");
    e->invalid = error != NULL;
    gboolean enabled = gtk_check_button_get_active(e->enabled);
    gtk_widget_set_sensitive(g_object_get_data(form, "palette"), !enabled);
    gtk_label_set_text(
        GTK_LABEL(e->status),
        error     ? error
        : enabled ? "Custom colors are active. Accent still sets primary buttons."
        : p->desk->custom_palette.colors[0][0]
            ? "Edit a saved color or use Reset colors to start from the selected preset."
            : "Editing a color enables custom colors. Use General to compare with the preset.");
    if (error)
        gtk_widget_add_css_class(e->status, "gold");
    else
        gtk_widget_remove_css_class(e->status, "gold");
    gtk_widget_set_visible(g_object_get_data(form, "preview-scope"), !error);
    gtk_widget_set_visible(g_object_get_data(form, "color-warning"), error != NULL);
    gtk_widget_set_sensitive(g_object_get_data(form, "apply"), !error);
    gtk_widget_set_sensitive(g_object_get_data(form, "export"), !error);
}

void cc_palette_sync(GObject *form, const struct desk *d)
{
    struct editor *e = g_object_get_data(form, "color-editor");
    const struct cc_custom_palette *custom = &d->custom_palette;
    e->changing = TRUE;
    gtk_check_button_set_active(e->enabled, custom->enabled);
    for (guint i = 0; i < n_colors; ++i) {
        const char *value = custom->colors[0][0] ? custom->colors[i] : base_color(d, i);
        gtk_editable_set_text(GTK_EDITABLE(e->entries[i]), value);
        GdkRGBA c;
        if (parse_color(value, &c))
            g_object_set(e->swatches[i], "rgba", &c, NULL);
    }
    status(form, NULL);
    e->changing = FALSE;
}

static void color_changed(GtkWidget *control, gpointer data)
{
    GObject *form = data;
    struct editor *e = g_object_get_data(form, "color-editor");
    if (e->changing || g_object_get_data(form, "syncing"))
        return;
    struct page *p = g_object_get_data(form, "page");
    struct cc_custom_palette *custom = &p->desk->custom_palette;
    if (control == GTK_WIDGET(e->enabled) && e->invalid &&
        !gtk_check_button_get_active(e->enabled)) {
        custom->enabled = FALSE;
        cc_palette_sync(form, p->desk);
        theme(p->desk);
        return;
    }
    e->changing = TRUE;
    if (control != GTK_WIDGET(e->enabled))
        gtk_check_button_set_active(e->enabled, TRUE);
    const char *values[n_colors];
    for (guint i = 0; i < n_colors; ++i) {
        values[i] = gtk_editable_get_text(GTK_EDITABLE(e->entries[i]));
        GdkRGBA c;
        if (control == e->entries[i] && parse_color(values[i], &c))
            g_object_set(e->swatches[i], "rgba", &c, NULL);
    }
    g_autofree char *error = color_error(values);
    status(form, error);
    if (!error) {
        custom->enabled = gtk_check_button_get_active(e->enabled);
        for (guint i = 0; i < n_colors; ++i)
            g_strlcpy(custom->colors[i], values[i], sizeof custom->colors[i]);
        theme(p->desk);
    }
    e->changing = FALSE;
}

static void swatch_changed(GObject *control, GParamSpec *prop, gpointer data)
{
    (void)prop;
    GObject *form = data;
    struct editor *e = g_object_get_data(form, "color-editor");
    if (e->changing || g_object_get_data(form, "syncing"))
        return;
    g_autoptr(GdkRGBA) color = NULL;
    g_object_get(control, "rgba", &color, NULL);
    char text[8];
    g_snprintf(text, sizeof text, "#%02x%02x%02x", (unsigned)round(color->red * 255),
               (unsigned)round(color->green * 255), (unsigned)round(color->blue * 255));
    guint role = GPOINTER_TO_UINT(g_object_get_data(control, "role"));
    gtk_editable_set_text(GTK_EDITABLE(e->entries[role]), text);
}

static void reset_colors(GtkWidget *button, gpointer data)
{
    (void)button;
    GObject *form = data;
    struct page *p = g_object_get_data(form, "page");
    p->desk->custom_palette = (struct cc_custom_palette){0};
    cc_palette_sync(form, p->desk);
    theme(p->desk);
}

static GtkWidget *swatch(const char *name)
{
#if GTK_CHECK_VERSION(4, 10, 0)
    GtkColorDialog *dialog = gtk_color_dialog_new();
    gtk_color_dialog_set_with_alpha(dialog, FALSE);
    gtk_color_dialog_set_title(dialog, name);
    GtkWidget *button = gtk_color_dialog_button_new(dialog);
#else
    GtkWidget *button = gtk_color_button_new();
    gtk_color_button_set_title(GTK_COLOR_BUTTON(button), name);
    gtk_color_chooser_set_use_alpha(GTK_COLOR_CHOOSER(button), FALSE);
#endif
    cc_control_name(button, name);
    return button;
}

void cc_palette_editor(GObject *form, GtkWidget *box)
{
    struct editor *e = g_new0(struct editor, 1);
    g_object_set_data_full(form, "color-editor", e, g_free);
    e->enabled = g_object_get_data(form, "custom-enabled");
    g_signal_connect_object(e->enabled, "toggled", G_CALLBACK(color_changed), form, 0);
    GtkWidget *heading = row(box, 8);
    stretch(caption(heading, "strong", "Workspace colors"));
    GtkWidget *reset = action(heading, "Reset colors", "border", G_CALLBACK(reset_colors), form);
    g_object_set_data(form, "reset-colors", reset);
    e->status = caption(box, NULL, "%s", "");
    gtk_label_set_ellipsize(GTK_LABEL(e->status), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(e->status), TRUE);
    g_object_set_data(form, "color-status", e->status);
    GtkWidget *flow = put(box, gtk_flow_box_new(), "settings");
    gtk_widget_add_css_class(flow, "colors");
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 4);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 8);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 8);
    for (guint i = 0; i < n_colors; ++i) {
        GtkWidget *field = column(NULL, 4);
        gtk_flow_box_insert(GTK_FLOW_BOX(flow), field, -1);
        caption(field, "sub", "%s", labels[i]);
        GtkWidget *line = row(field, 4);
        e->swatches[i] = put(line, swatch(labels[i]), NULL);
        g_object_set_data(G_OBJECT(e->swatches[i]), "role", GUINT_TO_POINTER(i));
        g_signal_connect_object(e->swatches[i], "notify::rgba", G_CALLBACK(swatch_changed), form,
                                0);
        GtkWidget *entry = e->entries[i] = input(line, "#RRGGBB", "");
        cc_control_name(entry, labels[i]);
        gtk_editable_set_width_chars(GTK_EDITABLE(entry), 9);
        g_signal_connect_object(entry, "changed", G_CALLBACK(color_changed), form, 0);
        g_autofree char *id = g_strdup_printf("color-%s", names[i]);
        g_object_set_data(form, id, entry);
    }
}
