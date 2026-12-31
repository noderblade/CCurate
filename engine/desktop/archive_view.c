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
                  {"pending", "Pending operations"}};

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
    if (!head || strcmp(head[0], "archive") || strcmp(head[2], "ledger-only")) {
        caption(box, "gold", "%s", error ? error : "Incomplete archive comparison");
        return;
    }
    caption(box, "small", "OFFLINE COMPARISON    /    %s", head[1]);
    caption(box, "sub", "Recorded observations only. No live payloads were checked.");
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
    guint total_rows = 0;
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 3);
        if (!entry || !strcmp(entry[0], "diff"))
            continue;
        if (total_rows >= G_N_ELEMENTS(categories) ||
            strcmp(entry[0], categories[total_rows].key)) {
            caption(box, "gold", "Unexpected comparison totals. Refresh this view.");
            return;
        }
        if (!total_rows)
            caption(box, "small", "DISTINCT NONEMPTY CONTENT");
        if (total_rows == 3)
            caption(box, "small", "PATHS AND OPERATIONS    /    COUNTS MAY OVERLAP");
        ++total_rows;
        GtkWidget *line = row(box, 12);
        g_autofree char *size = size_text(entry[2]);
        stretch(caption(line, "sub", "%s", category_name(entry[0])));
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
    if (total_rows != G_N_ELEMENTS(categories)) {
        caption(box, "gold", "Missing comparison totals. Refresh this view.");
        return;
    }
    GtkWidget *nav = row(box, 8);
    stretch(
        caption(nav, "small", "DIFFERENCES    /    PAGE %" G_GUINT64_FORMAT, 1 + p->offset / 100));
    if (p->offset) {
        GtkWidget *previous = action(nav, "Previous", "border", G_CALLBACK(compare_ledger), p);
        g_object_set_data(G_OBJECT(previous), "back", GINT_TO_POINTER(1));
    }
    guint rows = 0;
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 6);
        if (!entry || strcmp(entry[0], "diff"))
            continue;
        if (++rows > 100) {
            GtkWidget *next = action(nav, "Next", "border", G_CALLBACK(compare_ledger), p);
            g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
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
        if (*entry[3])
            caption(box, "mono", "Source    %s", entry[3]);
        if (*entry[4])
            caption(box, "mono", "Archive    %s", entry[4]);
    }
    if (rows == 0)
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
    if (g_object_get_data(G_OBJECT(button), "next"))
        p->offset += 100;
    else if (g_object_get_data(G_OBJECT(button), "back"))
        p->offset -= MIN(p->offset, 100);
    else
        p->offset = 0;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    caption(box, "sub", "Comparing source catalogs and recorded origins…");
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    request(d, p, differences, "compare-archive", d->project, path, offset, "101", NULL);
}

void archive_comparison(GtkWidget *parent, struct page *p)
{
    GtkWidget *line = row(parent, 6);
    action(line, "Compare archive", "border", G_CALLBACK(compare_ledger), p);
    stretch(caption(line, "sub", "Offline    /    Or choose a detached .ccr file"));
    choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
}
