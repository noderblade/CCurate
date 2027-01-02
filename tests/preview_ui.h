/* Included by desktop_jobs.c. Use the same live-file request and sandboxed
 * helper as Preview. Additional fixtures stay outside both source roots. */
#include "ccurate/inspection.h"
#include <cairo-pdf.h>

static void check_archive_decoder_undo(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *panel = g_object_get_data(G_OBJECT(p->box), "preview-panel");
    GtkExpander *index = g_object_get_data(G_OBJECT(p->box), "archive-index");
    g_assert_nonnull(g_object_get_data(G_OBJECT(panel), "decoder"));
    gtk_expander_set_expanded(index, FALSE);
    close_tab(NULL, p);
    g_assert_null(gtk_widget_get_root(p->box));
    while (g_object_get_data(G_OBJECT(panel), "decoder"))
        pump("closed Archive preview");
    g_assert_nonnull(gtk_widget_get_first_child(panel));
    g_assert_null(find_widget(panel, "Reading preview…", FALSE));
    undo_layout(d);
    g_assert_true(current(d, main_group) == p);
    g_assert_true(g_object_get_data(G_OBJECT(p->box), "preview-panel") == panel);
    gtk_expander_set_expanded(index, TRUE);
    g_assert_nonnull(gtk_widget_get_root(panel));
}

static void check_rendered_color(GtkWidget *panel, int red, int green, int blue)
{
    GtkWidget *picture = gtk_widget_get_first_child(panel);
    while (picture && !GTK_IS_PICTURE(picture))
        picture = gtk_widget_get_next_sibling(picture);
    g_assert_nonnull(picture);
    GdkPaintable *paintable = gtk_picture_get_paintable(GTK_PICTURE(picture));
    g_assert_true(GDK_IS_TEXTURE(paintable));
    GdkTexture *texture = GDK_TEXTURE(paintable);
    int w = gdk_texture_get_width(texture), h = gdk_texture_get_height(texture);
    g_assert_cmpint(w, >, 0);
    g_assert_cmpint(h, >, 0);
    g_assert_cmpint(MAX(w, h), <=, 1024);
    /* gdk_texture_download gives native-endian, premultiplied ARGB32. */
    g_autofree guint32 *pixels = g_new(guint32, w * h);
    gdk_texture_download(texture, (guchar *)pixels, w * 4);
    guint32 color = pixels[w * (h / 2) + w / 2];
    g_assert_cmphex(color, ==, 0xff000000u | (red << 16) | (green << 8) | blue);
}

