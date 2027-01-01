#include "icons.h"

/* Keep the same silhouettes in the rail, Explorer and command palette, even
 * on hosts whose icon theme lacks a specific symbol for these operations. */
enum symbol { bars, pie, capacity_meter, tags, decisions, comparison };

static void draw_symbol(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    GdkRGBA color;
    gtk_widget_get_color(GTK_WIDGET(area), &color);
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_translate(cr, width / 2., height / 2.);
    double unit = MIN(width, height) / 16.;
    cairo_scale(cr, unit, unit);
    cairo_set_line_width(cr, 2);
    switch (GPOINTER_TO_UINT(data)) {
    case bars:
        cairo_rectangle(cr, -6, 0, 3, 6);
        cairo_rectangle(cr, -1, -6, 3, 12);
        cairo_rectangle(cr, 4, -3, 3, 9);
        cairo_fill(cr);
        break;
    case pie:
        cairo_move_to(cr, -1, 1);
        cairo_arc(cr, -1, 1, 6, 0, 1.5 * G_PI);
        cairo_close_path(cr);
        cairo_move_to(cr, 1, -1);
        cairo_arc(cr, 1, -1, 6, -G_PI_2, 0);
        cairo_close_path(cr);
        cairo_fill(cr);
        break;
    case capacity_meter:
        cairo_rectangle(cr, -7, -4, 14, 8);
        cairo_stroke(cr);
        cairo_rectangle(cr, -5, -2, 6, 4);
        cairo_fill(cr);
        break;
    case tags:
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_move_to(cr, -7, -7);
        cairo_line_to(cr, 0, -7);
        cairo_line_to(cr, 7, 0);
        cairo_line_to(cr, 0, 7);
        cairo_line_to(cr, -7, 0);
        cairo_close_path(cr);
        cairo_stroke(cr);
        cairo_arc(cr, -3, -3, 1.5, 0, 2 * G_PI);
        cairo_fill(cr);
        break;
    case decisions:
        cairo_rectangle(cr, -6, -6, 12, 12);
        cairo_move_to(cr, -3.5, 0);
        cairo_line_to(cr, -1, 2.5);
        cairo_line_to(cr, 3.5, -2.5);
        cairo_stroke(cr);
        break;
    case comparison:
        for (int i = 0; i < 2; ++i) {
            cairo_move_to(cr, -7, -3);
            cairo_line_to(cr, 6, -3);
            cairo_move_to(cr, 3, -6.5);
            cairo_line_to(cr, 6.5, -3);
            cairo_line_to(cr, 3, .5);
            cairo_stroke(cr);
            cairo_rotate(cr, G_PI);
        }
        break;
    }
}

/* GTK ships these fallback symbols inside the library. A minimal installation
 * should still show the action even if its theme has no exact match. */
static const char *fallback(const char *name)
{
    static const struct {
        const char *icon, *alternative;
    } choices[] = {
        {"document-new", "list-add"},
        {"folder-open", "document-open"},
        {"document-properties", "dialog-information"},
        {"document-revert", "view-refresh"},
        {"document-send", "document-save-as"},
        {"document-print-preview", "view-reveal"},
        {"preferences-desktop-appearance", "color-select"},
        {"preferences-desktop-font", "text-x-generic"},
        {"preferences-system-search", "edit-find"},
        {"utilities-terminal", "text-x-generic"},
        {"view-pin", "bookmark-new"},
        {"view-sort-ascending", "go-up"},
        {"view-sort-descending", "go-down"},
        {"view-dual", "view-grid"},
        {"sidebar-show", "view-list"},
        {"view-list-ordered", "view-list"},
        {"x-office-calendar", "document-open-recent"},
        {"system-help", "dialog-question"},
        {"drive-multidisk", "drive-harddisk"},
        {"edit-undo", "go-previous"},
        {"zoom-fit-best", "window-maximize"},
        {"zoom-original", "window-restore"},
        {"zoom-in", "value-increase"},
        {"go-bottom", "go-down"},
        {"go-jump", "go-next"},
    };
    for (guint i = 0; i < G_N_ELEMENTS(choices); ++i) {
        if (g_str_has_prefix(name, choices[i].icon))
            return choices[i].alternative;
    }
    return "system-run";
}

GtkWidget *cc_icon(const char *name)
{
    static const char *const symbols[] = {
        [bars] = "cc-statistics", [pie] = "cc-usage",           [capacity_meter] = "cc-capacity",
        [tags] = "cc-tags",       [decisions] = "cc-decisions", [comparison] = "cc-compare"};
    GtkWidget *icon = NULL;
    for (guint i = 0; i < G_N_ELEMENTS(symbols); ++i) {
        if (!strcmp(symbols[i], name)) {
            icon = gtk_drawing_area_new();
            gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(icon), 16);
            gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(icon), 16);
            gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(icon), draw_symbol, GUINT_TO_POINTER(i),
                                           NULL);
            break;
        }
    }
    if (!icon) {
        GtkIconTheme *theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
        g_autofree char *alt = NULL;
        if (!gtk_icon_theme_has_icon(theme, name))
            alt = g_strconcat(fallback(name), "-symbolic", NULL);
        icon = gtk_image_new_from_icon_name(alt ? alt : name);
    }
    gtk_widget_set_can_target(icon, FALSE);
    gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
    gtk_accessible_update_state(GTK_ACCESSIBLE(icon), GTK_ACCESSIBLE_STATE_HIDDEN, TRUE, -1);
    return icon;
}
