#include "ccurate/maintenance_reply.h"
#include <inttypes.h>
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
    guint64 *count = g_object_get_data(obj, "inventory-count");
    if (!in || !count || !box)
        return;
    g_autoptr(GtkWidget) rows = g_object_ref_sink(column(NULL, 6));
    if (first >= *count || !cc_rows_seek(list ? list : rows, in, first, 100, 0))
        goto fail;
    if (!list)
        caption(box, "small", "FINDINGS");
    guint n = MIN(100, *count - first);
    for (guint i = 0; i < n; ++i) {
        struct cc_archive_detail entry;
        if (!cc_archive_detail_read(in, &entry))
            goto fail;
        if (entry.kind != CC_DETAIL_FINDING) {
            cc_archive_detail_clear(&entry);
            goto fail;
        }
        GtkWidget *record = column(rows, 4);
        GtkWidget *item = row(record, 10);
        cc_row_context(item, p);
        caption(item, "gold", "%s", entry.finding);
        g_autofree char *shown = cc_display_path(entry.path);
        g_object_set_data_full(G_OBJECT(item), "archive-row", g_strdup(shown), g_free);
        stretch(caption(item, "mono", "%s", shown));
        g_autofree char *bytes = g_format_size_full(entry.bytes, G_FORMAT_SIZE_IEC_UNITS);
        caption(item, "mono", "%s", bytes);
        if (*entry.destination) {
            g_autofree char *recorded = cc_display_path(entry.destination);
            caption(record, "sub", "Matching recorded destination    /    %s", recorded);
            if (p->desk->project && *p->desk->project && !strcmp(entry.finding, "candidate")) {
                GtkWidget *choose_move = action(item, "Review mapping", "link",
                                                G_CALLBACK(use_candidate), p);
                g_object_set_data_full(G_OBJECT(choose_move), "from", g_strdup(entry.destination), g_free);
                g_object_set_data_full(G_OBJECT(choose_move), "to", g_strdup(entry.path), g_free);
            }
        }
        cc_archive_detail_clear(&entry);
    }
    if (ferror(in) ||
        !cc_rows_record(p, box, list, rows, in, first, n, first + n < *count, inventory_page))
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
    const struct cc_maintenance_reply *reply = g_object_get_data(obj, "maintenance-reply");
    if (!reply || reply->kind != CC_MAINT_INSPECT || !in) {
        caption(box, "gold", "%s", error ? error : "Cannot open the local inspection results.");
        return;
    }
    caption(box, "strong", "Archive inventory    /    %s", reply->uuid);
    caption(box, "mono", "Verified %" PRIu64 "    ·    Missing %" PRIu64
            "    ·    Changed %" PRIu64 "    ·    Pending %" PRIu64,
            reply->inspection.verified, reply->inspection.missing, reply->inspection.changed,
            reply->inspection.pending);
    caption(box, "mono", "Untracked %" PRIu64 "    ·    Possible moves %" PRIu64
            "    ·    Ambiguous %" PRIu64, reply->inspection.extras,
            reply->inspection.candidates, reply->inspection.ambiguous);
    caption(box, "sub", "Results reflect one inspection. A matching checksum cannot prove a move.");
    if (error)
        caption(box, "gold", "%s", error);
    if (!reply->inspection.count)
        return;
    guint64 *count = g_new(guint64, 1);
    *count = reply->inspection.count;
    g_object_set_data_full(obj, "inventory-count", count, g_free);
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
    cc_release_restore(p, NULL);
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
