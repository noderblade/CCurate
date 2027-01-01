#include "row_window.h"
#include "ccurate/inspection.h"
#include <math.h>

/* The scrollbar spans the entire result. Keep the viewport and an adjacent
 * range on either side mounted so reading more data does not replace the
 * heading, change selection or steal keyboard focus. */
struct window_rows {
    struct page *owner;
    GtkWidget *list, *above, *below;
    char **args;
    response_fn reply;
    cc_fetch_rows fetch;
    guint64 offset;
    guint batch, buffer, margin;
    guint64 total, wanted, anchor;
    guint length, stride, slot;
    double seek_from, pin_end, restore_y;
    gboolean busy, queued, initial, failed, seeking, hex;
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
        return (int)(r->offset * r->stride);
    return (int)round((double)(MAX_EXTENT - r->length * r->stride) *
                      r->offset / (r->total - r->length));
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
    GtkWidget *frame = gtk_widget_get_ancestor(list, GTK_TYPE_SCROLLED_WINDOW);
    GtkWidget *viewport = frame ? gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(frame)) : NULL;
    if (!GTK_IS_VIEWPORT(viewport))
        return G_SOURCE_REMOVE;
    GtkWidget *content = gtk_viewport_get_child(GTK_VIEWPORT(viewport));
    graphene_rect_t area;
    GtkWidget *first = gtk_widget_get_first_child(list);
    if (!first || !gtk_widget_get_height(first) ||
        !gtk_widget_get_height(gtk_widget_get_last_child(list)) ||
        !gtk_widget_compute_bounds(list, content, &area)) {
        schedule_rows(list);
        return G_SOURCE_REMOVE;
    }
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    guint stride = (gtk_widget_get_height(list) + gtk_box_get_spacing(GTK_BOX(list)) +
                    r->length / 2) / r->length;
    /* A last hex block may contain only one line. Avoid resizing the
     * scrollbar (and moving the thumb) when it enters the window. */
    if (r->hex) {
        stride = gtk_widget_get_height(first);
        if (r->offset + 1 == r->total && GTK_IS_LABEL(first)) {
            int lines = pango_layout_get_line_count(gtk_label_get_layout(GTK_LABEL(first)));
            stride = r->stride ? r->stride : (stride * 16 + lines / 2) / MAX(1, lines);
        }
    }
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
        if (r->hex && p->byte_offset) {
            double within = (p->byte_offset % CC_HEX_BYTES / 16) * r->stride / 16.;
            gtk_adjustment_set_value(y, area.origin.y + within);
            schedule_rows(list);
            return G_SOURCE_REMOVE;
        }
        if (r->offset && gtk_adjustment_get_value(y) < area.origin.y - r->stride) {
            gtk_adjustment_set_value(y, area.origin.y);
            schedule_rows(list);
            return G_SOURCE_REMOVE;
        }
    }

    double top = gtk_adjustment_get_value(y), bottom = top + gtk_adjustment_get_page_size(y);
    double start = area.origin.y, end = start + area.size.height;
    guint64 offset = 0;
    guint64 after = r->offset + r->length;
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
        offset = r->anchor / r->batch * r->batch;
        if (offset >= r->offset && offset < after)
            return G_SOURCE_REMOVE;
        /* Fill nearby gaps without discarding the user's existing selection. */
        if (r->hex && !r->seeking && offset >= after && offset - r->offset < r->buffer)
            offset = after;
    } else if (r->offset && top < start + r->margin * r->stride) {
        offset = r->offset - MIN(r->offset, r->batch);
    } else if (after < r->total && bottom > end - r->margin * r->stride) {
        offset = after;
    } else {
        return G_SOURCE_REMOVE;
    }
    if (p->directory_request || p->desk->loading || p->desk->busy ||
        (r->fetch && g_object_get_data(G_OBJECT(p->box), "pending-read"))) {
        schedule_rows(list);
        return G_SOURCE_REMOVE;
    }
    r->wanted = offset;
    r->busy = TRUE;
    g_object_set_data(G_OBJECT(p->header), "fetching-rows", list);
    if (r->fetch) {
        r->fetch(p, list, offset);
    } else {
        g_free(r->args[r->slot]);
        r->args[r->slot] = g_strdup_printf("%" G_GUINT64_FORMAT, offset);
        submit(p->desk, p, r->reply, (const char **)r->args);
    }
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

static void mount_window(struct window_rows *r, GtkWidget *parent, guint64 offset, guint batch)
{
    GtkWidget *list = r->list;
    r->offset = offset;
    r->batch = batch;
    /* Hex reads one 256-byte label per request. Keep several blocks on
     * both sides for keyboard scrolling and a short final block. */
    r->buffer = r->hex ? 12 : 3 * batch;
    r->margin = r->hex ? 2 : MIN(14, batch / 3);
    g_object_set_data_full(G_OBJECT(list), "rows", r, release_rows);
    GtkWidget *box = column(parent, 0);
    r->above = column(box, 0);
    r->below = column(box, 0);
    GtkWidget *frame = gtk_widget_get_ancestor(parent, GTK_TYPE_SCROLLED_WINDOW);
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    g_signal_connect_object(y, "changed", G_CALLBACK(schedule_rows), list, G_CONNECT_SWAPPED);
    g_signal_connect_object(y, "value-changed", G_CALLBACK(schedule_rows), list, G_CONNECT_SWAPPED);
    g_signal_connect(list, "map", G_CALLBACK(schedule_rows), NULL);
    gtk_box_insert_child_after(GTK_BOX(box), list, r->above);
}

