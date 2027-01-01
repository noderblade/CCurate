#include "ui.h"

static const struct {
    const char *key, *title;
} categories[] = {{"covered", "Recorded in both"},
                  {"new-content", "New content"},
                  {"archive-only", "Only in archive"},
                  {"new-name", "New origin paths"},
                  {"metadata", "Changed metadata"},
                  {"new-marker", "New empty files or folders"},
                  {"archive-marker", "Recorded empty files or folders outside catalogs"},
                  {"unknown", "Unverified or uncertain"},
                  {"pending", "Pending operations"},
                  {"unconfirmed", "Source content with an unconfirmed copy"},
                  {"live-ok", "Outputs matching recorded bytes and metadata"},
                  {"live-access", "Missing or inaccessible outputs"},
                  {"live-bytes", "File bytes or object type not verified"},
                  {"live-metadata", "Output metadata not verified"},
                  {"live-unstable", "Outputs replaced during verification"}};

enum { offline_totals = 9, comparison_batch = 1000 };

static const char *category_name(const char *key)
{
    for (guint i = 0; i < G_N_ELEMENTS(categories); ++i)
        if (!strcmp(categories[i].key, key))
            return categories[i].title;
    return key;
}

static void compare_ledger(GtkWidget *button, gpointer data);

static void differences(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    g_auto(GStrv) head = !error && lines[0] ? fields(lines[0], 4) : NULL;
    gboolean live = head && !strcmp(head[2], "live");
    if (!head || strcmp(head[0], "archive") || (!live && strcmp(head[2], "ledger-only"))) {
        caption(box, "gold", "%s", error ? error : "Incomplete archive comparison");
        return;
    }
    if (live) {
        caption(box, "small", "LIVE COMPARISON    /    %s", head[1]);
        caption(box, "sub", "Verified archive bytes against saved catalogs. Source files were not read.");
        caption(box, "sub", "A metadata issue can coexist with a successful byte check.");
        if (lines != g_object_get_data(G_OBJECT(box), "live-batch"))
            g_object_set_data_full(G_OBJECT(box), "live-batch", g_strdupv(lines),
                                   (GDestroyNotify)g_strfreev);
    } else {
        caption(box, "small", "OFFLINE COMPARISON    /    %s", head[1]);
        caption(box, "sub", "Recorded observations only. No live payloads were checked.");
    }
    gboolean incomplete = strcmp(head[3], "0") != 0;
    if (incomplete)
        caption(box, "gold", "%s missing catalogs. Complete source coverage is unknown.", head[3]);
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        if (g_ascii_strtoull(s[pending], NULL, 10)) {
            caption(box, "gold", "Unverified source files prevent archive-only classification.");
            incomplete = TRUE;
            break;
        }
    }
    guint total_rows = 0, expected = live ? G_N_ELEMENTS(categories) : offline_totals;
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 3);
        if (!entry || !strcmp(entry[0], "diff"))
            continue;
        if (total_rows >= expected ||
            strcmp(entry[0], categories[total_rows].key)) {
            caption(box, "gold", "Unexpected comparison totals. Refresh this view.");
            return;
        }
        if (!total_rows)
            caption(box, "small", "DISTINCT NONEMPTY CONTENT");
        if (total_rows == 3)
            caption(box, "small", "PATHS AND OPERATIONS    /    COUNTS MAY OVERLAP");
        if (total_rows == offline_totals)
            caption(box, "small", "UNCONFIRMED SOURCE KEYS AND LIVE OUTPUT CHECKS");
        ++total_rows;
        GtkWidget *line = row(box, 12);
        g_autofree char *size = size_text(entry[2]);
        stretch(caption(line, "sub", "%s", live && !strcmp(entry[0], "covered")
                        ? "Source content verified in archive" : category_name(entry[0])));
        if (incomplete &&
            (!strcmp(entry[0], "archive-only") || !strcmp(entry[0], "archive-marker")))
            caption(line, "gold", "Unknown");
        else
            caption(line, "mono", "%s    /    %s", entry[1], size);
        if (!strcmp(entry[0], "unknown") && strcmp(entry[1], "0"))
            caption(box, "gold",
                    "Missing or unverified evidence can leave content or metadata "
                    "comparisons unresolved.");
    }
    if (total_rows != expected) {
        caption(box, "gold", "Missing comparison totals. Refresh this view.");
        return;
    }
    GtkWidget *nav = row(box, 8);
    stretch(
        caption(nav, "small", "DIFFERENCES    /    PAGE %" G_GUINT64_FORMAT, 1 + p->offset / 100));
    guint skip = live ? p->offset % comparison_batch : 0;
    if (p->offset) {
        const char *page_title =
            live && !skip ? "Recheck all for previous page" : "Previous differences";
        GtkWidget *previous = action(nav, page_title, "border", G_CALLBACK(compare_ledger), p);
        g_object_set_data(G_OBJECT(previous), "back", GINT_TO_POINTER(1));
        g_object_set_data(G_OBJECT(previous), "live", GINT_TO_POINTER(live));
    }
    guint rows = 0;
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 6);
        if (!entry || strcmp(entry[0], "diff"))
            continue;
        if (++rows <= skip)
            continue;
        if (rows > skip + 100) {
            const char *page_title = live && skip + 100 == comparison_batch
                                         ? "Recheck all for next page"
                                         : "Next differences";
            GtkWidget *next = action(nav, page_title, "border", G_CALLBACK(compare_ledger), p);
            g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
            g_object_set_data(G_OBJECT(next), "live", GINT_TO_POINTER(live));
            break;
        }
        GtkWidget *line = row(box, 8);
        char **s = lookup(d, entry[2]);
        stretch(caption(line, "gold", "%s", category_name(entry[1])));
        g_autofree char *size = size_text(entry[5]);
        caption(line, "mono", "%s", size);
        if (s)
            link_view(line, d, scan, s[uuid], s[label], "link");
        else if (*entry[2])
            caption(line, "mono", "%s", entry[2]);
        if (*entry[3]) {
            g_autofree char *source_name = cc_display_path(entry[3]);
            caption(box, "mono", "Source    %s", source_name);
        }
        if (*entry[4]) {
            g_autofree char *destination = cc_display_path(entry[4]);
            caption(box, "mono", "Archive    %s", destination);
        }
    }
    if (rows <= skip)
        caption(box, "sub", "No recorded differences on this page.");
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
    gboolean live = g_object_get_data(G_OBJECT(button), "live") != NULL;
    guint64 previous = p->offset;
    gboolean next = g_object_get_data(G_OBJECT(button), "next") != NULL;
    gboolean back = g_object_get_data(G_OBJECT(button), "back") != NULL;
    if (next)
        p->offset += 100;
    else if (back)
        p->offset -= MIN(p->offset, 100);
    else
        p->offset = 0;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    /* Ten pages share one check. Any further pass needs a labelled action
     * so normal navigation cannot silently start another full read. */
    if (live && (next || back) && previous / comparison_batch == p->offset / comparison_batch) {
        char **saved = g_object_get_data(G_OBJECT(box), "live-batch");
        if (saved)
            differences(d, p, saved, NULL);
        else
            message(d, "Results expired. Start a new live comparison.");
        return;
    }
    clear_box(box);
    g_object_set_data(G_OBJECT(box), "live-batch", NULL);
    caption(box, "sub", "%s", live ? "Verifying recorded archive outputs. Use Stop archive job to cancel."
                                     : "Comparing source catalogs and recorded origins…");
    guint64 start = live ? p->offset - p->offset % comparison_batch : p->offset;
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, start);
    g_autofree char *limit = g_strdup_printf("%u", live ? comparison_batch + 1 : 101);
    request(d, p, differences, "compare-archive", d->project, path, offset, limit,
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
