#include "ui.h"
#include "order_watch.h"

enum { order_page = 100 };

struct order_scope {
    guint slots;
    guint64 start, total;
    char source[37];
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

static void donor_row(struct page *p, GtkWidget *box, char **r)
{
    gboolean eligible = strcmp(r[3], "0") || strcmp(r[5], "0");
    GtkWidget *line = row(box, 8);
    if (strcmp(r[7], "0"))
        caption(line, "mint", "Round %s    /    Slot %s", r[10], r[11]);
    else
        caption(line, "sub", "%s", eligible ? "Optional" : "No reads needed");
    stretch(cc_source_reads(line, p, r[1], source_name(p->desk, r[1])));
    char **source = lookup(p->desk, r[1]);
    gboolean bound = atoi(r[2]) && !binding_conflict(source);
    caption(line, bound ? "mint" : "sub", "%s",
            binding_conflict(source) ? "Mount conflict" : bound ? "Bound" : "Offline");
    if (eligible && !bound && source)
        link_view(line, p->desk, scan, r[1], "Locate", "link");
    g_autofree char *added = size_text(r[9]);
    if (eligible) {
        caption(line, "strong", "+ %s files    /    %s", r[8], added);
        g_autofree char *sole = size_text(r[4]);
        g_autofree char *alt = size_text(r[6]);
        caption(box, "sub", "Only here    %s (%s)       Alternatives exist    %s (%s)", r[3], sole,
                r[5], alt);
    }
}

static void display_dependency(struct desk *d, GtkWidget *box, char **r)
{
    g_autofree char *bytes = size_text(r[2]);
    g_auto(GStrv) ids = g_strsplit(r[5], ",", -1);
    g_autoptr(GString) names = g_string_new(NULL);
    for (guint i = 0; ids[i]; i++)
        g_string_append_printf(names, "%s%s", i ? ", " : "", source_name(d, ids[i]));
    GtkWidget *line = row(box, 8);
    g_autofree char *display = cc_display_path(r[1]);
    stretch(caption(line, "mono", "%s", display));
    caption(line, "sub", "%s", bytes);
    caption(line, !strcmp(r[4], "replaceable") ? "sub" : "gold", "%s", r[4]);
    caption(box, "sub", "Metadata    %s       Read from    %s", source_name(d, r[3]),
            names->len ? names->str : "No eligible source");
}

static void read_more(GtkWidget *button, gpointer data)
{
    g_object_set_data(G_OBJECT(button), "continuation", GINT_TO_POINTER(1));
    read_order(button, data);
}

static gboolean same_order(struct page *p, GtkWidget *box)
{
    const char *path = p->type == jobs ? gtk_editable_get_text(GTK_EDITABLE(p->entry)) : "-";
    return !g_strcmp0(path, g_object_get_data(G_OBJECT(box), "order-target")) &&
           !g_strcmp0(p->desk->snapshot, g_object_get_data(G_OBJECT(box), "order-revision"));
}

static void show_order(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    struct order_scope *scope = g_object_get_data(G_OBJECT(p->box), "order-scope");
    if (!scope || !scope->start)
        clear_box(box);
    if (error || !scope || !same_order(p, box)) {
        caption(box, "gold", "%s", error ? error : "Scope changed. Request the source order again.");
        return;
    }
    if (scope->start) {
        gboolean same = FALSE;
        for (char **line = lines; *line; ++line) {
            g_auto(GStrv) order = fields(*line, 4);
            if (order && !strcmp(order[0], "order")) {
                same = g_ascii_strtoull(order[3], NULL, 10) == scope->total;
                break;
            }
        }
        if (!same) {
            caption(box, "gold", "Remaining reads changed. Request the source order again.");
            return;
        }
    } else {
        cc_order_observed(p, lines);
        GtkWidget *title = caption(box, "small", "SOURCE ORDER    /    %s",
                                   p->type == jobs ? "REMAINING READS FROM THE LEDGER" : "ENTIRE PLAN");
        g_object_set_data(G_OBJECT(title), "order-details", GINT_TO_POINTER(1));
        caption(box, "sub",
                "Refresh after reconnecting. Wait for all jobs to stop before using OS eject.");
        if (p->type == jobs)
            caption(
                box, "sub",
                "Recorded and staged files are excluded. Verify migration to check the actual files.");
        guint64 count = 0;
        for (guint i = 0; lines[i]; ++i) {
            g_auto(GStrv) r = fields(lines[i], 3);
            if (!r)
                continue;
            guint n = g_strv_length(r);
            if (!strcmp(r[0], "order") && n >= 4) {
                count = g_ascii_strtoull(r[3], NULL, 10);
                caption(box, "strong", "%s slots    /    %s rounds to cover eligible reads", r[1],
                        r[2]);
                caption(box, "sub",
                        "Each round adds only new files. Select a source to inspect its dependencies.");
            } else if (!strcmp(r[0], "donor") && n >= 12)
                donor_row(p, box, r);
            else if (n == 3) {
                const char *name = !strcmp(r[0], "available")     ? "Available from bound sources"
                                   : !strcmp(r[0], "offline")     ? "Needs a connection"
                                   : !strcmp(r[0], "unavailable") ? "No eligible source"
                                   : !strcmp(r[0], "remaining")   ? "Remaining reads"
                                                                  : NULL;
                if (name) {
                    g_autofree char *bytes = size_text(r[2]);
                    GtkWidget *line = row(box, 8);
                    stretch(caption(line, "sub", "%s", name));
                    caption(line, !strcmp(r[0], "unavailable") && strcmp(r[1], "0") ? "gold" : "mono",
                            "%s files    /    %s", r[1], bytes);
                }
            }
        }
        if (p->type == jobs && count)
            cc_waiting_actions(p, box, scope->source);
        GtkWidget *nav = row(box, 6);
        stretch(caption(nav, "small", "%" G_GUINT64_FORMAT " OUTPUTS    /    %s", count,
                        *scope->source ? source_name(d, scope->source) : "All sources"));
        if (*scope->source)
            action(nav, "All sources", "link", G_CALLBACK(read_order), p);
        scope->total = count;
    }
    guint loaded = 0;
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) r = fields(lines[i], 6);
        if (r && !strcmp(r[0], "dependency")) {
            display_dependency(d, box, r);
            ++loaded;
        }
    }
    if (loaded && scope->start + loaded < scope->total)
        cc_scroll_more(box, G_CALLBACK(read_more), p);
}

