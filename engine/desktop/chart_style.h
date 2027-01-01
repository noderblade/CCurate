#ifndef CC_CHART_STYLE_H
#define CC_CHART_STYLE_H

#include "ui.h"

/* Re-evaluate the preview on each paint. A palette or text size change
 * must not recreate filters, trigger another query or disturb hit-testing. */
struct cc_chart_style {
    GdkRGBA color[n_colors];
    double zoom;
};

static inline double cc_chart_zoom(const struct desk *d)
{
    return (d->scale ? d->scale / 100. : 1.) * (d->ui_size ? d->ui_size / 14. : 1.);
}

static inline void cc_chart_theme(struct cc_chart_style *style, const struct desk *d)
{
    style->zoom = cc_chart_zoom(d);
    for (guint i = 0; i < n_colors; ++i)
        gdk_rgba_parse(style->color + i, cc_palette_color(d, i));
}

static inline GdkRGBA cc_chart_mix(GdkRGBA base, GdkRGBA other, double amount)
{
    return (GdkRGBA){base.red + (other.red - base.red) * amount,
                     base.green + (other.green - base.green) * amount,
                     base.blue + (other.blue - base.blue) * amount, 1};
}

static inline GdkRGBA cc_chart_series(const struct cc_chart_style *style, guint index)
{
    /* The first three entries follow the workspace legend. Derive the
     * secondary series from the same user-selected emphasis colors. */
    const GdkRGBA *c = style->color;
    switch (index % 8) {
    case 0:
        return c[role_mint];
    case 1:
        return c[role_gold];
    case 2:
        return c[role_blue];
    case 3:
        return c[role_rose];
    case 4:
        return cc_chart_mix(c[role_rose], c[role_blue], .5);
    case 5:
        return cc_chart_mix(c[role_mint], c[role_gold], .5);
    case 6:
        return cc_chart_mix(c[role_mint], c[role_blue], .5);
    default:
        return cc_chart_mix(c[role_rose], c[role_gold], .5);
    }
}

/* Clip labels in narrow cells. Pango shapes UTF-8 filenames and resolves
 * fallback glyphs in the same font context as the surrounding widget. */
static inline void cc_chart_label(GtkWidget *canvas, cairo_t *cr, const char *text, double x,
                                  double y, double width, double size)
{
    g_autoptr(PangoLayout) layout = gtk_widget_create_pango_layout(canvas, text);
    PangoContext *context = pango_layout_get_context(layout);
    g_autoptr(PangoFontDescription) font =
        pango_font_description_copy(pango_context_get_font_description(context));
    pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
    pango_font_description_set_weight(font, PANGO_WEIGHT_SEMIBOLD);
    pango_layout_set_font_description(layout, font);
    pango_layout_set_single_paragraph_mode(layout, TRUE);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_width(layout, (int)(MAX(1., width) * PANGO_SCALE));
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    int h;
    pango_layout_get_pixel_size(layout, NULL, &h);
    cairo_move_to(cr, x - width / 2., y - h / 2.);
    pango_cairo_show_layout(cr, layout);
}

#endif
