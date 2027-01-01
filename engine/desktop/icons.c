#include "icons.h"

/* Keep the same silhouettes in the rail, Explorer and command palette, even
 * on hosts whose icon theme lacks a specific symbol for these operations. */
enum symbol {
    bars,
    pie,
    capacity_meter,
    tags,
    decisions,
    comparison,
    directory,
    generic,
    text,
    image,
    audio,
    video,
    archive,
    code,
    sheet,
    book,
    font
};

static const char *const symbols[] = {[bars] = "cc-statistics",
                                      [pie] = "cc-usage",
                                      [capacity_meter] = "cc-capacity",
                                      [tags] = "cc-tags",
                                      [decisions] = "cc-decisions",
                                      [comparison] = "cc-compare",
                                      [directory] = "cc-folder",
                                      [generic] = "cc-file",
                                      [text] = "cc-text",
                                      [image] = "cc-image",
                                      [audio] = "cc-audio",
                                      [video] = "cc-video",
                                      [archive] = "cc-archive",
                                      [code] = "cc-code",
                                      [sheet] = "cc-sheet",
                                      [book] = "cc-book",
                                      [font] = "cc-font"};

const char *cc_file_symbol(const char *path, gboolean folder)
{
    if (folder)
        return symbols[directory];
    /* Treat the raw catalog path as bytes. Dotfiles without an extension
     * and unknown names get a plain page, even on a disconnected source. */
    const char *dot = strrchr(path, '.');
    char suffix[12];
    if (!dot || dot == path || dot[-1] == '/' || !dot[1] || strlen(dot) + 2 > sizeof(suffix))
        return symbols[generic];
    size_t i = 0;
    for (; dot[i]; ++i)
        suffix[i] = g_ascii_tolower(dot[i]);
    suffix[i++] = '.';
    suffix[i] = 0;
    static const char *const groups[] = {
        [text] = ".txt.log.md.markdown.rst.rtf.odt.doc.docx.tex.",
        [image] = ".jpg.jpeg.png.gif.webp.bmp.avif.svg.tif.tiff.heic.heif.raw.nef.arw.cr2.dng.",
        [audio] = ".mp3.flac.wav.aac.ogg.m4a.opus.oga.aiff.wma.mid.",
        [video] = ".mp4.mkv.mov.avi.webm.m4v.ogv.mpeg.mpg.wmv.ts.mts.",
        [archive] = ".7z.zip.tar.gz.tgz.bz2.xz.zst.rar.iso.cab.jar.",
        [code] = ".c.h.cpp.cc.hpp.cs.java.py.rb.rs.go.php.js.jsx.tsx.json.xml.html.css.sh.sql.",
        [sheet] = ".csv.tsv.ods.xls.xlsx.",
        [book] = ".pdf.epub.mobi.djvu.",
        [font] = ".ttf.otf.woff.woff2."};
    for (guint j = text; j < G_N_ELEMENTS(groups); ++j)
        if (strstr(groups[j], suffix))
            return symbols[j];
    return symbols[generic];
}

/* Original, theme-colored outlines on the same grid as the action icons.
 * The rows never have to look up a MIME type or load an icon from disk. */
