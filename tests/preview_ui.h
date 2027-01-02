/* Included by desktop_jobs.c. Use the same live-file request and sandboxed
 * helper as Preview. Additional fixtures stay outside both source roots. */
#include "ccurate/inspection.h"

static void check_preview_diagnostics(struct desk *d)
{
    char **second = g_ptr_array_index(d->sources, 1);
    replace(&d->selected_id, second[uuid]);
    replace(&d->selected, "alias");
    struct page *p = show(d, preview, NULL, lower_group);
    GtkWidget *notice = await_widget(p, "Decoder exit    1", FALSE);
    const char *why = gtk_label_get_text(GTK_LABEL(notice));
    g_assert_nonnull(strstr(why, "binary file"));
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
    close_tab(NULL, p);
    g_assert_cmpint(remove(image), ==, 0);
    g_assert_cmpint(remove(broken), ==, 0);
    g_assert_cmpint(rmdir(dir), ==, 0);
    g_print("GTK JPEG rendering, decoder diagnostics and superseded requests passed.\n");
}
