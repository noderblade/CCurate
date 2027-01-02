#include "ui.h"
#include "confirmation.h"
#include "ccurate/maintenance_reply.h"
#include <inttypes.h>
#include "usage_model.h"

static const char *const categories[CC_DIFF_CATEGORIES] = {
    [CC_DIFF_COVERED] = "Recorded in both",
    [CC_DIFF_NEW_CONTENT] = "New content",
    [CC_DIFF_ARCHIVE_ONLY] = "Only in archive",
    [CC_DIFF_NEW_NAME] = "New origin paths",
    [CC_DIFF_METADATA] = "Changed metadata",
    [CC_DIFF_NEW_MARKER] = "New empty files or folders",
    [CC_DIFF_ARCHIVE_MARKER] = "Recorded empty files or folders outside catalogs",
    [CC_DIFF_UNKNOWN] = "Unverified or uncertain",
    [CC_DIFF_PENDING] = "Pending operations",
    [CC_DIFF_UNCONFIRMED] = "Source content with an unconfirmed copy",
    [CC_DIFF_LIVE_OK] = "Outputs matching recorded bytes and metadata",
    [CC_DIFF_LIVE_ACCESS] = "Missing or inaccessible outputs",
    [CC_DIFF_LIVE_BYTES] = "File bytes or object type not verified",
    [CC_DIFF_LIVE_METADATA] = "Output metadata not verified",
    [CC_DIFF_LIVE_UNSTABLE] = "Outputs replaced during verification"
};

static void bind_difference(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    struct desk *d = data;
    GtkWidget *box = column(NULL, 4);
    gtk_list_item_set_child(item, box);
    const struct cc_archive_difference *entry = cc_difference_item(item);
    if (!entry) {
        caption(box, "gold", "Cannot read comparison row.");
        return;
    }
    GtkWidget *line = row(box, 8);
    char **s = lookup(d, entry->uuid);
    stretch(caption(line, "gold", "%s", categories[entry->category]));
    g_autofree char *size = g_format_size_full(entry->bytes, G_FORMAT_SIZE_IEC_UNITS);
    caption(line, "mono", "%s", size);
    if (s)
        link_view(line, d, scan, s[uuid], s[label], "link");
    else if (*entry->uuid)
        caption(line, "mono", "%s", entry->uuid);
    if (*entry->path) {
        g_autofree char *source_name = cc_display_path(entry->path);
        caption(box, "mono", "Source    %s", source_name);
    }
    if (*entry->destination) {
        g_autofree char *destination = cc_display_path(entry->destination);
        caption(box, "mono", "Archive    %s", destination);
    }
}

static void differences(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    (void)lines;
    const struct cc_maintenance_reply *reply =
        g_object_get_data(G_OBJECT(p->box), "maintenance-reply");
    struct cc_usage_index *index = g_object_steal_data(G_OBJECT(p->content), "usage-index");
    if (error || !reply || reply->kind != CC_MAINT_COMPARE || !index ||
        reply->comparison.differences != cc_usage_index_count(index) ||
        strcmp(reply->snapshot, d->snapshot) ||
        strcmp(reply->target, gtk_editable_get_text(GTK_EDITABLE(p->entry)))) {
        cc_usage_index_free(index);
        caption(box, "gold", "%s", error ? error : "Repeat the comparison for this archive.");
        return;
    }
    gboolean live = reply->comparison.live;
    if (live) {
        caption(box, "small", "LIVE COMPARISON    /    %s", reply->uuid);
        caption(box, "sub", "Verified archive bytes against saved catalogs. Source files were not read.");
        caption(box, "sub", "A metadata issue can coexist with a successful byte check.");
    } else {
        caption(box, "small", "OFFLINE COMPARISON    /    %s", reply->uuid);
        caption(box, "sub", "Recorded observations only. No live payloads were checked.");
    }
    gboolean incomplete = reply->comparison.missing || reply->comparison.unverified;
    if (reply->comparison.missing)
        caption(box, "gold", "%" PRIu64 " missing catalogs. Complete source coverage is unknown.",
                reply->comparison.missing);
    if (reply->comparison.unverified)
        caption(box, "gold", "Unverified source files prevent archive-only classification.");
    for (guint i = 0; i < (live ? CC_DIFF_CATEGORIES : CC_DIFF_UNCONFIRMED); ++i) {
        const struct cc_archive_total *total = reply->comparison.totals + i;
        if (!i)
            caption(box, "small", "DISTINCT NONEMPTY CONTENT");
        if (i == CC_DIFF_NEW_NAME)
            caption(box, "small", "PATHS AND OPERATIONS    /    COUNTS MAY OVERLAP");
        if (i == CC_DIFF_UNCONFIRMED)
            caption(box, "small", "UNCONFIRMED SOURCE KEYS AND LIVE OUTPUT CHECKS");
        GtkWidget *line = row(box, 12);
        g_autofree char *size = g_format_size_full(total->bytes, G_FORMAT_SIZE_IEC_UNITS);
        stretch(caption(line, "sub", "%s", live && i == CC_DIFF_COVERED
                        ? "Source content verified in archive" : categories[i]));
        if (incomplete && (i == CC_DIFF_ARCHIVE_ONLY || i == CC_DIFF_ARCHIVE_MARKER))
            caption(line, "gold", "Unknown");
        else
            caption(line, "mono", "%" PRIu64 "    /    %s", total->records, size);
        if (i == CC_DIFF_UNKNOWN && total->records)
            caption(box, "gold",
                    "Missing or unverified evidence can leave content or metadata "
                    "comparisons unresolved.");
    }
    guint64 n = cc_usage_index_count(index);
    caption(box, "small", "DIFFERENCES    /    %" G_GUINT64_FORMAT, n);
    if (!n) {
        caption(box, "sub", "No recorded differences.");
        cc_usage_index_free(index);
        return;
    }
    /* Browsing results must never rerun a live payload verification. */
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "bind", G_CALLBACK(bind_difference), d);
    GtkNoSelection *selection = gtk_no_selection_new(cc_difference_model(index));
    GtkWidget *list = gtk_list_view_new(GTK_SELECTION_MODEL(selection), factory);
    cc_control_name(list, "Archive differences");
    gtk_widget_add_css_class(list, "path-list");
    GtkWidget *frame = cc_file_scroll(scroll(box, list));
    gtk_widget_set_size_request(frame, 240, 320);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(frame), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
}

static void compare_ledger(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (d->busy || d->loading || !g_path_is_absolute(path)) {
        message(d, "Wait for pending changes and select an archive root or detached ledger.");
        return;
    }
    cc_release_restore(p, NULL);
    gboolean live = g_object_get_data(G_OBJECT(button), "live") != NULL;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    caption(box, "sub", "%s", live ? "Verifying recorded archive outputs. Use Stop archive job to cancel."
                                     : "Comparing source catalogs and recorded origins…");
    request(d, p, differences, "compare-archive", d->project, path, "0", "0",
            live ? "--verify" : NULL, NULL);
}

void archive_comparison(GtkWidget *parent, struct page *p)
{
    GtkWidget *line = row(parent, 6);
    action(line, "Compare archive", "border", G_CALLBACK(compare_ledger), p);
    stretch(caption(line, "sub", "Offline    /    Or choose a detached .ccr file"));
    choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    line = row(parent, 6);
    GtkWidget *live = action(line, "Compare with live check", "border", G_CALLBACK(compare_ledger), p);
    g_object_set_data(G_OBJECT(live), "live", GINT_TO_POINTER(1));
    caption(line, "sub", "Active root only    /    Reads all recorded archive outputs");
}
