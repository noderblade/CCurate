/* Exercise actual GTK style resolution and rasterized control boundaries.
 * Relative luminance is evaluated on opaque sRGB, without rounding ratios. */
#define main desktop_entry
#include "../engine/desktop/main.c"
#undef main
#include <math.h>

struct measurements {
    double text, controls;
    unsigned failed;
    guint palette, accent, scale;
    gboolean compact;
};

static double linear(double x)
{
    return x <= .04045 ? x / 12.92 : pow((x + .055) / 1.055, 2.4);
}

static double luminance(GdkRGBA c)
{
    return .2126 * linear(c.red) + .7152 * linear(c.green) + .0722 * linear(c.blue);
}

static double contrast(GdkRGBA a, GdkRGBA b)
{
    double x = luminance(a), y = luminance(b);
    return (MAX(x, y) + .05) / (MIN(x, y) + .05);
}

static void check(struct measurements *m, const char *role, const char *surface, double value,
                  gboolean text)
{
    double *minimum = text ? &m->text : &m->controls;
    *minimum = MIN(*minimum, value);
    if (value < (text ? 4.5 : 3.)) {
        g_printerr("palette %u accent %u at %u%% (%s)   %s on %s   %.3f\n", m->palette, m->accent,
                   m->scale, m->compact ? "compact" : "normal", role, surface, value);
        ++m->failed;
    }
}

static void parse_error(GtkCssProvider *provider, GtkCssSection *section, GError *err,
                        gpointer data)
{
    (void)provider;
    (void)section;
    (void)data;
    g_error("Invalid palette CSS   %s", err->message);
}

G_GNUC_BEGIN_IGNORE_DEPRECATIONS

static GdkRGBA named(GtkWidget *w, const char *name)
{
    GdkRGBA color;
    g_assert_true(gtk_style_context_lookup_color(gtk_widget_get_style_context(w), name, &color));
    return color;
}

static GdkRGBA ink(GtkWidget *w)
{
    GdkRGBA color;
    gtk_style_context_get_color(gtk_widget_get_style_context(w), &color);
    return color;
}

enum layer { fill, frame, focus };

static GdkRGBA paint(GtkWidget *w, enum layer layer, GdkRGBA base)
{
    GtkStyleContext *context = gtk_widget_get_style_context(w);
    GtkSnapshot *snapshot = gtk_snapshot_new();
    if (layer == fill) {
        gtk_snapshot_render_background(snapshot, context, 8, 8, 48, 32);
    } else if (layer == frame) {
        gtk_snapshot_render_frame(snapshot, context, 8, 8, 48, 32);
    } else {
        gtk_snapshot_render_focus(snapshot, context, 8, 8, 48, 32);
    }
    g_autoptr(GskRenderNode) node = gtk_snapshot_free_to_node(snapshot);
    if (!node) {
        return base;
    }
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 48);
    cairo_t *cr = cairo_create(surface);
    gdk_cairo_set_source_rgba(cr, &base);
    cairo_paint(cr);
    gsk_render_node_draw(node, cr);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    unsigned char *data = cairo_image_surface_get_data(surface);
    guint32 *pixels = (guint32 *)(data + 24 * cairo_image_surface_get_stride(surface));
    GdkRGBA result = base;
    int first = layer == fill ? 32 : layer == frame ? 8 : 0;
    for (int x = first; x < (layer == focus ? 16 : first + 1); ++x) {
        guint32 value = pixels[x];
        GdkRGBA sample = {((value >> 16) & 255) / 255., ((value >> 8) & 255) / 255.,
                          (value & 255) / 255., 1};
        if (contrast(sample, base) > contrast(result, base)) {
            result = sample;
        }
    }
    cairo_surface_destroy(surface);
    return result;
}

G_GNUC_END_IGNORE_DEPRECATIONS

