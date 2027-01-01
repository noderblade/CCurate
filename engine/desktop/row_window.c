#include "row_window.h"
#include "ccurate/base.h"
#include <math.h>

/* The scrollbar spans the entire result. Keep the viewport and an adjacent
 * range on either side mounted so reading more data does not replace the
 * heading, change selection or steal keyboard focus. */
struct window_rows {
    struct page *owner;
    GtkWidget *list, *above, *below;
    char **args;
    response_fn reply;
    guint64 total, wanted, anchor;
    guint length, stride, slot;
    double seek_from, pin_end, restore_y;
    gboolean busy, queued, initial, failed, seeking;
};

static void release_rows(gpointer data)
{
    struct window_rows *r = data;
    g_strfreev(r->args);
    g_free(r);
}

static GtkAdjustment *vertical(struct page *p)
{
    return gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
}

/* GTK translates children with single-precision coordinates. Keep the
 * entire allocation within pixel precision, even at 400% zoom. Reserve
 * the real height of mounted rows and divide the remaining pixels between
 * the two gaps. The scroll range stays constant as rows are recycled. */
enum { MAX_EXTENT = 8000000 };

static gboolean compressed(const struct window_rows *r)
{
    return r->stride && r->total > MAX_EXTENT / r->stride;
}

static int gap_before(const struct window_rows *r)
{
    if (!compressed(r))
        return (int)(r->owner->offset * r->stride);
    return (int)round((double)(MAX_EXTENT - r->length * r->stride) *
                      r->owner->offset / (r->total - r->length));
}

static void resize_gaps(struct window_rows *r)
{
    int before = gap_before(r);
    int total = compressed(r) ? MAX_EXTENT : (int)(r->total * r->stride);
    gtk_widget_set_size_request(r->above, -1, before);
    gtk_widget_set_size_request(r->below, -1, total - before - (int)(r->length * r->stride));
}

static void schedule_rows(GtkWidget *list);

static gboolean inspect_scroll(GtkWidget *list, GdkFrameClock *clock, gpointer unused)
{
    (void)clock;
    (void)unused;
    struct window_rows *r = g_object_get_data(G_OBJECT(list), "rows");
    r->queued = FALSE;
    if (r->busy || r->failed || !gtk_widget_get_mapped(list))
        return G_SOURCE_REMOVE;
    struct page *p = r->owner;
    if (!gtk_widget_is_ancestor(list, p->content))
        return G_SOURCE_REMOVE;
    graphene_rect_t area;
    GtkWidget *first = gtk_widget_get_first_child(list);
    if (!first || !gtk_widget_get_height(first) ||
        !gtk_widget_get_height(gtk_widget_get_last_child(list)) ||
        !gtk_widget_compute_bounds(list, p->content, &area)) {
        schedule_rows(list);
        return G_SOURCE_REMOVE;
    }
    GtkAdjustment *y = vertical(p);
    guint stride = (gtk_widget_get_height(list) + gtk_box_get_spacing(GTK_BOX(list)) +
                    r->length / 2) / r->length;
    if (!stride)
        return G_SOURCE_REMOVE;
    if (stride != r->stride) {
        r->stride = stride;
        resize_gaps(r);
        schedule_rows(list);
        return G_SOURCE_REMOVE;
    }
    if (r->pin_end > 0) {
        /* The horizontal scrollbar may have appeared with the new rows. */
        if (gtk_adjustment_get_value(y) >= r->pin_end - 1)
            gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
        r->pin_end = 0;
    }
    if (r->initial) {
        /* The first allocation only spans the initial batch. Restoring
         * earlier would clamp a visit to the end of that partial extent. */
        if (gtk_widget_get_height(r->above) != gap_before(r)) {
            schedule_rows(list);
            return G_SOURCE_REMOVE;
        }
        r->initial = FALSE;
        if (r->restore_y >= 0) {
            gtk_adjustment_set_value(y, r->restore_y);
            schedule_rows(list);
            return G_SOURCE_REMOVE;
        }
        if (p->offset && gtk_adjustment_get_value(y) < area.origin.y - r->stride) {
            gtk_adjustment_set_value(y, area.origin.y);
            schedule_rows(list);
            return G_SOURCE_REMOVE;
        }
    }

    double top = gtk_adjustment_get_value(y), bottom = top + gtk_adjustment_get_page_size(y);
    double start = area.origin.y, end = start + area.size.height;
    guint64 offset = 0;
    guint64 after = p->offset + r->length;
    r->seeking = FALSE;
    if (bottom < start || top > end) {
        double base = start - gtk_widget_get_height(r->above);
        guint64 target = (guint64)MAX(0., (top - base) / r->stride);
        if (compressed(r)) {
            double range = gtk_adjustment_get_upper(y) - gtk_adjustment_get_page_size(y);
            double fraction = CLAMP(top / MAX(1., range), 0., 1.);
            target = (guint64)round(fraction * (r->total - 1));
            r->seeking = TRUE;
            r->seek_from = top;
        }
        if (bottom >= gtk_adjustment_get_upper(y) - 1)
            target = r->total - 1;
        else if (top < 1)
            target = 0;
        r->anchor = MIN(target, r->total - 1);
        offset = r->anchor / CC_VISIBLE_ROWS * CC_VISIBLE_ROWS;
        if (offset >= p->offset && offset < after)
            return G_SOURCE_REMOVE;
    } else if (p->offset && top < start + 14 * r->stride) {
        offset = p->offset - MIN(p->offset, CC_VISIBLE_ROWS);
    } else if (after < r->total && bottom > end - 14 * r->stride) {
        offset = after;
    } else {
        return G_SOURCE_REMOVE;
    }
    if (p->directory_request || p->desk->loading || p->desk->busy) {
        schedule_rows(list);
        return G_SOURCE_REMOVE;
    }
    r->wanted = offset;
    r->busy = TRUE;
    g_free(r->args[r->slot]);
    r->args[r->slot] = g_strdup_printf("%" G_GUINT64_FORMAT, offset);
    g_object_set_data(G_OBJECT(p->header), "fetching-rows", list);
    submit(p->desk, p, r->reply, (const char **)r->args);
    g_object_set_data(G_OBJECT(p->header), "fetching-rows", NULL);
    return G_SOURCE_REMOVE;
}

