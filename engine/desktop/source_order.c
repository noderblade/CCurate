#include "row_window.h"
#include "ui.h"
#include "order_watch.h"
#include <inttypes.h>

struct order_scope {
    guint slots;
    guint64 total, offset;
    char source[37], archive[37];
    uint8_t ledger_digest[32];
};

static void read_order(GtkWidget *button, gpointer data);

GtkWidget *cc_source_reads(GtkWidget *box, struct page *p, const char *id, const char *title)
{
    GtkWidget *button = action(box, title, "link", G_CALLBACK(read_order), p);
    if (id && *id) {
        g_object_set_data_full(G_OBJECT(button), "supplier", g_strdup(id), g_free);
        gtk_widget_set_tooltip_text(button, "List remaining outputs that this source can supply");
    }
    return button;
}

static const char *source_name(struct desk *d, const char *id)
{
    char **s = lookup(d, id);
    return s ? s[label] : id;
}

static void donor_row(struct page *p, GtkWidget *box, const struct cc_order_donor *donor)
{
    gboolean eligible = donor->sole.count || donor->replaceable.count;
    GtkWidget *line = row(box, 8);
    if (donor->rank) {
        caption(line, "mint", "Round %" PRIu64 "    /    Slot %" PRIu64, donor->round, donor->slot);
    } else {
        caption(line, "sub", "%s", eligible ? "Optional" : "No reads needed");
    }
    stretch(cc_source_reads(line, p, donor->uuid, source_name(p->desk, donor->uuid)));
    char **source = lookup(p->desk, donor->uuid);
    gboolean bound = donor->online && !binding_conflict(source);
    caption(line, bound ? "mint" : "sub", "%s",
            binding_conflict(source) ? "Mount conflict" : bound ? "Bound" : "Offline");
    if (eligible && !bound && source) {
        link_view(line, p->desk, scan, donor->uuid, "Locate", "link");
    }
    if (eligible) {
        g_autofree char *added = g_format_size_full(donor->marginal.bytes, G_FORMAT_SIZE_IEC_UNITS);
        caption(line, "strong", "+ %" PRIu64 " files    /    %s", donor->marginal.count, added);
        g_autofree char *sole = g_format_size_full(donor->sole.bytes, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *alt = g_format_size_full(donor->replaceable.bytes, G_FORMAT_SIZE_IEC_UNITS);
        caption(box, "sub", "Only here    %" PRIu64 " (%s)       Alternatives exist    %" PRIu64
                            " (%s)", donor->sole.count, sole, donor->replaceable.count, alt);
    }
}

static void display_dependency(struct desk *d, GtkWidget *box, const struct cc_dependency *item)
{
    g_autofree char *bytes = g_format_size_full(item->bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autoptr(GString) names = g_string_new(NULL);
    for (size_t i = 0; i < item->count; ++i) {
        g_string_append_printf(names, "%s%s", i ? ", " : "", source_name(d, item->suppliers[i]));
    }
    GtkWidget *line = row(box, 8);
    g_autofree char *display = cc_display_path(item->destination);
    stretch(caption(line, "mono", "%s", display));
    caption(line, "sub", "%s", bytes);
    const char *state = !item->count ? "unavailable" : item->count == 1 ? "sole" : "replaceable";
    caption(line, item->count > 1 ? "sub" : "gold", "%s", state);
    caption(box, "sub", "Metadata    %s       Read from    %s", source_name(d, item->owner),
            names->len ? names->str : "No eligible source");
}

static void read_more(struct page *p, GtkWidget *list, guint64 first);

static gboolean same_order(struct page *p, GtkWidget *box, const struct order_scope *scope)
{
    const char *path = p->type == jobs ? gtk_editable_get_text(GTK_EDITABLE(p->entry)) : "-";
    GtkSpinButton *slots = g_object_get_data(G_OBJECT(p->box), "order-slots");
    return slots && (guint)gtk_spin_button_get_value_as_int(slots) == scope->slots &&
           !g_strcmp0(path, g_object_get_data(G_OBJECT(box), "order-target")) &&
           !g_strcmp0(p->desk->snapshot, g_object_get_data(G_OBJECT(box), "order-revision"));
}

static void show_total(GtkWidget *box, const char *name, struct cc_read_total total, gboolean warn)
{
    g_autofree char *bytes = g_format_size_full(total.bytes, G_FORMAT_SIZE_IEC_UNITS);
    GtkWidget *line = row(box, 8);
    stretch(caption(line, "sub", "%s", name));
    caption(line, warn && total.count ? "gold" : "mono", "%" PRIu64 " files    /    %s",
            total.count, bytes);
}

static void show_order(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    struct order_scope *scope = g_object_get_data(G_OBJECT(p->box), "order-scope");
    const struct cc_order_reply *reply = g_object_get_data(G_OBJECT(p->box), "source-order");
    GtkWidget *list = cc_rows_fetched(p);
    if (!list) {
        clear_box(box);
    }
    if (error || !scope || !reply || !same_order(p, box, scope) || reply->slots != scope->slots ||
        reply->offset != scope->offset || strcmp(reply->source, scope->source) ||
        reply->offset > reply->total ||
        reply->length != MIN(CC_VISIBLE_ROWS, reply->total - reply->offset)) {
        const char *why = error ? error : "Scope changed. Request the source order again.";
        if (list) {
            cc_rows_problem(list, why);
        } else {
            caption(box, "gold", "%s", why);
        }
        return;
    }
    if (list) {
        /* A different set of completed placements can leave the same count. */
        if (reply->total != scope->total || strcmp(reply->archive, scope->archive) ||
            memcmp(reply->ledger_digest, scope->ledger_digest, sizeof(scope->ledger_digest))) {
            cc_rows_problem(list, "Remaining reads changed. Request the source order again.");
            return;
        }
    } else {
        cc_order_observed(p, reply);
        GtkWidget *title = caption(box, "small", "SOURCE ORDER    /    %s",
                                   p->type == jobs ? "REMAINING READS FROM THE LEDGER" : "ENTIRE PLAN");
        g_object_set_data(G_OBJECT(title), "order-details", GINT_TO_POINTER(1));
        caption(box, "sub",
                "Refresh after reconnecting. Wait for all jobs to stop before using OS eject.");
        if (p->type == jobs) {
            caption(box, "sub", "Recorded and staged files are excluded. Verify migration to "
                                "check the actual files.");
        }
        show_total(box, "Remaining reads", reply->remaining, FALSE);
        show_total(box, "Available from bound sources", reply->available, FALSE);
        show_total(box, "Needs a connection", reply->offline, FALSE);
        show_total(box, "No eligible source", reply->unavailable, TRUE);
        caption(box, "strong", "%" PRIu64 " slots    /    %" PRIu64 " rounds to cover eligible reads",
                reply->slots, reply->rounds);
        caption(box, "sub",
                "Each round adds only new files. Select a source to inspect its dependencies.");
        for (size_t i = 0; i < reply->donor_count; ++i) {
            donor_row(p, box, reply->donors + i);
        }
        if (p->type == jobs && reply->total) {
            cc_waiting_actions(p, box, scope->source);
        }
        GtkWidget *nav = row(box, 6);
        stretch(caption(nav, "small", "%" PRIu64 " OUTPUTS    /    %s", reply->total,
                        *scope->source ? source_name(d, scope->source) : "All sources"));
        if (*scope->source) {
            action(nav, "All sources", "link", G_CALLBACK(read_order), p);
        }
        scope->total = reply->total;
        memcpy(scope->archive, reply->archive, sizeof(scope->archive));
        memcpy(scope->ledger_digest, reply->ledger_digest, sizeof(scope->ledger_digest));
    }
    GtkWidget *batch = column(NULL, 8);
    for (size_t i = 0; i < reply->length; ++i) {
        display_dependency(d, column(batch, 4), reply->items + i);
    }
    if (scope->total) {
        cc_file_scroll(p->scroller);
    }
    cc_rows_present(p, box, batch, scope->total, read_more);
}

static void read_more(struct page *p, GtkWidget *list, guint64 first)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    struct order_scope *scope = g_object_get_data(G_OBJECT(p->box), "order-scope");
    if (list && !same_order(p, box, scope)) {
        cc_rows_problem(list, "Scope changed. Request the source order again.");
        return;
    }
    scope->offset = first;
    const char *path = g_object_get_data(G_OBJECT(box), "order-target");
    g_autofree char *number = g_strdup_printf("%u", scope->slots);
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    request(p->desk, p, show_order, "source-order", p->desk->project, number, path, offset,
            G_STRINGIFY(CC_VISIBLE_ROWS),
            *scope->source ? scope->source : NULL, NULL);
}

static void read_order(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = p->type == jobs ? gtk_editable_get_text(GTK_EDITABLE(p->entry)) : "-";
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    if (d->busy || d->loading || (p->type == jobs && (!g_path_is_absolute(path) || !d->approved))) {
        message(d, "Wait for pending operations. For remaining reads, select the bound archive.");
        return;
    }
    g_autofree char *source = g_strdup(g_object_get_data(G_OBJECT(button), "supplier"));
    struct order_scope *scope = g_object_get_data(G_OBJECT(p->box), "order-scope");
    GtkSpinButton *slots = g_object_get_data(G_OBJECT(p->box), "order-slots");
    gtk_spin_button_update(slots);
    scope->slots = gtk_spin_button_get_value_as_int(slots);
    g_strlcpy(scope->source, source ? source : "", sizeof(scope->source));
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    g_object_set_data_full(G_OBJECT(box), "order-target", g_strdup(path), g_free);
    g_object_set_data_full(G_OBJECT(box), "order-revision", g_strdup(d->snapshot), g_free);
    clear_box(box);
    caption(box, "sub", "Checking the sources for each planned file…");
    read_more(p, NULL, 0);
}

/* Slot count changes the assignment of every source to rounds. Retire
 * only this report, leaving unrelated job results and checks intact. */
static void slots_changed(GtkSpinButton *spin, gpointer data)
{
    (void)spin;
    struct page *p = data;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    GtkWidget *title = box ? gtk_widget_get_first_child(box) : NULL;
    if (title && g_object_get_data(G_OBJECT(title), "order-details")) {
        clear_box(box);
        caption(box, "sub", "Source slots changed. Request the source order again.");
    }
}

void source_order_controls(struct page *p, GtkWidget *box)
{
    struct order_scope *scope = g_object_get_data(G_OBJECT(p->box), "order-scope");
    if (!scope) {
        scope = g_new0(struct order_scope, 1);
        scope->slots = 1;
        g_object_set_data_full(G_OBJECT(p->box), "order-scope", scope, g_free);
    }
    GtkWidget *line = row(box, 6);
    caption(line, "sub", "Source slots");
    GtkWidget *slots =
        put(line, gtk_spin_button_new_with_range(1, MAX(1U, p->desk->sources->len), 1), NULL);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(slots), scope->slots);
    g_object_set_data(G_OBJECT(p->box), "order-slots", slots);
    g_signal_connect(slots, "value-changed", G_CALLBACK(slots_changed), p);
    stretch(action(line, p->type == jobs ? "Order remaining reads" : "Suggest source order",
                   "border", G_CALLBACK(read_order), p));
    if (p->type == jobs)
        cc_order_panel(p, box, slots);
}