static void draw_file(cairo_t *cr, enum symbol type)
{
    cairo_set_line_width(cr, 1.5);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    switch (type) {
    case directory:
        cairo_move_to(cr, -7, -5);
        cairo_line_to(cr, -2, -5);
        cairo_line_to(cr, 0, -3);
        cairo_line_to(cr, 7, -3);
        cairo_line_to(cr, 7, 5);
        cairo_line_to(cr, -7, 5);
        cairo_close_path(cr);
        cairo_move_to(cr, -7, -1);
        cairo_line_to(cr, 7, -1);
        break;
    case image:
        cairo_rectangle(cr, -7, -6, 14, 12);
        cairo_move_to(cr, -7, 4);
        cairo_line_to(cr, -3, 0);
        cairo_line_to(cr, 0, 3);
        cairo_line_to(cr, 4, -1);
        cairo_line_to(cr, 7, 2);
        cairo_new_sub_path(cr);
        cairo_arc(cr, 0, -2.5, 1, 0, 2 * G_PI);
        break;
    case audio:
        cairo_move_to(cr, -2, 4);
        cairo_line_to(cr, -2, -4);
        cairo_line_to(cr, 6, -6);
        cairo_line_to(cr, 6, 2);
        cairo_stroke(cr);
        cairo_arc(cr, -4, 4, 2.5, 0, 2 * G_PI);
        cairo_new_sub_path(cr);
        cairo_arc(cr, 4, 2, 2.5, 0, 2 * G_PI);
        cairo_fill(cr);
        break;
    case video:
        cairo_rectangle(cr, -7, -6, 14, 12);
        cairo_stroke(cr);
        cairo_move_to(cr, -2, -3.5);
        cairo_line_to(cr, 4, 0);
        cairo_line_to(cr, -2, 3.5);
        cairo_fill(cr);
        break;
    case archive:
        cairo_rectangle(cr, -6, -6, 12, 12);
        for (int j = 0; j < 5; ++j) {
            cairo_move_to(cr, 0, -6 + 2 * j);
            cairo_rel_line_to(cr, j % 2 ? 2 : -2, 0);
        }
        cairo_rectangle(cr, -1.5, 2, 3, 3);
        break;
    case code:
        cairo_move_to(cr, -4, -3);
        cairo_line_to(cr, -7, 0);
        cairo_line_to(cr, -4, 3);
        cairo_move_to(cr, 4, -3);
        cairo_line_to(cr, 7, 0);
        cairo_line_to(cr, 4, 3);
        cairo_move_to(cr, 2, -6);
        cairo_line_to(cr, -2, 6);
        break;
    case sheet:
        cairo_rectangle(cr, -6, -6, 12, 12);
        cairo_move_to(cr, -6, -2);
        cairo_line_to(cr, 6, -2);
        cairo_move_to(cr, -6, 2);
        cairo_line_to(cr, 6, 2);
        cairo_move_to(cr, -2, -2);
        cairo_line_to(cr, -2, 6);
        break;
    case book:
        cairo_rectangle(cr, -5, -6, 10, 12);
        cairo_move_to(cr, -5, 3);
        cairo_line_to(cr, 5, 3);
        cairo_move_to(cr, -2, -6);
        cairo_line_to(cr, -2, 0);
        cairo_line_to(cr, 0, -2);
        cairo_line_to(cr, 2, 0);
        cairo_line_to(cr, 2, -6);
        break;
    case font:
        cairo_move_to(cr, -6, 6);
        cairo_line_to(cr, 0, -6);
        cairo_line_to(cr, 6, 6);
        cairo_move_to(cr, -4, 2);
        cairo_line_to(cr, 4, 2);
        break;
    default:
        cairo_move_to(cr, -5, -7);
        cairo_line_to(cr, 1, -7);
        cairo_line_to(cr, 5, -3);
        cairo_line_to(cr, 5, 7);
        cairo_line_to(cr, -5, 7);
        cairo_close_path(cr);
        cairo_move_to(cr, 1, -7);
        cairo_line_to(cr, 1, -3);
        cairo_line_to(cr, 5, -3);
        if (type == text) {
            cairo_move_to(cr, -2, 0);
            cairo_line_to(cr, 2, 0);
            cairo_move_to(cr, -2, 3);
            cairo_line_to(cr, 2, 3);
        }
    }
    cairo_stroke(cr);
}

static void draw_symbol(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    if (width <= 0 || height <= 0)
        return;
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
    default:
        draw_file(cr, GPOINTER_TO_UINT(data));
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

/* Standalone GTK clients also use the vector icons. Give them a natural
 * size without a fixed size request that would prevent zooming out. */
static void default_size(GdkDisplay *display)
{
    if (g_object_get_data(G_OBJECT(display), "cc-icon-defaults"))
        return;
    g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();
    const char *css = ".cc-icon {min-width:16px;min-height:16px;}";
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, css);
#else
    gtk_css_provider_load_from_data(provider, css, -1);
#endif
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider),
                                               GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
    g_object_set_data(G_OBJECT(display), "cc-icon-defaults", GINT_TO_POINTER(1));
}

GtkWidget *cc_icon(const char *name)
{
    GtkWidget *icon = NULL;
    for (guint i = 0; i < G_N_ELEMENTS(symbols); ++i) {
        if (!strcmp(symbols[i], name)) {
            icon = gtk_drawing_area_new();
            default_size(gtk_widget_get_display(icon));
            if (i >= directory) {
                gtk_widget_add_css_class(icon, "file-icon");
                gtk_widget_add_css_class(icon, symbols[i]);
            }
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
    gtk_widget_add_css_class(icon, "cc-icon");
    gtk_widget_set_can_target(icon, FALSE);
    gtk_widget_set_halign(icon, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
    gtk_accessible_update_state(GTK_ACCESSIBLE(icon), GTK_ACCESSIBLE_STATE_HIDDEN, TRUE, -1);
    return icon;
}