static void schedule_rows(GtkWidget *list)
{
    struct window_rows *r = g_object_get_data(G_OBJECT(list), "rows");
    if (r && !r->queued && !r->failed && !r->busy && gtk_widget_get_mapped(list)) {
        r->queued = TRUE;
        gtk_widget_add_tick_callback(list, inspect_scroll, NULL, NULL);
    }
}

void cc_rows_start(struct page *p, GtkWidget *list, guint64 total, guint length, response_fn reply)
{
    char **args = g_object_get_data(G_OBJECT(p->box), "listing-request");
    if (!length || total <= length || !args || p->offset + length > total) {
        gtk_box_append(GTK_BOX(p->content), list);
        return;
    }
    struct window_rows *r = g_new0(struct window_rows, 1);
    r->owner = p;
    r->length = length;
    r->list = list;
    r->total = total;
    r->reply = reply;
    r->initial = TRUE;
    r->restore_y = -1;
    r->args = g_strdupv(args);
    const char *verb = args[1];
    r->slot = !strcmp(verb, "directory") ? 7 : !strcmp(verb, "pair") ? 6 :
              !strcmp(verb, "content") || !strcmp(verb, "plan-tree") ? 4 : 5;
    if (!strcmp(verb, "plan-tree") && r->args[6]) {
        g_free(r->args[6]);
        r->args[6] = NULL;
    }
    g_object_set_data_full(G_OBJECT(list), "rows", r, release_rows);
    g_object_set_data(G_OBJECT(p->header), "rows-window", r);
    GtkWidget *box = column(p->content, 0);
    r->above = column(box, 0);
    r->below = column(box, 0);
    g_signal_connect_object(vertical(p), "changed", G_CALLBACK(schedule_rows), list, G_CONNECT_SWAPPED);
    g_signal_connect_object(vertical(p), "value-changed", G_CALLBACK(schedule_rows), list,
                            G_CONNECT_SWAPPED);
    g_signal_connect(list, "map", G_CALLBACK(schedule_rows), NULL);
    gtk_box_insert_child_after(GTK_BOX(box), list, r->above);
}

gboolean cc_rows_restore(GtkWidget *list, double position)
{
    struct window_rows *r = g_object_get_data(G_OBJECT(list), "rows");
    if (r)
        r->restore_y = position;
    return r != NULL;
}

/* A later request can supersede an in-flight read without replacing its
 * list. Only wake the exact list that submitted it, never a new result. */
void cc_rows_finished(GtkWidget *list)
{
    struct window_rows *r = g_object_get_data(G_OBJECT(list), "rows");
    if (r && r->busy) {
        r->busy = FALSE;
        schedule_rows(list);
    }
}

