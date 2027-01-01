#include "scan_meter.h"
#include <math.h>

/* One persistent layout per tab. Long names and growing file counts
 * ellipsize inside their own cells without resizing adjacent controls. */
struct meter {
    GtkWidget *status, *details, *discovered, *completed, *percent, *current, *overall;
    GtkWidget *processed, *total, *byte_percent, *scan_eta, *bytes;
    GtkWidget *path, *size, *read, *rate, *eta, *file;
    GtkWidget *unverified, *reused, *retries, *partial;
};

static GtkWidget *value(GtkWidget *line, const char *name)
{
    GtkWidget *cell = stretch(column(line, 2));
    caption(cell, "small", "%s", name);
    GtkWidget *text = caption(cell, "mono", "—");
    cc_control_name(text, name);
    return text;
}

static GtkWidget *cells(GtkWidget *box)
{
    GtkWidget *line = row(box, 10);
    gtk_box_set_homogeneous(GTK_BOX(line), TRUE);
    return line;
}

static GtkWidget *bar(GtkWidget *box, const char *name)
{
    GtkWidget *widget = put(box, gtk_progress_bar_new(), NULL);
    cc_control_name(widget, name);
    return widget;
}

GtkWidget *cc_scan_meter(GtkWidget *parent)
{
    GtkWidget *box = column(parent, 8);
    gtk_widget_add_css_class(box, "card");
    struct meter *m = g_new0(struct meter, 1);
    g_object_set_data_full(G_OBJECT(box), "scan-meter", m, g_free);
    m->status = caption(box, "mint", "Preparing scan");
    GtkWidget *details = m->details = column(box, 8);
    GtkWidget *line = cells(details);
    m->discovered = value(line, "Files discovered");
    m->completed = value(line, "Scanned / total");
    m->current = value(line, "Current file");
    m->percent = value(line, "Overall progress");
    m->overall = bar(details, "Files scanned");
    line = cells(details);
    m->processed = value(line, "Logical bytes covered");
    m->total = value(line, "Logical size");
    m->byte_percent = value(line, "Byte progress");
    m->scan_eta = value(line, "Scan ETA");
    gtk_widget_set_tooltip_text(gtk_widget_get_prev_sibling(m->processed),
                                "Includes reused and unverified paths, plus the current read");
    gtk_widget_set_tooltip_text(gtk_widget_get_prev_sibling(m->scan_eta),
                                "Estimated time left to scan files, before inventory checks");
    m->bytes = bar(details, "Logical bytes covered");
    m->path = caption(details, "mono", "—");
    gtk_label_set_ellipsize(GTK_LABEL(m->path), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_selectable(GTK_LABEL(m->path), TRUE);
    cc_control_name(m->path, "Current path");
    line = cells(details);
    m->size = value(line, "File size");
    m->read = value(line, "Data read");
    line = cells(details);
    m->rate = value(line, "Read speed");
    m->eta = value(line, "File ETA");
    m->file = bar(details, "Current file data read");
    line = cells(details);
    m->unverified = value(line, "Unverified");
    m->reused = value(line, "Reused");
    m->retries = value(line, "Retries");
    m->partial = value(line, "Partial metadata");
    return box;
}

static void set(GtkWidget *text, const char *value_text)
{
    if (strcmp(gtk_label_get_text(GTK_LABEL(text)), value_text)) {
        gtk_label_set_text(GTK_LABEL(text), value_text);
        gtk_widget_set_tooltip_text(text, value_text);
    }
}

static void number(GtkWidget *text, guint64 count)
{
    g_autofree char *value_text = g_strdup_printf("%" G_GUINT64_FORMAT, count);
    set(text, value_text);
}

static void amount(GtkWidget *text, guint64 bytes)
{
    g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *exact = g_strdup_printf("%" G_GUINT64_FORMAT " bytes", bytes);
    set(text, size);
    gtk_widget_set_tooltip_text(text, exact);
}

static void duration(GtkWidget *text, double remaining)
{
    if (!(remaining > 0)) {
        set(text, "—");
        return;
    }
    guint64 seconds = (guint64)MIN(ceil(remaining), 1e18);
    g_autofree char *eta = g_strdup_printf("%02" G_GUINT64_FORMAT ":%02u:%02u",
                                          seconds / 3600, (guint)(seconds / 60 % 60),
                                          (guint)(seconds % 60));
    set(text, eta);
}

/* Never round an incomplete scan to 100%. The final count comes from the
 * scanner after the authoritative traversal, even if discovery failed. */
static double percent(const struct cc_scan_progress *s, guint64 completed, guint64 total)
{
    if (s->phase == CC_SCAN_VERIFY || (total && completed == total))
        return 100;
    return total ? MIN(99.9, 100.0 * completed / total) : 0;
}

char *cc_scan_status(const struct cc_scan_progress *s)
{
    /* The same text is used on the narrow Sources rail and in the footer.
     * Keep the changing value visible even when the tail is ellipsized. */
    if (s->phase == CC_SCAN_DISCOVER)
        return g_strdup_printf("%" G_GUINT64_FORMAT " files found", (guint64)s->discovered);
    if (!s->total_known)
        return g_strdup_printf("%" G_GUINT64_FORMAT " files scanned", (guint64)s->completed);
    if (s->phase == CC_SCAN_VERIFY)
        return g_strdup_printf("Checking inventory  ·  %" G_GUINT64_FORMAT " files",
                               (guint64)s->completed);
    return g_strdup_printf("%.1f%%  ·  %" G_GUINT64_FORMAT " / %" G_GUINT64_FORMAT " files",
                           percent(s, s->completed, s->discovered), (guint64)s->completed,
                           (guint64)s->discovered);
}

void cc_scan_meter_update(GtkWidget *box, const struct cc_scan_progress *s,
                          const char *status, gboolean stopping)
{
    struct meter *m = g_object_get_data(G_OBJECT(box), "scan-meter");
    static const char *const phases[] = {"Preparing scan", "Discovering files", "Scanning",
                                         "Reading file", "Scanned file", "Reused verified digest",
                                         "Pending verification", "Checking inventory"};
    const char *phase = !s->phase && status ? status : phases[s->phase];
    set(m->status, stopping ? "Stopping scan…" : phase);
    gtk_widget_set_visible(m->details, s->phase != CC_SCAN_IDLE);
    if (s->phase == CC_SCAN_DISCOVER || s->total_known)
        number(m->discovered, s->discovered);
    else
        set(m->discovered, "—");
    double file_progress = 0;
    if (s->total_known) {
        file_progress = percent(s, s->completed, s->discovered);
        g_autofree char *totals = g_strdup_printf("%" G_GUINT64_FORMAT " / %" G_GUINT64_FORMAT,
                                                (guint64)s->completed, (guint64)s->discovered);
        g_autofree char *percentage = g_strdup_printf("%.1f%%", file_progress);
        set(m->completed, totals);
        set(m->percent, percentage);
    } else {
        g_autofree char *totals = g_strdup_printf("%" G_GUINT64_FORMAT " / —", (guint64)s->completed);
        set(m->completed, totals);
        set(m->percent, "—");
    }
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m->overall), file_progress / 100);
    amount(m->processed, s->processed_bytes);
    double bytes = 0;
    if (s->bytes_known) {
        amount(m->total, s->total_bytes);
        bytes = percent(s, s->processed_bytes, s->total_bytes);
        g_autofree char *percentage = g_strdup_printf("%.1f%%", bytes);
        set(m->byte_percent, percentage);
    } else {
        set(m->total, "—");
        set(m->byte_percent, "—");
    }
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m->bytes), bytes / 100);
    duration(m->scan_eta, s->bytes_known && !stopping && s->phase != CC_SCAN_VERIFY
                              ? s->scan_eta : -1);
    g_autofree char *path = s->path && *s->path ? cc_display_path(s->path) : NULL;
    set(m->path, path ? path : "—");
    gboolean file = s->phase >= CC_SCAN_READ && s->phase <= CC_SCAN_PENDING;
    if (file) {
        number(m->current, s->completed + (s->phase == CC_SCAN_READ));
        amount(m->size, s->size);
        amount(m->read, s->bytes_read);
    } else {
        set(m->current, "—");
        set(m->size, "—");
        set(m->read, "—");
    }
    double fraction = file && s->size ? MIN(1., (double)s->bytes_read / s->size) : 0;
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m->file), fraction);
    if (file && s->bytes_per_second > 0) {
        g_autofree char *speed = g_format_size_full((guint64)MIN(s->bytes_per_second, 1e18),
                                                  G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *rate = g_strdup_printf("%s/s", speed);
        set(m->rate, rate);
    } else {
        set(m->rate, "—");
    }
    duration(m->eta, s->phase == CC_SCAN_READ && !stopping ? s->file_eta : -1);
    number(m->unverified, s->unverified);
    number(m->reused, s->reused);
    number(m->retries, s->retries);
    number(m->partial, s->metadata_partial);
}
