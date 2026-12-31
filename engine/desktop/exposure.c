#include "ui.h"

#ifdef G_OS_UNIX
#include <stdio.h>

/* One worker verifies the target. Subsequent pages are strictly local and
 * the anonymous result stream closes with its owning report. */
struct loss_report {
    struct page *page;
    FILE *stream;
    GtkWidget *box;
    GArray *pages;
    char *snapshot;
    guint64 count;
};

static void free_report(gpointer data)
{
    struct loss_report *r = data;
    fclose(r->stream);
    g_array_unref(r->pages);
    g_free(r->snapshot);
    g_free(r);
}

static void inspect_group(GtkWidget *button, gpointer data)
{
    struct loss_report *r = data;
    struct page *p = r->page;
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    if (p->desk->loading || !lookup(p->desk, id) || g_strcmp0(r->snapshot, p->desk->snapshot)) {
        message(p->desk, "The project changed. Run the simulation again.");
        return;
    }
    replace(&p->selection, g_object_get_data(G_OBJECT(button), "path"));
    replace(&p->selection_id, id);
    preview_selected(p);
}

static void show_groups(GtkWidget *button, gpointer data)
{
    struct loss_report *r = data;
    guint page = button ? GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "page")) : 0;
    g_autofree char *line = NULL;
    size_t size = 0;
    if (page >= r->pages->len) {
        return;
    }
    clear_box(r->box);
    if (fseeko(r->stream, g_array_index(r->pages, off_t, page), SEEK_SET)) {
        goto fail;
    }
    GtkWidget *bar = row(r->box, 8);
    stretch(caption(bar, "small",
                    "AFFECTED GROUPS    /    PAGE %u    /    %" G_GUINT64_FORMAT " TOTAL", page + 1,
                    r->count));
    if (page) {
        GtkWidget *back = action(bar, "Previous", "border", G_CALLBACK(show_groups), r);
        g_object_set_data(G_OBJECT(back), "page", GUINT_TO_POINTER(page - 1));
    }
    for (guint i = 0; i < 100 && (guint64)page * 100 + i < r->count; ++i) {
        if (getline(&line, &size, r->stream) < 0) {
            goto fail;
        }
        g_auto(GStrv) entry = fields(g_strchomp(line), 8);
        if (!entry || strcmp(entry[0], "affected")) {
            goto fail;
        }
        char **s = lookup(r->page->desk, entry[4]);
        GtkWidget *item = row(r->box, 8);
        GtkWidget *open = stretch(action(item, entry[5], "link", G_CALLBACK(inspect_group), r));
        g_object_set_data_full(G_OBJECT(open), "uuid", g_strdup(entry[4]), g_free);
        g_object_set_data_full(G_OBJECT(open), "path", g_strdup(entry[5]), g_free);
        g_autofree char *tooltip =
            g_strdup_printf("Inspect all known locations    /    %s", entry[2]);
        gtk_widget_set_tooltip_text(open, tooltip);
        g_autofree char *bytes = size_text(entry[3]);
        caption(item, "mono", "%s", bytes);
        caption(item, "sub", "%s", s ? s[label] : entry[4]);
        const char *risk = !strcmp(entry[1], "lost") ? "No source left" : "Fewer sources";
        const char *plan = !strcmp(entry[6], "planned") ? "In plan" : "Outside plan";
        const char *archive_state = !strcmp(entry[7], "verified")    ? "Archive verified at check"
                                    : !strcmp(entry[7], "uncovered") ? "No verified archive copy"
                                                                     : "Archive unknown";
        caption(r->box, "sub", "%s    /    %s    /    %s", risk, plan, archive_state);
    }
    if (((guint64)page + 1) * 100 < r->count) {
        off_t next = ftello(r->stream);
        if (next < 0) {
            goto fail;
        }
        if (page + 1 == r->pages->len) {
            g_array_append_val(r->pages, next);
        }
        GtkWidget *more = action(bar, "Next", "border", G_CALLBACK(show_groups), r);
        g_object_set_data(G_OBJECT(more), "page", GUINT_TO_POINTER(page + 1));
    }
    return;
fail:
    caption(r->box, "gold", "The local report is incomplete. Repeat the simulation.");
}
#endif

void cc_loss_groups(struct page *p, GtkWidget *box, char **lines)
{
#ifdef G_OS_UNIX
    FILE *stream = g_object_steal_data(G_OBJECT(p->box), "exposure");
    if (!stream) {
        return;
    }
    guint64 count = 0;
    for (char **line = lines; *line; line++) {
        g_auto(GStrv) entry = fields(*line, 3);
        if (entry && (!strcmp(entry[0], "lost") || !strcmp(entry[0], "reduced"))) {
            count += g_ascii_strtoull(entry[1], NULL, 10);
        }
    }
    if (!count) {
        fclose(stream);
        return;
    }
    struct loss_report *r = g_new0(struct loss_report, 1);
    r->page = p;
    r->box = column(box, 4);
    r->stream = stream;
    r->snapshot = g_strdup(p->desk->snapshot);
    r->count = count;
    r->pages = g_array_new(FALSE, FALSE, sizeof(off_t));
    off_t first = 0;
    g_array_append_val(r->pages, first);
    g_object_set_data_full(G_OBJECT(r->box), "loss-report", r, free_report);
    show_groups(NULL, r);
#else
    (void)p;
    (void)box;
    (void)lines;
#endif
}