void cc_rows_error(struct page *p, const char *reason)
{
    struct window_rows *r = g_object_get_data(G_OBJECT(p->header), "rows-window");
    if (r)
        r->failed = TRUE;
    message(p->desk, reason ? reason : "The result changed. Refresh to reload this view.");
}

void cc_rows_merge(struct page *p, GtkWidget *more, guint64 offset, guint count)
{
    g_autoptr(GtkWidget) incoming = g_object_ref_sink(more);
    struct window_rows *r = g_object_get_data(G_OBJECT(p->header), "rows-window");
    if (!r || r->wanted != offset || !count || offset + count > r->total) {
        cc_rows_error(p, NULL);
        return;
    }
    GtkAdjustment *y = vertical(p);
    double top = gtk_adjustment_get_value(y);
    if (compressed(r) && !r->seeking) {
        /* A drag can leave the mounted rows while an adjacent range is
         * in flight. Its height correction belongs to the old viewport. */
        graphene_rect_t area;
        if (gtk_widget_compute_bounds(r->list, p->content, &area) &&
            (top > area.origin.y + area.size.height ||
             top + gtk_adjustment_get_page_size(y) < area.origin.y)) {
            cc_rows_finished(r->list);
            return;
        }
    }
    double start = gap_before(r);
    guint64 previous = p->offset;
    gboolean at_end = top + gtk_adjustment_get_page_size(y) >= gtk_adjustment_get_upper(y) - 1;
    gboolean prepend = offset + count == p->offset;
    GtkBox *target = GTK_BOX(r->list);
    if (!prepend && offset != p->offset + r->length) {
        clear_box(r->list);
        r->length = 0;
        p->offset = offset;
    }
    if (prepend)
        p->offset = offset;
    GtkWidget *w;
    while ((w = prepend ? gtk_widget_get_last_child(incoming) : gtk_widget_get_first_child(incoming))) {
        g_object_ref(w);
        gtk_box_remove(GTK_BOX(incoming), w);
        if (prepend)
            gtk_box_prepend(target, w);
        else
            gtk_box_append(target, w);
        g_object_unref(w);
    }
    r->length += count;
    if (r->length > 3 * CC_VISIBLE_ROWS) {
        guint n = prepend ? (r->length - 1) % CC_VISIBLE_ROWS + 1 : CC_VISIBLE_ROWS;
        for (guint i = 0; i < n; i++)
            gtk_box_remove(target, prepend ? gtk_widget_get_last_child(r->list)
                                           : gtk_widget_get_first_child(r->list));
        if (!prepend)
            p->offset += n;
        r->length -= n;
    }
    resize_gaps(r);
    if (at_end && p->offset + r->length == r->total) {
        r->pin_end = top;
    } else if (compressed(r)) {
        if (r->seeking) {
            /* Don't move a thumb that the user has dragged on meanwhile. */
            if (fabs(top - r->seek_from) < 1) {
                graphene_rect_t area;
                if (gtk_widget_compute_bounds(r->above, p->content, &area)) {
                    double position = area.origin.y + gap_before(r) +
                                      (r->anchor - p->offset) * r->stride;
                    gtk_adjustment_set_value(y, r->anchor ? position : 0);
                }
            }
        } else {
            /* Replacing a compressed gap with full-height rows must leave
             * the first visible file at the same position in the window. */
            double shift = gap_before(r) - start - ((double)p->offset - previous) * r->stride;
            gtk_adjustment_set_value(y, top + shift);
        }
    }
    r->busy = FALSE;
    schedule_rows(r->list);
}

gboolean cc_row_visible(GtkWidget *row_widget)
{
    GtkWidget *frame = gtk_widget_get_ancestor(row_widget, GTK_TYPE_SCROLLED_WINDOW);
    graphene_rect_t area;
    return frame && gtk_widget_get_mapped(row_widget) &&
           gtk_widget_compute_bounds(row_widget, frame, &area) &&
           area.origin.y + area.size.height > 0 && area.origin.y < gtk_widget_get_height(frame);
}

guint cc_screen_rows(struct page *p)
{
    struct window_rows *r = g_object_get_data(G_OBJECT(p->header), "rows-window");
    GtkWidget *first = p->table ? gtk_widget_get_first_child(p->table) : NULL;
    int height = r && r->stride ? (int)r->stride : first ? gtk_widget_get_height(first) : 0;
    return (guint)MAX(1., gtk_adjustment_get_page_size(vertical(p)) / MAX(height, 1) - 1);
}
