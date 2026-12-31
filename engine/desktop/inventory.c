#include "ui.h"

#ifdef G_OS_UNIX
#include <stdio.h>
#include <stdlib.h>

/* A page change must never trigger another physical read of the volume. */
static void use_candidate(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GObject *obj = G_OBJECT(p->box);
    gtk_expander_set_expanded(g_object_get_data(obj, "manage"), TRUE);
    gtk_editable_set_text(g_object_get_data(obj, "recorded"),
                          g_object_get_data(G_OBJECT(button), "from"));
    gtk_editable_set_text(g_object_get_data(obj, "actual"),
                          g_object_get_data(G_OBJECT(button), "to"));
    gtk_widget_grab_focus(g_object_get_data(obj, "actual"));
}

static void inventory_page(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GObject *obj = G_OBJECT(p->box);
    FILE *in = g_object_get_data(obj, "inventory");
    GArray *pages = g_object_get_data(obj, "inventory-pages");
    GtkWidget *box = g_object_get_data(obj, "inventory-details");
    guint index = button ? GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "page")) : 0;
    GtkWidget *rows;
    g_autofree char *line = NULL;
    size_t size = 0;
    if (!in || !pages || index >= pages->len)
        return;
    clear_box(box);
    if (fseeko(in, g_array_index(pages, off_t, index), SEEK_SET))
        goto fail;
    GtkWidget *nav = row(box, 8);
    caption(nav, "small", "FINDINGS    /    PAGE %u", index + 1);
    if (index) {
        GtkWidget *back = action(nav, "Previous", "border", G_CALLBACK(inventory_page), p);
        g_object_set_data(G_OBJECT(back), "page", GUINT_TO_POINTER(index - 1));
    }
    rows = column(box, 6);
    for (guint i = 0; i < 100; ++i) {
        if (getline(&line, &size, in) < 0) {
            if (feof(in))
                return;
            goto fail;
        }
        g_auto(GStrv) f = fields(g_strchomp(line), 5);
        if (!f || strcmp(f[0], "finding"))
            goto fail;
        GtkWidget *item = row(rows, 10);
        caption(item, "gold", "%s", f[1]);
        stretch(caption(item, "mono", "%s", f[2]));
        g_autofree char *bytes = size_text(f[4]);
        caption(item, "mono", "%s", bytes);
        if (*f[3]) {
            g_autofree char *recorded = g_utf8_make_valid(f[3], -1);
            caption(rows, "sub", "Matching recorded destination    /    %s", recorded);
            if (p->desk->project && *p->desk->project && g_utf8_validate(f[2], -1, NULL) &&
                g_utf8_validate(f[3], -1, NULL)) {
                GtkWidget *choose_move = action(item, "Review mapping", "link",
                                                G_CALLBACK(use_candidate), p);
                g_object_set_data_full(G_OBJECT(choose_move), "from", g_strdup(f[3]), g_free);
                g_object_set_data_full(G_OBJECT(choose_move), "to", g_strdup(f[2]), g_free);
            }
        }
    }
    off_t next = ftello(in);
    if (next < 0)
        goto fail;
    if (fgetc(in) != EOF) {
        if (index + 1 == pages->len)
            g_array_append_val(pages, next);
        GtkWidget *more = action(nav, "Next", "border", G_CALLBACK(inventory_page), p);
        g_object_set_data(G_OBJECT(more), "page", GUINT_TO_POINTER(index + 1));
    } else if (ferror(in))
        goto fail;
    return;
fail:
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
    GArray *pages = g_array_new(FALSE, FALSE, sizeof(off_t));
    g_array_append_val(pages, start);
    g_object_set_data_full(obj, "inventory-pages", pages, (GDestroyNotify)g_array_unref);
    /* Store the result widget on the current report, not on a previous tab. */
    GtkWidget *details = column(box, 5);
    g_object_set_data(obj, "inventory-details", details);
    inventory_page(NULL, p);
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
