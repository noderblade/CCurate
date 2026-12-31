#include "ui.h"

static void compare_pair(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    replace(&p->selection_id, g_object_get_data(G_OBJECT(button), "other"));
    replace(&p->selection, g_object_get_data(G_OBJECT(button), "path"));
    p->offset = 0;
    render(p);
}

static void back_to_rank(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    g_clear_pointer(&p->selection_id, g_free);
    g_clear_pointer(&p->selection, g_free);
    p->offset = 0;
    render(p);
}

static void next_page(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (g_object_get_data(G_OBJECT(button), "next"))
        p->offset += 100;
    else
        p->offset -= MIN(p->offset, 100);
    render(p);
}

static void pager(struct page *p, const char *total)
{
    GtkWidget *nav = row(p->content, 8);
    if (p->offset)
        action(nav, "Previous", "border", G_CALLBACK(next_page), p);
    caption(nav, "sub", "%s results    ·    Page %" G_GUINT64_FORMAT, total, p->offset / 100 + 1);
    if (g_ascii_strtoull(total, NULL, 10) > p->offset + 100) {
        GtkWidget *n = action(nav, "Next", "border", G_CALLBACK(next_page), p);
        g_object_set_data(G_OBJECT(n), "next", GINT_TO_POINTER(1));
    }
}

static void rankings(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = p->content;
    clear_box(box);
    g_auto(GStrv) h = !error && lines && *lines ? fields(*lines, 5) : NULL;
    if (!h || strcmp(h[0], "reference")) {
        caption(box, "gold", "%s", error ? error : "Cannot rank these folders");
        return;
    }
    g_autofree char *size = size_text(h[2]);
    guint64 bytes = g_ascii_strtoull(h[2], NULL, 10);
    caption(box, "strong", "Distinct content    ·    %s files    /    %s    ·    %s unknown", h[1],
            size, h[3]);
    caption(box, "sub", "Each row covers part of the reference. Overlapping rows cannot be added.");
    pager(p, h[4]);
    for (guint i = 1; lines[i]; i++) {
        g_auto(GStrv) f = fields(lines[i], 8);
        if (!f || strcmp(f[0], "candidate"))
            continue;
        char **s = lookup(d, f[1]);
        if (!s)
            continue;
        guint64 covered = g_ascii_strtoull(f[4], NULL, 10);
        g_autofree char *shared = size_text(f[4]);
        g_autofree char *total = size_text(f[6]);
        GtkWidget *line = row(box, 10);
        stretch(caption(line, "strong", "%s    /    %s", s[label], *f[2] ? f[2] : "Root"));
        if (bytes)
            caption(line, "mint", "%.2f%%", 100.0 * covered / bytes);
        GtkWidget *button = action(line, "Compare", "border", G_CALLBACK(compare_pair), p);
        g_object_set_data_full(G_OBJECT(button), "other", g_strdup(f[1]), g_free);
        g_object_set_data_full(G_OBJECT(button), "path", g_strdup(f[2]), g_free);
        GtkWidget *bar = put(box, gtk_progress_bar_new(), NULL);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), bytes ? (double)covered / bytes : 0);
        caption(box, "sub",
                "Shared %s of %s files    /    %s of %s    ·    Candidate total %s files    /    "
                "%s    ·    %s unknown",
                f[3], h[1], shared, size, f[5], total, f[7]);
    }
}

static char *timestamp(const char *ns)
{
    gint64 time = g_ascii_strtoll(ns, NULL, 10);
    g_autoptr(GDateTime) date = g_date_time_new_from_unix_utc(time / 1000000000);
    if (!date)
        return g_strdup(ns);
    g_autofree char *stamp = g_date_time_format(date, "%Y-%m-%d %H:%M:%S");
    return g_strdup_printf("%s UTC (%s ns)", stamp, ns);
}

static void differences(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *box = p->content;
    clear_box(box);
    g_auto(GStrv) h = !error && lines && *lines ? fields(*lines, 12) : NULL;
    if (!h || strcmp(h[0], "summary")) {
        caption(box, "gold", "%s", error ? error : "Cannot compare these folders");
        return;
    }
    g_autofree char *a = size_text(h[4]), *b = size_text(h[5]), *shared = size_text(h[6]);
    caption(box, "strong",
            "Shared %s files    /    %s    ·    Reference %s    /    %s    ·    Candidate %s    /  "
            "  %s",
            h[3], shared, h[1], a, h[2], b);
    caption(box, "sub",
            "Matching paths %s    ·    Reference paths %s    ·    Candidate paths %s    ·    "
            "Unknown %s",
            h[9], h[7], h[8], h[10]);
    pager(p, h[11]);
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 9);
        if (!f || strcmp(f[0], "difference"))
            continue;
        gboolean matching = !strcmp(f[1], "same") || !strcmp(f[1], "renamed");
        GtkWidget *line = row(box, 8);
        caption(line, matching ? "mint" : "gold", "%s", f[1]);
        stretch(caption(line, "strong", "%s    →    %s", *f[2] ? f[2] : "—", *f[3] ? f[3] : "—"));
        if (atoi(f[8]))
            caption(line, "gold", "Metadata differs");
        for (guint j = 0; j < 2; j++) {
            if (!*f[2 + j])
                continue;
            g_autofree char *size = size_text(f[4 + j]);
            g_autofree char *stamp = timestamp(f[6 + j]);
            caption(box, "sub", "%s    /    %s    /    %s", j ? "Candidate" : "Reference", size,
                    stamp);
        }
    }
}

void folder_comparison(struct page *p)
{
    struct desk *d = p->desk;
    char **ref = lookup(d, p->id);
    if (!ref)
        return;
    caption(p->header, "strong", "%s    /    %s", ref[label], *p->path ? p->path : "Root");
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    if (p->selection_id && *p->selection_id) {
        action(p->header, "All candidates", "link", G_CALLBACK(back_to_rank), p);
        char **other = lookup(d, p->selection_id);
        if (!other || !p->selection) {
            caption(p->content, "gold", "The comparison folder is unavailable.");
            return;
        }
        caption(p->header, "link", "%s    /    %s", other[label],
                *p->selection ? p->selection : "Root");
        caption(p->content, "sub", "Comparing paths, verified bytes and recorded metadata…");
        request(d, p, differences, "folder-diff", d->project, p->id, p->path, p->selection_id,
                p->selection, offset, "100", NULL);
    } else {
        caption(p->content, "sub", "Ranking folders by shared content…");
        request(d, p, rankings, "folder-rank", d->project, p->id, p->path, offset, "100", NULL);
    }
}

void rank_folder(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct page *tab = show(p->desk, folder_compare, p->id, main_group);
    replace(&tab->path, p->path);
    back_to_rank(NULL, tab);
}