static void run(GtkWidget *box, struct measurements *m)
{
    const char *surfaces[] = {"bg", "surf", "tab", "panel", "hover"};
    const char *roles[] = {NULL, "small", "sub", "gold", "mint", "accent", "link"};
    for (guint i = 0; i < G_N_ELEMENTS(roles); ++i) {
        GtkWidget *w =
            i == 6 ? action(box, "Link", roles[i], NULL, NULL) : caption(box, roles[i], "Text");
        for (guint j = 0; j < G_N_ELEMENTS(surfaces); ++j) {
            check(m, roles[i] ? roles[i] : "body", surfaces[j],
                  contrast(ink(w), named(box, surfaces[j])), TRUE);
        }
    }
    /* A desktop theme may supply black ink on a list even when the
     * surrounding window uses light text. Exercise the real row cascade. */
    GtkWidget *shortcuts = put(box, gtk_list_box_new(), "command-list");
    GtkListBox *list = GTK_LIST_BOX(shortcuts);
    GtkWidget *band = row(NULL, 4);
    gtk_widget_add_css_class(band, "band");
    GtkWidget *title = caption(band, "strong", "Find files");
    gtk_list_box_append(list, band);
    check(m, "shortcut", "row", contrast(ink(title), named(box, "surf")), TRUE);
    gtk_list_box_select_row(list, gtk_list_box_get_row_at_index(list, 0));
    check(m, "shortcut", "selected", contrast(ink(title), named(box, "hover")), TRUE);
    GtkWidget *paths = put(box, gtk_list_view_new(NULL, NULL), "path-list");
    check(m, "path", "list", contrast(ink(paths), named(box, "bg")), TRUE);
    GtkWidget *brand = caption(box, "brandbar", "Project");
    check(m, "brand", "fill", contrast(ink(brand), paint(brand, fill, named(box, "panel"))), TRUE);
    const char *actions[] = {"link", "gold", "border", "primary"};
    for (guint i = 0; i < G_N_ELEMENTS(actions); ++i) {
        GtkWidget *w = action(box, "Action", actions[i], NULL, NULL);
        gtk_widget_set_state_flags(w, GTK_STATE_FLAG_PRELIGHT, FALSE);
        GdkRGBA over = paint(w, fill, named(box, "surf"));
        check(m, actions[i], "hover", contrast(ink(w), over), TRUE);
        gtk_widget_set_sensitive(w, FALSE);
        check(m, actions[i], "disabled", contrast(ink(w), paint(w, fill, named(box, "surf"))),
              TRUE);
    }
    GdkRGBA tab = named(box, "tab"), blue = named(box, "blue");
    check(m, "selection", "highlight", contrast(tab, blue), TRUE);
    check(m, "progress", "track", contrast(tab, named(box, "mint")), FALSE);
    for (guint i = 0; i < 4; ++i) {
        const char *role = i == 0 ? "entry" : i == 1 ? "border" : "primary";
        GtkWidget *w = i ? action(box, "Button", role, NULL, NULL) : input(box, "Text", "");
        if (i == 3) {
            gtk_widget_set_state_flags(w, GTK_STATE_FLAG_PRELIGHT, FALSE);
        }
        GdkRGBA background = paint(w, fill, named(box, "surf"));
        check(m, role, i == 3 ? "hover" : "fill", contrast(ink(w), background), TRUE);
        GdkRGBA boundary = paint(w, frame, background);
        for (guint j = 0; j < G_N_ELEMENTS(surfaces); ++j) {
            GdkRGBA outside = named(box, surfaces[j]);
            check(m, role, surfaces[j],
                  MAX(contrast(boundary, outside), contrast(background, outside)), FALSE);
        }
        gtk_widget_set_state_flags(
            w, GTK_STATE_FLAG_FOCUS_VISIBLE | GTK_STATE_FLAG_FOCUSED | GTK_STATE_FLAG_FOCUS_WITHIN,
            FALSE);
        GdkRGBA ring = paint(w, focus, background);
        check(m, "focus", role, contrast(ring, background), FALSE);
        check(m, "focused text", role, contrast(ink(w), background), TRUE);
    }
    clear_box(box);
}

int main(void)
{
    gtk_init();
    g_object_set(gtk_settings_get_default(), "gtk-enable-animations", FALSE, NULL);
    struct desk d = {.style = gtk_css_provider_new()};
    g_signal_connect(d.style, "parsing-error", G_CALLBACK(parse_error), NULL);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                               GTK_STYLE_PROVIDER(d.style),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    unsigned failed = 0;
    for (d.palette = 0; d.palette < CC_PRESET_COUNT; ++d.palette) {
        struct measurements m = {.palette = d.palette, .text = 21, .controls = 21};
        for (d.accent = 0; d.accent <= 4; ++d.accent) {
            m.accent = d.accent;
            for (d.scale = 50; d.scale <= 400; d.scale += 50) {
                m.scale = d.scale;
                for (int compact = 0; compact < 2; ++compact) {
                    m.compact = d.compact = compact;
                    theme(&d);
                    d.window = gtk_window_new();
                    gtk_widget_add_css_class(d.window, "cc");
                    GtkWidget *box = column(NULL, 4);
                    gtk_window_set_child(GTK_WINDOW(d.window), box);
                    run(box, &m);
                    gtk_window_destroy(GTK_WINDOW(d.window));
                    d.window = NULL;
                }
            }
        }
        g_print("palette %u   minimum text %.3f   controls %.3f\n", d.palette, m.text, m.controls);
        failed += m.failed;
    }
    g_object_unref(d.style);
    return failed != 0;
}