static void check_preview_diagnostics(struct desk *d)
{
    char **second = g_ptr_array_index(d->sources, 1);
    replace(&d->selected_id, second[uuid]);
    replace(&d->selected, "alias");
    struct page *p = show(d, preview, NULL, lower_group);
    /* Undo retains the widget. Close at each asynchronous stage and
     * verify that the same selection resumes after the tab is restored. */
    g_assert_nonnull(g_object_get_data(G_OBJECT(p->box), "pending-read"));
    close_tab(NULL, p);
    undo_layout(d);
    g_assert_true(current(d, lower_group) == p);
    await_widget(p, "Checking the live file…", FALSE);
    GtkWidget *checking = g_object_get_data(G_OBJECT(p->box), "preview-panel");
    g_assert_nonnull(g_object_get_data(G_OBJECT(checking), "pending-read"));
    close_tab(NULL, p);
    undo_layout(d);
    g_assert_true(current(d, lower_group) == p);
    await_widget(p, "Reading preview…", FALSE);
    GtkWidget *active = g_object_get_data(G_OBJECT(p->box), "preview-panel");
    GSubprocess *child = g_object_get_data(G_OBJECT(active), "decoder");
    g_assert_nonnull(child);
    g_autoptr(GCancellable) io = g_object_ref(g_object_get_data(G_OBJECT(child), "preview-io"));
    close_tab(NULL, p);
    g_assert_true(g_cancellable_is_cancelled(io));
    undo_layout(d);
    g_assert_true(current(d, lower_group) == p);
    g_assert_cmpstr(p->selection, ==, "alias");
    g_assert_cmpstr(p->path, ==, second[uuid]);
    g_assert_cmpstr(d->selected, ==, "alias");
    GtkWidget *notice = await_widget(p, "Decoder exit    1", FALSE);
    const char *why = gtk_label_get_text(GTK_LABEL(notice));
    g_assert_nonnull(strstr(why, "binary file"));
    g_assert_nonnull(strstr(why, "Elapsed    "));
    g_assert_nonnull(strstr(why, "/alias"));
    g_assert_nonnull(strstr(why, "ccurate-media"));
    g_assert_true(gtk_label_get_selectable(GTK_LABEL(notice)));
    g_assert_true(gtk_label_get_wrap(GTK_LABEL(notice)));
    g_assert_cmpint(gtk_label_get_ellipsize(GTK_LABEL(notice)), ==, PANGO_ELLIPSIZE_NONE);
    GtkWidget *panel = g_object_get_data(G_OBJECT(p->box), "preview-panel");

    g_autofree char *dir = g_dir_make_tmp("ccurate-preview-XXXXXX", NULL);
    g_assert_nonnull(dir);
    g_autofree char *broken = g_build_filename(dir, "malformed.jpg", NULL);
    g_autofree char *image = g_build_filename(dir, "grayscale.jpg", NULL);
    g_autofree char *missing = g_build_filename(dir, "ccurate", NULL);
    g_assert_true(g_file_set_contents(broken, "\xff\xd8\xff\xd9", 4, NULL));
    gsize length;
    g_autofree guchar *data = g_base64_decode(
        "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwg"
        "JC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/wAALCAAIABABAREA/8QAFAABAAAAAAAAAAAAAAAA"
        "AAAAAP/EABQQAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQEAAD8AD//Z", &length);
    g_assert_true(g_file_set_contents(image, (const char *)data, length, NULL));
    const struct cc_inspection *previous = d->inspection_reply;
    struct cc_inspection fixture = {.live_path = broken};
    d->inspection_reply = &fixture;
    cc_decode_file(d, p, FALSE);
    d->inspection_reply = previous;
    notice = await_widget(p, "Decoder exit    1", FALSE);
    why = gtk_label_get_text(GTK_LABEL(notice));
    g_assert_nonnull(strstr(why, "JPEG / libjpeg"));
    g_assert_nonnull(strstr(why, "malformed.jpg"));

    char *cli = d->cli;
    d->cli = missing;
    d->inspection_reply = &fixture;
    cc_decode_file(d, p, FALSE);
    d->cli = cli;
    g_assert_nonnull(find_widget(panel, "Cannot start decoder", FALSE));
    /* Replace an active failure before its callback runs. The new image must win. */
    cc_decode_file(d, p, FALSE);
    fixture.live_path = image;
    cc_decode_file(d, p, FALSE);
    d->inspection_reply = previous;
    await_widget(p, "Original    16 × 8 px", FALSE);
    g_assert_null(find_widget(panel, "Preview unavailable", FALSE));
    GtkWidget *picture = gtk_widget_get_first_child(panel);
    g_assert_true(GTK_IS_PICTURE(picture));
    GdkPaintable *pixels = gtk_picture_get_paintable(GTK_PICTURE(picture));
    g_assert_cmpint(gdk_paintable_get_intrinsic_width(pixels), ==, 1024);
    g_assert_cmpint(gdk_paintable_get_intrinsic_height(pixels), ==, 512);
    check_rendered_color(panel, 128, 128, 128);

    g_autofree char *png = g_build_filename(dir, "sample.png", NULL);
    g_autofree char *pdf = g_build_filename(dir, "pages.pdf", NULL);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 127, 79);
    cairo_t *cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 0, 0, 1);
    cairo_paint(cr);
    cairo_destroy(cr);
    g_assert_cmpint(cairo_surface_write_to_png(surface, png), ==, CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(surface);
    fixture.live_path = png;
    d->inspection_reply = &fixture;
    cc_decode_file(d, p, FALSE);
    d->inspection_reply = previous;
    await_widget(p, "Original    127 × 79 px", FALSE);
    check_rendered_color(panel, 0, 0, 255);

    surface = cairo_pdf_surface_create(pdf, 96, 96);
    cr = cairo_create(surface);
    for (int i = 0; i < 2; ++i) {
        cairo_set_source_rgb(cr, 1 - i, i, 0);
        cairo_paint(cr);
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_finish(surface);
    g_assert_cmpint(cairo_surface_status(surface), ==, CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(surface);
    fixture.live_path = pdf;
    for (unsigned i = 0; i < 2; ++i) {
        p->media_position = i;
        d->inspection_reply = &fixture;
        cc_decode_file(d, p, FALSE);
        d->inspection_reply = previous;
        await_widget(p, i ? "2 / 2" : "1 / 2", FALSE);
        check_rendered_color(panel, i ? 0 : 255, i ? 255 : 0, 0);
    }
    close_tab(NULL, p);
    g_assert_cmpint(remove(png), ==, 0);
    g_assert_cmpint(remove(pdf), ==, 0);
    g_assert_cmpint(remove(image), ==, 0);
    g_assert_cmpint(remove(broken), ==, 0);
    g_assert_cmpint(rmdir(dir), ==, 0);
    g_print("GTK JPEG, PNG and two PDF pages, decoder diagnostics and superseded requests passed.\n");
}