static void read_order(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = p->type == jobs ? gtk_editable_get_text(GTK_EDITABLE(p->entry)) : "-";
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    gboolean extend = g_object_get_data(G_OBJECT(button), "continuation") != NULL;
    gboolean retry = g_object_get_data(G_OBJECT(button), "order-retry") != NULL;
    if (extend && !same_order(p, box)) {
        caption(box, "gold", "Scope changed. Request the source order again.");
        return;
    }
    if (d->busy || d->loading || (p->type == jobs && (!g_path_is_absolute(path) || !d->approved))) {
        message(d, "Wait for pending operations. For remaining reads, select the bound archive.");
        if (extend && !retry) {
            GtkWidget *again = action(box, "Retry after pending operations", "link",
                                      G_CALLBACK(read_more), p);
            g_object_set_data(G_OBJECT(again), "order-retry", GINT_TO_POINTER(1));
        }
        return;
    }
    const char *source = g_object_get_data(G_OBJECT(button), "supplier");
    struct order_scope *scope = g_object_get_data(G_OBJECT(p->box), "order-scope");
    GtkSpinButton *slots = g_object_get_data(G_OBJECT(p->box), "order-slots");
    if (extend) {
        if (retry)
            gtk_box_remove(GTK_BOX(box), button);
        scope->start += order_page;
    } else {
        gtk_spin_button_update(slots);
        scope->slots = gtk_spin_button_get_value_as_int(slots);
        scope->start = 0;
        g_strlcpy(scope->source, source ? source : "", sizeof(scope->source));
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
        g_object_set_data_full(G_OBJECT(box), "order-target", g_strdup(path), g_free);
        g_object_set_data_full(G_OBJECT(box), "order-revision", g_strdup(d->snapshot), g_free);
        clear_box(box);
        caption(box, "sub", "Checking the sources for each planned file…");
    }
    g_autofree char *number = g_strdup_printf("%u", scope->slots);
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, scope->start);
    request(d, p, show_order, "source-order", d->project, number, path, offset, "100",
            *scope->source ? scope->source : NULL, NULL);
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
    stretch(action(line, p->type == jobs ? "Order remaining reads" : "Suggest source order",
                   "border", G_CALLBACK(read_order), p));
    if (p->type == jobs)
        cc_order_panel(p, box, slots);
}
