#include "row_window.h"
#include "ccurate/folders.h"
#include "ui.h"
#include <inttypes.h>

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

static void read_folders(struct page *p, GtkWidget *list, guint64 first);

static char *display_folder(const char *path)
{
    return *path ? cc_display_path(path) : g_strdup("Root");
}

static void rankings(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = p->content;
    if (!cc_rows_fetched(p))
        clear_box(box);
    const struct cc_folder_page *page = g_object_get_data(G_OBJECT(p->box), "folder-page");
    if (error || !page || page->detail) {
        caption(box, "gold", "%s", error ? error : "Cannot rank these folders");
        return;
    }
    uint64_t bytes = page->left.bytes;
    g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
    if (!cc_rows_fetched(p)) {
        caption(box, "strong",
                "Distinct content    ·    %" PRIu64 " files    /    %s    ·    %" PRIu64 " unknown",
                page->left.groups, size, page->unknown);
        caption(box, "sub", "Each row covers part of the reference. Overlapping rows cannot be added.");
        caption(box, "sub", "%zu results", page->total);
    }
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; i++) {
        const struct cc_folder_row *item = page->rows + i;
        char **s = lookup(d, item->candidate.uuid);
        uint64_t covered = item->candidate.shared.bytes;
        g_autofree char *shared = g_format_size_full(covered, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *total =
            g_format_size_full(item->candidate.all.bytes, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *path = display_folder(item->path[0]);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 10);
        stretch(caption(line, "strong", "%s    /    %s", s ? s[label] : item->candidate.uuid, path));
        if (bytes)
            caption(line, "mint", "%.2f%%", 100.0 * covered / bytes);
        GtkWidget *button = action(line, "Compare", "border", G_CALLBACK(compare_pair), p);
        g_object_set_data_full(G_OBJECT(button), "other", g_strdup(item->candidate.uuid), g_free);
        g_object_set_data_full(G_OBJECT(button), "path", g_strdup(item->path[0]), g_free);
        GtkWidget *bar = put(record, gtk_progress_bar_new(), NULL);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), bytes ? (double)covered / bytes : 0);
        caption(record, "sub",
                "Shared %" PRIu64 " of %" PRIu64
                " files    /    %s of %s    ·    Candidate total %" PRIu64 " files    /    "
                "%s    ·    %" PRIu64 " unknown",
                item->candidate.shared.groups, page->left.groups, shared, size,
                item->candidate.all.groups, total, item->candidate.unknown);
    }
    cc_rows_present(p, box, batch, page->total, read_folders);
}

static char *timestamp(int64_t ns)
{
    g_autoptr(GDateTime) date = g_date_time_new_from_unix_utc(ns / 1000000000);
    if (!date)
        return g_strdup_printf("%" PRId64, ns);
    g_autofree char *stamp = g_date_time_format(date, "%Y-%m-%d %H:%M:%S");
    return g_strdup_printf("%s UTC (%" PRId64 " ns)", stamp, ns);
}

static void differences(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    GtkWidget *box = p->content;
    if (!cc_rows_fetched(p))
        clear_box(box);
    const struct cc_folder_page *page = g_object_get_data(G_OBJECT(p->box), "folder-page");
    if (error || !page || !page->detail) {
        caption(box, "gold", "%s", error ? error : "Cannot compare these folders");
        return;
    }
    g_autofree char *a = g_format_size_full(page->left.bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *b = g_format_size_full(page->right.bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *shared = g_format_size_full(page->shared.bytes, G_FORMAT_SIZE_IEC_UNITS);
    if (!cc_rows_fetched(p)) {
        caption(box, "strong",
                "Shared %" PRIu64 " files    /    %s    ·    Reference %" PRIu64
                "    /    %s    ·    Candidate %" PRIu64 "    /  "
                "  %s",
                page->shared.groups, shared, page->left.groups, a, page->right.groups, b);
        caption(box, "sub",
                "Matching paths %zu    ·    Reference paths %zu    ·    Candidate paths %zu    ·    "
                "Unknown %" PRIu64,
                page->matched, page->left_count, page->right_count, page->unknown);
        caption(box, "sub", "%zu results", page->total);
    }
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_folder_row *item = page->rows + i;
        enum cc_difference state = item->pair.state;
        gboolean matching = state == CC_FOLDER_SAME || state == CC_FOLDER_RENAMED;
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 8);
        caption(line, matching ? "mint" : "gold", "%s", cc_difference_name(state));
        g_autofree char *left = cc_display_path(item->path[0]);
        g_autofree char *right = cc_display_path(item->path[1]);
        stretch(caption(line, "strong", "%s    →    %s", *left ? left : "—", *right ? right : "—"));
        if (item->pair.metadata_changed)
            caption(line, "gold", "Metadata differs");
        for (guint j = 0; j < 2; j++) {
            if (!*item->path[j])
                continue;
            g_autofree char *size =
                g_format_size_full(item->pair.bytes[j], G_FORMAT_SIZE_IEC_UNITS);
            g_autofree char *stamp = timestamp(item->pair.modified[j]);
            caption(record, "sub", "%s    /    %s    /    %s", j ? "Candidate" : "Reference", size,
                    stamp);
        }
    }
    cc_rows_present(p, box, batch, page->total, read_folders);
}

static void read_folders(struct page *p, GtkWidget *list, guint64 first)
{
    (void)list;
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    struct desk *d = p->desk;
    if (p->selection_id && *p->selection_id)
        request(d, p, differences, "folder-diff", d->project, p->id, p->path, p->selection_id,
                p->selection, offset, "100", NULL);
    else
        request(d, p, rankings, "folder-rank", d->project, p->id, p->path, offset, "100", NULL);
}

void folder_comparison(struct page *p)
{
    struct desk *d = p->desk;
    char **ref = lookup(d, p->id);
    if (!ref)
        return;
    g_autofree char *path = display_folder(p->path);
    caption(p->header, "strong", "%s    /    %s", ref[label], path);
    if (p->selection_id && *p->selection_id) {
        action(p->header, "All candidates", "link", G_CALLBACK(back_to_rank), p);
        char **other = lookup(d, p->selection_id);
        if (!other || !p->selection) {
            caption(p->content, "gold", "The comparison folder is unavailable.");
            return;
        }
        g_autofree char *selected = display_folder(p->selection);
        caption(p->header, "link", "%s    /    %s", other[label], selected);
        caption(p->content, "sub", "Comparing paths, verified bytes and recorded metadata…");
    } else {
        caption(p->content, "sub", "Ranking folders by shared content…");
    }
    read_folders(p, NULL, 0);
}

void rank_folder(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct page *tab = show(p->desk, folder_compare, p->id, main_group);
    replace(&tab->path, p->path);
    back_to_rank(NULL, tab);
}