static void helper_window(struct page *p, GtkWidget *parent, GtkWidget *list, guint64 total,
                          guint64 first, guint length, cc_fetch_rows fetch, gboolean hex)
{
    if (!length || (total <= length && (!hex || !p->byte_offset)) || first + length > total) {
        gtk_box_append(GTK_BOX(parent), list);
        return;
    }
    struct window_rows *r = g_new0(struct window_rows, 1);
    r->owner = p;
    r->length = length;
    r->list = list;
    r->total = total;
    r->fetch = fetch;
    r->hex = hex;
    r->initial = TRUE;
    r->restore_y = -1;
    mount_window(r, parent, first, length);
}

void cc_rows_aux(struct page *p, GtkWidget *parent, GtkWidget *list, guint64 total, guint64 first,
                 guint length, cc_fetch_rows fetch)
{
    helper_window(p, parent, list, total, first, length, fetch, FALSE);
}

void cc_rows_hex(struct page *p, GtkWidget *parent, GtkWidget *list, guint64 size,
                 cc_fetch_rows fetch)
{
    guint64 total = (size + CC_HEX_BYTES - 1) / CC_HEX_BYTES;
    helper_window(p, parent, list, total, p->byte_offset / CC_HEX_BYTES, 1, fetch, TRUE);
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
    g_object_set_data(G_OBJECT(p->header), "rows-window", r);
    mount_window(r, p->content, p->offset, CC_VISIBLE_ROWS);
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

void cc_rows_problem(GtkWidget *list, const char *reason)
{
    struct window_rows *r = g_object_get_data(G_OBJECT(list), "rows");
    if (r) {
        r->failed = TRUE;
        message(r->owner->desk, reason ? reason : "The result changed. Refresh to reload this view.");
    }
}

static void merge(struct window_rows *r, GtkWidget *more, guint64 offset, guint count)
{
    g_autoptr(GtkWidget) incoming = g_object_ref_sink(more);
    if (!r)
        return;
    if (r->wanted != offset || !count || offset + count > r->total ||
        (r->fetch && count != MIN(r->total - offset, r->batch))) {
        cc_rows_problem(r->list, NULL);
        return;
    }
    GtkWidget *frame = gtk_widget_get_ancestor(r->list, GTK_TYPE_SCROLLED_WINDOW);
    if (!frame)
        return;
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(frame));
    GtkWidget *content = gtk_viewport_get_child(GTK_VIEWPORT(viewport));
    double top = gtk_adjustment_get_value(y);
    if (compressed(r) && !r->seeking) {
        /* A drag can leave the mounted rows while an adjacent range is
         * in flight. Its height correction belongs to the old viewport. */
        graphene_rect_t area;
        if (gtk_widget_compute_bounds(r->list, content, &area) &&
            (top > area.origin.y + area.size.height ||
             top + gtk_adjustment_get_page_size(y) < area.origin.y)) {
            cc_rows_finished(r->list);
            return;
        }
    }
    double start = gap_before(r);
    guint64 previous = r->offset;
    gboolean at_end = top + gtk_adjustment_get_page_size(y) >= gtk_adjustment_get_upper(y) - 1;
    gboolean prepend = offset + count == r->offset;
    GtkBox *target = GTK_BOX(r->list);
    if (!prepend && offset != r->offset + r->length) {
        clear_box(r->list);
        r->length = 0;
        r->offset = offset;
    }
    if (prepend)
        r->offset = offset;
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
    if (r->length > r->buffer) {
        guint n = prepend ? (r->length - 1) % r->batch + 1 : r->batch;
        for (guint i = 0; i < n; i++)
            gtk_box_remove(target, prepend ? gtk_widget_get_last_child(r->list)
                                           : gtk_widget_get_first_child(r->list));
        if (!prepend)
            r->offset += n;
        r->length -= n;
    }
    if (!r->fetch)
        r->owner->offset = r->offset;
    resize_gaps(r);
    if (at_end && r->offset + r->length == r->total) {
        r->pin_end = top;
    } else if (compressed(r)) {
        if (r->seeking) {
            /* Don't move a thumb that the user has dragged on meanwhile. */
            if (fabs(top - r->seek_from) < 1) {
                graphene_rect_t area;
                if (gtk_widget_compute_bounds(r->above, content, &area)) {
                    double position = area.origin.y + gap_before(r) +
                                      (r->anchor - r->offset) * r->stride;
                    gtk_adjustment_set_value(y, r->anchor ? position : 0);
                }
            }
        } else {
            /* Replacing a compressed gap with full-height rows must leave
             * the first visible file at the same position in the window. */
            double shift = gap_before(r) - start - ((gint64)r->offset - (gint64)previous) * r->stride;
            gtk_adjustment_set_value(y, top + shift);
        }
    }
    r->busy = FALSE;
    schedule_rows(r->list);
}

guint64 cc_rows_requested(GtkWidget *list)
{
    struct window_rows *r = g_object_get_data(G_OBJECT(list), "rows");
    return r ? r->wanted : 0;
}

void cc_rows_update(GtkWidget *list, GtkWidget *more, guint64 offset, guint count)
{
    merge(g_object_get_data(G_OBJECT(list), "rows"), more, offset, count);
}

void cc_rows_merge(struct page *p, GtkWidget *more, guint64 offset, guint count)
{
    merge(g_object_get_data(G_OBJECT(p->header), "rows-window"), more, offset, count);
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
