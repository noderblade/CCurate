#include "../engine/desktop/scan_meter.h"

static void check_scan_meter(void)
{
    GtkWidget *box = g_object_ref_sink(cc_scan_meter(NULL));
    struct cc_scan_progress sample = {.phase = CC_SCAN_DISCOVER, .discovered = 8};
    cc_scan_meter_update(box, &sample, NULL, FALSE);
    g_assert_nonnull(find_widget(box, "Discovering files", FALSE));
    g_assert_nonnull(find_widget(box, "0 / —", FALSE));
    g_autofree char *summary = cc_scan_status(&sample);
    g_assert_null(strchr(summary, '%'));
    sample = (struct cc_scan_progress){.phase = CC_SCAN_READ, .total_known = TRUE,
        .path = "path/file%\t\xff", .discovered = 10, .completed = 4,
        .bytes_known = TRUE, .processed_bytes = 3145728, .total_bytes = 12582912, .scan_eta = 94.2,
        .size = 4194304, .bytes_read = 1048576, .bytes_per_second = 262144, .file_eta = 12};
    cc_scan_meter_update(box, &sample, NULL, FALSE);
    GtkWidget *path = find_widget(box, "path/file%\\x09\\xFF", FALSE);
    g_assert_nonnull(path);
    g_assert_cmpint(gtk_label_get_ellipsize(GTK_LABEL(path)), ==, PANGO_ELLIPSIZE_MIDDLE);
    g_assert_nonnull(find_widget(box, "4 / 10", FALSE));
    g_autofree char *percent = g_strdup_printf("%.1f%%", 40.);
    g_assert_nonnull(find_widget(box, percent, FALSE));
    g_autofree char *compact = cc_scan_status(&sample);
    g_assert_true(g_str_has_prefix(compact, percent));
    g_assert_nonnull(strstr(compact, "4 / 10 files"));
    g_assert_nonnull(find_widget(box, "00:00:12", FALSE));
    g_assert_nonnull(find_widget(box, "00:01:35", FALSE));
    g_autofree char *by_bytes = g_strdup_printf("%.1f%%", 25.);
    g_assert_nonnull(find_widget(box, by_bytes, FALSE));
    GtkWidget *covered = find_widget(box, "Logical bytes covered", FALSE);
    g_assert_nonnull(covered);
    GtkWidget *logical_value = gtk_widget_get_next_sibling(covered);
    g_assert_cmpstr(gtk_widget_get_tooltip_text(logical_value), ==, "3145728 bytes");
    GtkWidget *bytes_bar = gtk_widget_get_next_sibling(gtk_widget_get_parent(
        gtk_widget_get_parent(covered)));
    g_assert_true(GTK_IS_PROGRESS_BAR(bytes_bar));
    g_assert_cmpfloat(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(bytes_bar)), ==, .25);
    GtkWidget *slot = find_widget(box, "File size", FALSE);
    g_assert_nonnull(slot);
    GtkWidget *size = gtk_widget_get_next_sibling(slot);
    g_assert_cmpstr(gtk_widget_get_tooltip_text(size), ==, "4194304 bytes");
    GtkWidget *amount = gtk_widget_get_next_sibling(find_widget(box, "Data read", FALSE));
    g_assert_cmpstr(gtk_widget_get_tooltip_text(amount), ==, "1048576 bytes");
    GtkWidget *size_line = gtk_widget_get_parent(gtk_widget_get_parent(size));
    GtkWidget *time_line = gtk_widget_get_next_sibling(size_line);
    g_assert_true(gtk_widget_get_next_sibling(path) == size_line);
    g_assert_nonnull(find_widget(time_line, "File ETA", FALSE));
    g_assert_nonnull(find_widget(time_line, "Read speed", FALSE));
    cc_scan_meter_update(box, &sample, NULL, TRUE);
    g_assert_null(find_widget(box, "00:00:12", FALSE));
    g_assert_null(find_widget(box, "00:01:35", FALSE));
    sample.bytes_known = FALSE;
    cc_scan_meter_update(box, &sample, NULL, FALSE);
    g_assert_nonnull(find_widget(box, percent, FALSE));
    g_assert_null(find_widget(box, by_bytes, FALSE));
    g_assert_null(find_widget(box, "00:01:35", FALSE));
    g_assert_cmpfloat(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(bytes_bar)), ==, 0);
    sample.path = "next";
    sample.total_known = FALSE;
    sample.file_eta = -1;
    sample.bytes_read = 0;
    cc_scan_meter_update(box, &sample, NULL, FALSE);
    g_assert_true(path == find_widget(box, "next", FALSE));
    g_assert_true(slot == find_widget(box, "File size", FALSE));
    g_assert_nonnull(find_widget(box, "4 / —", FALSE));
    g_assert_null(find_widget(box, percent, FALSE));
    g_assert_null(find_widget(box, "00:00:12", FALSE));
    sample = (struct cc_scan_progress){.phase = CC_SCAN_VERIFY, .total_known = TRUE,
                                       .bytes_known = TRUE};
    cc_scan_meter_update(box, &sample, NULL, FALSE);
    g_assert_cmpfloat(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(bytes_bar)), ==, 1);
    g_assert_nonnull(find_widget(box, "0 / 0", FALSE));
    g_assert_nonnull(find_widget(box, "Checking inventory", FALSE));
    g_object_unref(box);
}
