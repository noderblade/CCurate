#include "row_window.h"
#include "confirmation.h"
#include "context.h"

#ifdef G_OS_UNIX
#include <stdio.h>
#include <stdlib.h>

/* Scrolling must never trigger another physical read of the volume. */
static void use_candidate(GtkWidget *button, gpointer data)
{
    cc_select_archive_item(data, g_object_get_data(G_OBJECT(button), "from"),
                           g_object_get_data(G_OBJECT(button), "to"));
}

static void inventory_page(struct page *p, GtkWidget *list, guint64 first)
{
    GObject *obj = G_OBJECT(p->box);
    FILE *in = g_object_get_data(obj, "inventory");
    GtkWidget *box = g_object_get_data(obj, "inventory-details");
    off_t *at = g_object_get_data(obj, "inventory-position");
    g_autofree char *line = NULL;
    size_t size = 0;
    if (!in || !at || !box)
        return;
    g_autoptr(GtkWidget) rows = g_object_ref_sink(column(NULL, 6));
    if (!cc_rows_seek(list ? list : rows, in, first, 100, *at))
        goto fail;
    if (!list)
        caption(box, "small", "FINDINGS");
    guint n = 0;
    for (; n < 100; ++n) {
        if (getline(&line, &size, in) < 0) {
            if (feof(in))
                break;
            goto fail;
        }
        g_auto(GStrv) f = fields(g_strchomp(line), 5);
        if (!f || strcmp(f[0], "finding"))
            goto fail;
        GtkWidget *record = column(rows, 4);
        GtkWidget *item = row(record, 10);
        cc_row_context(item, p);
        caption(item, "gold", "%s", f[1]);
        g_autofree char *shown = cc_display_path(f[2]);
        g_object_set_data_full(G_OBJECT(item), "archive-row", g_strdup(shown), g_free);
        stretch(caption(item, "mono", "%s", shown));
        g_autofree char *bytes = size_text(f[4]);
        caption(item, "mono", "%s", bytes);
        if (*f[3]) {
            g_autofree char *recorded = cc_display_path(f[3]);
            caption(record, "sub", "Matching recorded destination    /    %s", recorded);
            if (p->desk->project && *p->desk->project && !strcmp(f[1], "candidate") &&
                g_utf8_validate(f[2], -1, NULL) && !strpbrk(f[2], "\r\n\t")) {
                GtkWidget *choose_move = action(item, "Review mapping", "link",
                                                G_CALLBACK(use_candidate), p);
                g_object_set_data_full(G_OBJECT(choose_move), "from", g_strdup(f[3]), g_free);
                g_object_set_data_full(G_OBJECT(choose_move), "to", g_strdup(f[2]), g_free);
            }
        }
    }
    int next = fgetc(in);
    if ((next != EOF && ungetc(next, in) == EOF) || ferror(in) ||
        !cc_rows_record(p, box, list, rows, in, first, n, next != EOF, inventory_page))
        goto fail;
    return;
fail:
    if (list)
        cc_rows_problem(list, "The local inspection results are incomplete.");
    caption(box, "gold", "The local inspection results are incomplete. Repeat the inspection.");
}

static void inspected(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    GObject *obj = G_OBJECT(p->box);
    FILE *in = g_object_get_data(obj, "inventory");
    GtkWidget *box = g_object_get_data(obj, "report");
    clear_box(box);
    g_autofree char *line = NULL;
    size_t size = 0;
    g_auto(GStrv) h = in && getline(&line, &size, in) > 0 ? fields(g_strchomp(line), 9) : NULL;
    off_t start = in ? ftello(in) : -1;
    if (!h || strcmp(h[0], "inventory") || start < 0) {
        caption(box, "gold", "%s", error ? error : "Cannot open the local inspection results.");
        return;
    }
    caption(box, "strong", "Archive inventory    /    %s", h[1]);
    caption(box, "mono", "Verified %s    ·    Missing %s    ·    Changed %s    ·    Pending %s",
            h[2], h[3], h[4], h[8]);
    caption(box, "mono", "Untracked %s    ·    Possible moves %s    ·    Ambiguous %s", h[5], h[6],
            h[7]);
    caption(box, "sub", "Results reflect one inspection. A matching checksum cannot prove a move.");
    if (error)
        caption(box, "gold", "%s", error);
    off_t *at = g_new(off_t, 1);
    *at = start;
    g_object_set_data_full(obj, "inventory-position", at, g_free);
    /* Store the result widget on the current report, not on a previous tab. */
    GtkWidget *details = column(box, 5);
    g_object_set_data(obj, "inventory-details", details);
    inventory_page(p, NULL, 0);
}

static void inspect(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct desk *d = p->desk;
    const char *target = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (d->busy || d->loading || !g_path_is_absolute(target)) {
        message(d, "Wait for pending operations and select a mounted archive root.");
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "inventory", NULL);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    caption(box, "sub", "Checking recorded outputs and hashing untracked files…");
    request(d, p, inspected, "archive-inspect", target, "0", "18446744073709551615", NULL);
}
#endif

void inventory_button(GtkWidget *box, struct page *p)
{
#ifdef G_OS_UNIX
    GtkWidget *button = action(box, "Inspect physical archive", "border", G_CALLBACK(inspect), p);
    g_object_set_data(G_OBJECT(p->box), "inspect-action", button);
    caption(box, "sub", "Read all recorded and untracked files. No changes will be made.");
#else
    (void)box;
    (void)p;
#endif
}
