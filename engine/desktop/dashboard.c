#include "ccurate/review_reply.h"
#include "row_window.h"
#include "chart_style.h"
#include "compare_chart.h"
#include "statistics.h"
#include "ui.h"
#include "usage.h"
#include "usage_model.h"
#include <math.h>

struct point {
    double x, y;
};

struct edge {
    unsigned a, b;
    guint64 bytes, elsewhere, groups, exclusive;
};

struct plot {
    gboolean graph, treemap;
    struct cc_chart_style style;
    GtkWidget *canvas, *focus, *minimum, *summary;
    guint highlighted, selected;
    struct point *nodes;
    int width, height;
    GtkWidget *selection;
    struct cc_compare_view *view;
    guint focus_id;
    double threshold;
    GPtrArray *labels;
    GArray *edges;
    double max, total;
    char *text;
    struct desk *desk;
    struct cc_compare_actions *actions;
    GPtrArray *ids, *targets;
    struct page *usage_tab;
    GtkWidget *buckets;
    cairo_rectangle_t *bounds;
};

static void free_plot(gpointer data)
{
    struct plot *plot = data;
    g_array_unref(plot->edges);
    g_ptr_array_unref(plot->labels);
    g_free(plot->text);
    g_free(plot->nodes);
    g_ptr_array_unref(plot->ids);
    g_clear_pointer(&plot->targets, g_ptr_array_unref);
    g_free(plot->bounds);
    g_free(plot);
}

static struct point position(guint i, guint n, double w, double h)
{
    double angle = ((double)i / n) * 2 * G_PI - G_PI / 2;
    return (struct point){w / 2 + cos(angle) * (w * .36), h / 2 + sin(angle) * (h * .38)};
}

/* The source order is immutable for a rendered plot. Reuse coordinates
 * across motion events and repainting instead of computing them per link. */
static struct point *coordinates(struct plot *plot, int w, int h)
{
    if (!plot->nodes || w != plot->width || h != plot->height) {
        plot->width = w;
        plot->height = h;
        if (!plot->nodes)
            plot->nodes = g_new(struct point, plot->ids->len);
        for (guint i = 0; i < plot->ids->len; ++i)
            plot->nodes[i] = position(i, plot->ids->len, w, h);
    }
    return plot->nodes;
}

/* Reserve a clickable segment between two adjacent nodes even when
 * every checked source has a neighbor on each side. */
static double node_radius(guint n, double w, double h, double zoom)
{
    double normal = 22. * zoom;
    return n < 2 ? normal : MIN(normal, .24 * MIN(w, h) * sin(G_PI / n));
}

static void draw_blocks(cairo_t *cr, struct plot *plot, guint start, guint end, double x, double y,
                        double w, double h, double total)
{
    if (start >= end || total <= 0 || w < 1 || h < 1)
        return;
    if (end - start == 1) {
        if (plot->bounds)
            plot->bounds[start] = (cairo_rectangle_t){x, y, w, h};
        GdkRGBA color = cc_chart_series(&plot->style, start);
        gdk_cairo_set_source_rgba(cr, &color);
        cairo_rectangle(cr, x, y, w - 1, h - 1);
        cairo_fill(cr);
        double z = plot->style.zoom;
        if (w > 35 * z && h > 20 * z) {
            cairo_save(cr);
            cairo_rectangle(cr, x + 4, y + 1, w - 8, h - 2);
            cairo_clip(cr);
            gdk_cairo_set_source_rgba(cr, &plot->style.color[role_tab]);
            cc_chart_label(plot->canvas, cr, g_ptr_array_index(plot->labels, start), x + w / 2,
                           y + h / 2, w - 8, 13 * z);
            cairo_restore(cr);
        }
        return;
    }
    guint mid = start;
    double sum = 0;
    do {
        sum += g_array_index(plot->edges, struct edge, mid++).bytes;
    } while (mid + 1 < end && sum < total / 2);
    double frac = sum / total;
    if (w > h) {
        draw_blocks(cr, plot, start, mid, x, y, w * frac, h, sum);
        draw_blocks(cr, plot, mid, end, x + w * frac, y, w * (1 - frac), h, total - sum);
    } else {
        draw_blocks(cr, plot, start, mid, x, y, w, h * frac, sum);
        draw_blocks(cr, plot, mid, end, x, y + h * frac, w, h * (1 - frac), total - sum);
    }
}

static gboolean visible_edge(const struct plot *plot, const struct edge *e)
{
    return e->bytes && e->bytes >= plot->threshold &&
           (!plot->focus_id || e->a + 1 == plot->focus_id || e->b + 1 == plot->focus_id);
}

static void draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
    struct plot *plot = data;
    double r = .39 * MIN(w, h);
    double angle = -G_PI / 2;
    guint n = plot->labels->len;
    GtkWidget *canvas = GTK_WIDGET(area);
    cc_chart_theme(&plot->style, plot->desk);
    const GdkRGBA *c = plot->style.color;
    double z = plot->style.zoom;
    if (plot->treemap) {
        if (plot->bounds)
            memset(plot->bounds, 0, n * sizeof(*plot->bounds));
        draw_blocks(cr, plot, 0, n, 0, 0, w, h, plot->total);
        return;
    }
    if (!plot->graph) {
        gdk_cairo_set_source_rgba(cr, &c[role_line]);
        cairo_set_line_width(cr, r / 4);
        cairo_arc(cr, w / 2., h / 2., r, 0, 2 * G_PI);
        cairo_stroke(cr);
    }
    struct point *nodes = plot->graph ? coordinates(plot, w, h) : NULL;
    guint emphasized = plot->highlighted ? plot->highlighted : plot->selected;
    double radius = node_radius(n, w, h, z);
    for (guint i = 0; i < plot->edges->len; i++) {
        struct edge e = g_array_index(plot->edges, struct edge, i);
        GdkRGBA series = cc_chart_series(&plot->style, i);
        if (!visible_edge(plot, &e))
            continue;
        if (plot->graph) {
            struct point a = nodes[e.a];
            struct point b = nodes[e.b];
            GdkRGBA stroke = c[emphasized == i + 1 ? role_gold : role_blue];
            if (emphasized != i + 1)
                stroke.alpha = plot->highlighted ? .25 : .72;
            gdk_cairo_set_source_rgba(cr, &stroke);
            cairo_set_line_width(cr, MIN(MAX(1., radius), z * (1 + sqrt(e.bytes / plot->max) * 8)));
            cairo_move_to(cr, a.x, a.y);
            cairo_line_to(cr, b.x, b.y);
            cairo_stroke(cr);
            if (n <= 5 || emphasized == i + 1 || (plot->focus_id && n <= 10)) {
                g_autofree char *size = g_format_size_full(e.bytes, G_FORMAT_SIZE_IEC_UNITS);
                double x = CLAMP((a.x + b.x) / 2, 53 * z, w - 53 * z);
                double y = CLAMP((a.y + b.y) / 2, 11 * z, h - 11 * z);
                gdk_cairo_set_source_rgba(cr, &c[role_tab]);
                cairo_rectangle(cr, x - 53 * z, y - 11 * z, 106 * z, 22 * z);
                cairo_fill(cr);
                gdk_cairo_set_source_rgba(cr, &c[role_blue]);
                cc_chart_label(canvas, cr, size, x, y, 104 * z, 13 * z);
            }
        } else {
            gdk_cairo_set_source_rgba(cr, &series);
            double end = angle + (2 * G_PI * e.bytes / plot->total);
            cairo_arc(cr, w / 2., h / 2., r, angle, end);
            cairo_stroke(cr);
            angle = end;
        }
    }
    if (!plot->graph) {
        gdk_cairo_set_source_rgba(cr, &c[role_blue]);
        cc_chart_label(canvas, cr, plot->text, w / 2., h / 2., 1.65 * r, 20 * z);
    } else
        for (guint i = 0; i < n; i++) {
            struct point a = nodes[i];
            GdkRGBA series = cc_chart_series(&plot->style, i);
            gdk_cairo_set_source_rgba(cr, &series);
            gboolean focused = plot->focus_id == i + 1;
            cairo_arc(cr, a.x, a.y, focused ? 22. * z : MAX(.5, radius), 0, G_PI * 2);
            cairo_fill(cr);
            if (radius >= 8. * z || focused) {
                gdk_cairo_set_source_rgba(cr, &c[role_tab]);
                cc_chart_label(canvas, cr, g_ptr_array_index(plot->labels, i), a.x, a.y,
                               1.95 * (focused ? 22. * z : radius),
                               focused ? 16 * z : MIN(16. * z, radius));
            }
        }
}

static struct plot *chart(struct desk *d, GtkWidget *box, gboolean graph, const char *title)
{
    struct plot *plot = g_new0(struct plot, 1);
    plot->edges = g_array_new(FALSE, FALSE, sizeof(struct edge));
    plot->labels = g_ptr_array_new_with_free_func(g_free);
    plot->ids = g_ptr_array_new_with_free_func(g_free);
    plot->text = g_strdup(title);
    plot->graph = graph;
    GtkWidget *area = put(box, gtk_drawing_area_new(), NULL);
    plot->canvas = area;
    plot->desk = d;
    gtk_widget_add_css_class(area, graph ? "graph-canvas" : "ring-canvas");
    gtk_widget_set_size_request(area, graph ? 430 : 225, graph ? 340 : 225);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), draw, plot, free_plot);
    return plot;
}

static void edge(struct plot *plot, guint a, guint b, guint64 bytes)
{
    struct edge e = {.a = a, .b = b, .bytes = bytes};
    g_array_append_val(plot->edges, e);
    plot->max = MAX(plot->max, bytes);
    plot->total += bytes;
}

static GtkWidget *card(GtkWidget *parent, const char *heading)
{
    GtkWidget *box = stretch(column(parent, 13));
    gtk_widget_add_css_class(box, "card");
    caption(box, "strong", "%s", heading);
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    return box;
}

static guint source_number(struct plot *plot, const char *id)
{
    for (guint i = 0; i < plot->ids->len; i++) {
        if (!strcmp(g_ptr_array_index(plot->ids, i), id))
            return i;
    }
    return plot->ids->len;
}

static void pair_clicked(GtkWidget *button, gpointer data)
{
    filter_matches(data, g_object_get_data(G_OBJECT(button), "a"),
                   g_object_get_data(G_OBJECT(button), "b"));
}

static GtkWidget *pair_button(struct desk *d, const char *name, const char *a, const char *b)
{
    GtkWidget *button = action(NULL, name, "link", G_CALLBACK(pair_clicked), d);
    g_object_set_data_full(G_OBJECT(button), "a", g_strdup(a), g_free);
    g_object_set_data_full(G_OBJECT(button), "b", g_strdup(b), g_free);
    return button;
}

static void measure(struct desk *d, GtkWidget *box, const char *name, guint64 bytes,
                    const char *style, const char *key)
{
    g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
    GtkWidget *line = row(box, 12);
    stretch(caption(line, g_str_has_prefix(name, "●") ? style : NULL, "%s", name));
    if (*key == '?') {
        GtkWidget *button = put(line, pair_button(d, size, "", key), "metric-link");
        g_autofree char *hint = g_strdup_printf("Show files    /    %s    /    %s", name, size);
        cc_control_name(button, hint);
    } else {
        put(line, cc_statistics_link(d, NULL, key, size), NULL);
    }
}

static guint hit_edge(struct plot *plot, double x, double y)
{
    double w = gtk_widget_get_width(plot->canvas), h = gtk_widget_get_height(plot->canvas);
    struct point *nodes = coordinates(plot, w, h);
    double tolerance = 12 * cc_chart_zoom(plot->desk);
    double best = tolerance * tolerance;
    guint chosen = 0;
    for (guint i = 0; i < plot->edges->len; i++) {
        const struct edge *e = &g_array_index(plot->edges, struct edge, i);
        if (!visible_edge(plot, e))
            continue;
        struct point a = nodes[e->a];
        struct point b = nodes[e->b];
        double dx = b.x - a.x, dy = b.y - a.y;
        double t = ((x - a.x) * dx + (y - a.y) * dy) / (dx * dx + dy * dy);
        double ex = a.x + t * dx - x, ey = a.y + t * dy - y;
        double dist = ex * ex + ey * ey;
        if (t > 0 && t < 1 && dist < best) {
            best = dist;
            chosen = i + 1;
        }
    }
    return chosen;
}

static char *coverage_text(guint64 shared, char **source);
static GtkWidget *group_button(struct plot *plot, const char *title, const char *metric,
                               const char *value);

/* Keep the checked source order with the result, regardless of later changes
 * in focus, open tabs or the list of sources attached to the project. */
static char *group_query(struct plot *plot, const char *metric, const char *value)
{
    GString *query = g_string_new("@groups:");
    g_string_append_printf(query, "%s:%s", metric, value);
    for (guint i = 0; i < plot->ids->len; ++i) {
        g_string_append_printf(query, ":%s", (char *)g_ptr_array_index(plot->ids, i));
    }
    return g_string_free(query, FALSE);
}

static void graph_summary(struct plot *plot)
{
    g_autofree char *message = NULL;
    if (plot->highlighted) {
        struct edge e = g_array_index(plot->edges, struct edge, plot->highlighted - 1);
        g_autofree char *size = g_format_size_full(e.bytes, G_FORMAT_SIZE_IEC_UNITS);
        char **a = lookup(plot->desk, g_ptr_array_index(plot->ids, e.a));
        char **b = lookup(plot->desk, g_ptr_array_index(plot->ids, e.b));
        if (a && b) {
            g_autofree char *left = coverage_text(e.bytes, a);
            g_autofree char *right = coverage_text(e.bytes, b);
            g_autofree char *amount = g_format_size_full(e.elsewhere, G_FORMAT_SIZE_IEC_UNITS);
            g_autofree char *extra = e.elsewhere == G_MAXUINT64
                                         ? g_strdup("")
                                         : g_strdup_printf("    ·    %s also on others", amount);
            g_autofree char *text = g_strdup_printf("%s  %s    ↔    %s  %s      /      %s shared%s",
                                                    a[label], left, b[label], right, size, extra);
            message = g_utf8_make_valid(text, -1);
        }
    }
    if (!message) {
        guint shown = 0, nonzero = 0;
        for (guint i = 0; i < plot->edges->len; i++) {
            struct edge e = g_array_index(plot->edges, struct edge, i);
            nonzero += !!e.bytes;
            shown += visible_edge(plot, &e);
        }
        g_autofree char *size =
            g_format_size_full((guint64)plot->threshold, G_FORMAT_SIZE_IEC_UNITS);
        message = g_strdup_printf("%u %s shown    ·    %u hidden    ·    %u with no verified "
                                  "overlap    /    Minimum %u%% (%s)",
                                  shown, shown == 1 ? "link" : "links", nonzero - shown,
                                  plot->ids->len * (plot->ids->len - 1) / 2 - nonzero,
                                  plot->view->minimum, size);
    }
    gtk_label_set_text(GTK_LABEL(plot->summary), message);
    gtk_widget_set_tooltip_text(plot->summary, message);
    gtk_widget_queue_draw(plot->canvas);
}

static void highlight_edge(GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
    (void)controller;
    struct plot *plot = data;
    guint id = hit_edge(plot, x, y);
    if (id != plot->highlighted) {
        plot->highlighted = id;
        graph_summary(plot);
    }
}

static void leave_edge(GtkEventControllerMotion *controller, gpointer data)
{
    (void)controller;
    struct plot *plot = data;
    plot->highlighted = 0;
    graph_summary(plot);
}

static void graph_filter(GtkWidget *control, gpointer data)
{
    (void)control;
    struct plot *plot = data;
    plot->focus_id = gtk_drop_down_get_selected(GTK_DROP_DOWN(plot->focus));
    if (plot->focus_id > plot->ids->len)
        plot->focus_id = 0;
    struct cc_compare_view *view = plot->view;
    g_strlcpy(view->focus, plot->focus_id ? plot->ids->pdata[plot->focus_id - 1] : "",
              sizeof(view->focus));
    view->minimum = (guint)round(gtk_range_get_value(GTK_RANGE(plot->minimum)));
    plot->threshold = plot->max * (view->minimum / 100.);
    plot->highlighted = 0;
    graph_summary(plot);
}

static void focus_source(GObject *control, GParamSpec *spec, gpointer data)
{
    (void)spec;
    graph_filter(GTK_WIDGET(control), data);
}

/* A chosen pair belongs to the comparison tab. Keep UUIDs across block
 * changes. A different scope or catalog publication resolves them afresh. */
static void select_pair(struct plot *plot, const char *pair)
{
    plot->selected = 0;
    clear_box(plot->selection);
    gtk_widget_set_visible(plot->selection, FALSE);
    gtk_widget_queue_draw(plot->canvas);
    if (!pair)
        return;
    g_auto(GStrv) ids = g_strsplit(pair, ",", 3);
    if (g_strv_length(ids) != 2)
        return;
    guint a = source_number(plot, ids[0]), b = source_number(plot, ids[1]);
    if (a >= plot->ids->len || b >= plot->ids->len)
        return;
    char **sa = lookup(plot->desk, ids[0]), **sb = lookup(plot->desk, ids[1]);
    if (!sa || !sb)
        return;
    /* Matrix cells can select a pair with no verified overlap. Such
     * pairs have no edge but still retain their selected endpoints. */
    struct edge e = {.elsewhere = G_MAXUINT64};
    for (guint i = 0; i < plot->edges->len; ++i) {
        struct edge candidate = g_array_index(plot->edges, struct edge, i);
        if (candidate.a == MIN(a, b) && candidate.b == MAX(a, b)) {
            e = candidate;
            plot->selected = i + 1;
            break;
        }
    }
    gtk_widget_set_visible(plot->selection, TRUE);
    g_autofree char *left = coverage_text(e.bytes, sa);
    g_autofree char *right = coverage_text(e.bytes, sb);
    g_autofree char *size = g_format_size_full(e.bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *title = g_strdup_printf(
        "Selected   %s  %s    ↔    %s  %s    /    %" G_GUINT64_FORMAT " groups   ·   %s",
        sa[label], left, sb[label], right, e.groups, size);
    GtkWidget *chosen = group_button(plot, title, "contains", pair);
    /* This pair is selected already. Avoid rebuilding its own controls. */
    g_object_set_data(G_OBJECT(chosen), "comparison", NULL);
    put(plot->selection, chosen, NULL);
    if (e.elsewhere != G_MAXUINT64) {
        g_autofree char *amount = g_format_size_full(e.elsewhere, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *text = g_strdup_printf("Also on others    /    %s", amount);
        put(plot->selection, group_button(plot, text, "extra", pair), NULL);
    }
}

static void remember_pair(struct plot *plot, const char *pair)
{
    g_strlcpy(plot->view->pair, pair ? pair : "", sizeof(plot->view->pair));
    select_pair(plot, pair);
}

static void reset_graph(GtkWidget *control, gpointer data)
{
    struct plot *plot = data;
    remember_pair(plot, NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(plot->focus), 0);
    gtk_range_set_value(GTK_RANGE(plot->minimum), 0);
    graph_filter(control, data);
}

static void inspect_edge(GtkGestureClick *gesture, gint count, double x, double y, gpointer data)
{
    struct plot *plot = data;
    (void)gesture;
    double w = gtk_widget_get_width(plot->canvas), h = gtk_widget_get_height(plot->canvas);
    double zoom = cc_chart_zoom(plot->desk);
    guint n = plot->ids->len, nearest = n;
    double best = G_MAXDOUBLE;
    struct point *nodes = coordinates(plot, w, h);
    for (guint i = 0; i < n; ++i) {
        double radius = plot->focus_id == i + 1 ? 22. * zoom : MAX(.5, node_radius(n, w, h, zoom));
        double distance = hypot(nodes[i].x - x, nodes[i].y - y);
        if (distance <= radius && distance < best) {
            nearest = i;
            best = distance;
        }
    }
    if (nearest < n) {
        if (count == 2) {
            if (plot->actions)
                plot->actions->groups(plot->actions->owner, "contains", plot->ids->pdata[nearest]);
            else
                show(plot->desk, source_details, g_ptr_array_index(plot->ids, nearest), main_group);
        } else {
            gtk_drop_down_set_selected(GTK_DROP_DOWN(plot->focus),
                                       plot->focus_id == nearest + 1 ? 0 : nearest + 1);
        }
        return;
    }
    guint hit = hit_edge(plot, x, y);
    if (!hit)
        return;
    struct edge chosen = g_array_index(plot->edges, struct edge, hit - 1);
    g_autofree char *pair = g_strdup_printf("%s,%s", (char *)g_ptr_array_index(plot->ids, chosen.a),
                                            (char *)g_ptr_array_index(plot->ids, chosen.b));
    remember_pair(plot, pair);
    if (plot->actions) {
        plot->actions->groups(plot->actions->owner, "contains", pair);
        return;
    }
    g_autofree char *query = group_query(plot, "contains", pair);
    filter_matches(plot->desk, g_ptr_array_index(plot->ids, 0), query);
}

static void enlarge_graph(GtkToggleButton *toggle, gpointer data)
{
    struct plot *plot = data;
    gboolean enlarged = gtk_toggle_button_get_active(toggle);
    gint side = MIN(3072, 27 * plot->ids->len);
    if (enlarged)
        gtk_widget_add_css_class(plot->canvas, "large-graph");
    else
        gtk_widget_remove_css_class(plot->canvas, "large-graph");
    gtk_widget_set_size_request(plot->canvas, enlarged ? side : 430, enlarged ? side : 340);
}

static void graph_controls(GtkWidget *box, struct plot *plot)
{
    GtkWidget *line = row(box, 12);
    GtkStringList *options = gtk_string_list_new(NULL);
    gtk_string_list_append(options, "All sources");
    for (guint i = 0; i < plot->ids->len; i++) {
        char **s = lookup(plot->desk, g_ptr_array_index(plot->ids, i));
        g_autofree char *label_text =
            g_strdup_printf("%s  ·  %s", (char *)g_ptr_array_index(plot->labels, i), s[label]);
        g_autofree char *valid = g_utf8_make_valid(label_text, -1);
        gtk_string_list_append(options, valid);
    }
    plot->focus = put(line, gtk_drop_down_new(G_LIST_MODEL(options), NULL), NULL);
    cc_control_name(plot->focus, "Focus graph on a source");
    if (plot->ids->len > 12) {
        gtk_drop_down_set_enable_search(GTK_DROP_DOWN(plot->focus), TRUE);
        GtkWidget *zoom = put(line, gtk_toggle_button_new_with_label("Enlarge graph"), "border");
        g_signal_connect(zoom, "toggled", G_CALLBACK(enlarge_graph), plot);
    }
    caption(line, "small", "MINIMUM OVERLAP");
    plot->minimum =
        stretch(put(line, gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 1), NULL));
    gtk_widget_set_size_request(plot->minimum, 106, -1);
    cc_control_name(plot->minimum, "Percentage of the largest verified overlap");
    action(line, "Reset", "border", G_CALLBACK(reset_graph), plot);
    plot->summary = caption(box, "sub", "All links");
    plot->selection = row(box, 8);
    select_pair(plot, plot->view->pair);
    guint focus = source_number(plot, plot->view->focus);
    if (focus < plot->ids->len)
        gtk_drop_down_set_selected(GTK_DROP_DOWN(plot->focus), focus + 1);
    gtk_range_set_value(GTK_RANGE(plot->minimum), plot->view->minimum);
    g_signal_connect(plot->focus, "notify::selected", G_CALLBACK(focus_source), plot);
    g_signal_connect(plot->minimum, "value-changed", G_CALLBACK(graph_filter), plot);
    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(highlight_edge), plot);
    g_signal_connect(motion, "leave", G_CALLBACK(leave_edge), plot);
    gtk_widget_add_controller(plot->canvas, motion);
    graph_filter(NULL, plot);
}

/* Buttons share one immutable selection. Build the serialized query only
 * when opening a tab, otherwise a matrix of links duplicates every UUID. */
static void open_group(GtkWidget *button, gpointer data)
{
    struct plot scope = {.ids = g_object_get_data(G_OBJECT(button), "ids")};
    const char *metric = g_object_get_data(G_OBJECT(button), "metric");
    const char *value = g_object_get_data(G_OBJECT(button), "value");
    struct plot *graph = g_object_get_data(G_OBJECT(button), "comparison");
    if (graph)
        remember_pair(graph, value);
    struct cc_compare_actions *actions = g_object_get_data(G_OBJECT(button), "group-actions");
    if (actions) {
        actions->groups(actions->owner, metric, value);
        return;
    }
    g_autofree char *query = group_query(&scope, metric, value);
    filter_matches(data, g_ptr_array_index(scope.ids, 0), query);
}

static GtkWidget *group_button(struct plot *plot, const char *title, const char *metric,
                               const char *value)
{
    GtkWidget *button = action(NULL, title, "link", G_CALLBACK(open_group), plot->desk);
    if (plot->actions)
        g_object_set_data(G_OBJECT(button), "group-actions", plot->actions);
    if (plot->graph && !strcmp(metric, "contains") && strchr(value, ','))
        g_object_set_data(G_OBJECT(button), "comparison", plot);
    g_object_set_data_full(G_OBJECT(button), "ids", g_ptr_array_ref(plot->ids),
                           (GDestroyNotify)g_ptr_array_unref);
    g_object_set_data_full(G_OBJECT(button), "metric", g_strdup(metric), g_free);
    g_object_set_data_full(G_OBJECT(button), "value", g_strdup(value), g_free);
    return button;
}

static char *coverage_text(guint64 shared, char **source)
{
    guint64 total = g_ascii_strtoull(source[distinct], NULL, 10);
    if (!total)
        return g_strdup("—");
    return g_strdup_printf("%.1f%%", 100. * shared / total);
}

static void difference(GtkWidget *box, struct plot *plot, guint a, guint b, guint64 bytes,
                       guint64 count)
{
    char *left = g_ptr_array_index(plot->ids, a);
    char **source = lookup(plot->desk, left);
    guint64 total = g_ascii_strtoull(source[distinct], NULL, 10);
    guint64 n = g_ascii_strtoull(source[groups], NULL, 10);
    g_autofree char *size = g_format_size_full(total - MIN(total, bytes), G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *title =
        g_strdup_printf("%s without %s    ·    %" G_GUINT64_FORMAT "   /   %s",
                        (char *)g_ptr_array_index(plot->labels, a),
                        (char *)g_ptr_array_index(plot->labels, b), n - MIN(n, count), size);
    g_autofree char *pair = g_strdup_printf("%s,%s", left, (char *)g_ptr_array_index(plot->ids, b));
    stretch(put(box, group_button(plot, title, "except", pair), NULL));
}

static void refresh_comparison(struct page *p)
{
    struct cc_compare_actions *actions = g_object_get_data(G_OBJECT(p->box), "compare-actions");
    if (actions)
        actions->refresh(actions->owner);
    else
        render(p);
}

static const struct cc_matrix_page *matrix_reply(struct page *p)
{
    const struct cc_review_reply *r = g_object_get_data(G_OBJECT(p->box), "review-reply");
    return r && r->kind == CC_REVIEW_MATRIX ? &r->matrix : NULL;
}

/* The separate reader process still transports decimal membership masks. */
static gboolean reader_members(const char *decimal, guint8 *mask, guint width)
{
    for (const char *digit = decimal; *digit; ++digit) {
        if (!g_ascii_isdigit(*digit))
            return FALSE;
        guint carry = *digit - '0';
        for (guint j = 0; j < width; ++j) {
            carry += 10u * mask[j];
            mask[j] = carry & 255;
            carry >>= 8;
        }
        if (carry)
            return FALSE;
    }
    return TRUE;
}

static void combination_row(GtkWidget *box, struct plot *plot, const guint8 *mask,
                            guint64 group_count, guint64 size)
{
    g_autoptr(GString) ids = g_string_new(NULL);
    g_autoptr(GString) title = g_string_new(NULL);
    for (guint i = 0; i < plot->ids->len; ++i) {
        if (mask[i / 8] & (1u << (i % 8))) {
            char *id = g_ptr_array_index(plot->ids, i);
            char **source = lookup(plot->desk, id);
            g_string_append_printf(ids, "%s%s", ids->len ? "," : "", id);
            g_string_append_printf(title, "%s%s  %s", title->len ? "   +   " : "",
                                   (char *)g_ptr_array_index(plot->labels, i), source[label]);
        }
    }
    g_autofree char *bytes = g_format_size_full(size, G_FORMAT_SIZE_IEC_UNITS);
    GtkWidget *line = row(box, 10);
    GtkWidget *button = stretch(put(line, group_button(plot, title->str, "only", ids->str), NULL));
    GtkWidget *text = gtk_button_get_child(GTK_BUTTON(button));
    if (GTK_IS_LABEL(text)) {
        gtk_label_set_ellipsize(GTK_LABEL(text), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(text), 80);
        gtk_widget_set_tooltip_text(button, title->str);
    }
    caption(line, "sub", "%" G_GUINT64_FORMAT " groups    /    %s", group_count, bytes);
}

static void request_comparison(struct page *p, GPtrArray *args, response_fn done)
{
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    g_autofree char *limit = g_strdup_printf("%d", combination_page);
    g_autofree char *top = g_strdup_printf("%u", p->comparison.start[0]);
    g_autofree char *left = g_strdup_printf("%u", p->comparison.start[1]);
    g_autofree char *side = g_strdup_printf("%u", matrix_side);
    g_ptr_array_insert(args, 3, "--sets");
    g_ptr_array_insert(args, 4, offset);
    g_ptr_array_insert(args, 5, limit);
    g_ptr_array_insert(args, 6, "--panel");
    g_ptr_array_insert(args, 7, top);
    g_ptr_array_insert(args, 8, left);
    g_ptr_array_insert(args, 9, side);
    g_ptr_array_add(args, NULL);
    submit(p->desk, p, done, (const char **)args->pdata);
}

static void set_range(struct page *p, GtkWidget *list, guint64 first);

void cc_append_combinations(struct page *p, char **lines)
{
    for (GtkWidget *box = gtk_widget_get_first_child(p->content); box;
         box = gtk_widget_get_next_sibling(box)) {
        struct plot *plot = g_object_get_data(G_OBJECT(box), "combination-plot");
        if (!plot)
            continue;
        guint64 total = 0;
        GtkWidget *batch = column(NULL, 8);
        const struct cc_matrix_page *native = matrix_reply(p);
        if (native && native->count == plot->ids->len) {
            total = native->combinations;
            if (!p->offset && !cc_rows_fetched(p))
                caption(box, "sub", "%" G_GUINT64_FORMAT " combinations", total);
            for (size_t i = 0; i < native->length; ++i) {
                const struct cc_matrix_set *set = &native->sets[i];
                combination_row(batch, plot, set->members, set->groups, set->bytes);
            }
        }
        for (char **item = lines; !native && item && *item; ++item) {
            g_auto(GStrv) entry = fields(*item, 2);
            if (!entry)
                continue;
            if (!strcmp(entry[0], "combinations")) {
                total = g_ascii_strtoull(entry[1], NULL, 10);
                if (!p->offset && !cc_rows_fetched(p))
                    caption(box, "sub", "%s combinations", entry[1]);
            } else if (!strcmp(entry[0], "combination") && entry[2] && entry[3]) {
                guint width = (plot->ids->len + 7) / 8;
                g_autofree guint8 *mask = g_malloc0(width);
                if (reader_members(entry[1], mask, width))
                    combination_row(batch, plot, mask, g_ascii_strtoull(entry[2], NULL, 10),
                                    g_ascii_strtoull(entry[3], NULL, 10));
            }
        }
        g_object_set_data(G_OBJECT(batch), "combination-owner", plot);
        cc_rows_present(p, box, batch, total, set_range);
        return;
    }
}

static void sets_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    if (error)
        message(d, error);
    else
        cc_append_combinations(p, lines);
}

static void set_range(struct page *p, GtkWidget *list, guint64 first)
{
    struct plot *plot = g_object_get_data(G_OBJECT(list), "combination-owner");
    p->offset = first;
    if (plot->actions) {
        g_object_set_data(G_OBJECT(p->box), "row-response", list);
        plot->actions->refresh(plot->actions->owner);
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, p->desk->cli);
    g_ptr_array_add(args, "compare");
    g_ptr_array_add(args, p->desk->project);
    for (guint i = 0; i < plot->ids->len; ++i)
        g_ptr_array_add(args, g_ptr_array_index(plot->ids, i));
    request_comparison(p, args, sets_ready);
}

static gboolean missing_catalog(char **s)
{
    return s[field_count] && !strcmp(s[field_count], "missing");
}

static gboolean checked_subject(struct page *p, const char *id, const char *role, guint *index)
{
    guint position = 0;
    for (guint i = 0; i < p->desk->sources->len; ++i) {
        char **s = g_ptr_array_index(p->desk->sources, i);
        if (g_hash_table_contains(p->omit, s[uuid]) || missing_catalog(s))
            continue;
        if (!strcmp(id, s[uuid])) {
            if (index)
                *index = position;
            return TRUE;
        }
        ++position;
    }
    char **s = lookup(p->desk, id);
    caption(p->header, "gold", "%s reset    /    %s is unavailable or outside this selection.",
            role, s ? s[label] : id);
    return FALSE;
}

/* Resolve the saved matrix before requesting a panel. A missing catalog
 * can shift a block without changing any of the other saved subjects. */
static void resolve_comparison(struct page *p)
{
    struct cc_compare_view *view = &p->comparison;
    if (*view->focus && !checked_subject(p, view->focus, "Graph focus", NULL))
        *view->focus = 0;
    if (*view->pair) {
        g_auto(GStrv) ids = g_strsplit(view->pair, ",", 3);
        if (g_strv_length(ids) != 2 || !strcmp(ids[0], ids[1])) {
            *view->pair = 0;
        } else {
            gboolean a = checked_subject(p, ids[0], "Selected pair", NULL);
            gboolean b = checked_subject(p, ids[1], "Selected pair", NULL);
            if (!a || !b)
                *view->pair = 0;
        }
    }
    const char *axes[] = {"Matrix rows", "Matrix columns"};
    for (guint i = 0; i < G_N_ELEMENTS(axes); ++i) {
        guint index = 0;
        if (*view->anchor[i] && !checked_subject(p, view->anchor[i], axes[i], &index))
            *view->anchor[i] = 0;
        view->start[i] = index / matrix_side * matrix_side;
    }
}

static void switch_block(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *axis[] = {"rows", "columns"};
    GPtrArray *ids = g_object_get_data(G_OBJECT(button), "ids");
    for (guint i = 0; i < G_N_ELEMENTS(axis); ++i) {
        GtkDropDown *choice = g_object_get_data(G_OBJECT(button), axis[i]);
        guint start = gtk_drop_down_get_selected(choice) * matrix_side;
        if (start >= ids->len)
            continue;
        p->comparison.start[i] = start;
        g_strlcpy(p->comparison.anchor[i], ids->pdata[start], sizeof(p->comparison.anchor[i]));
    }
    p->offset = 0;
    refresh_comparison(p);
}

static GtkWidget *choose_block(GtkWidget *line, struct plot *plot, guint start)
{
    GtkStringList *options = gtk_string_list_new(NULL);
    for (guint i = 0; i < plot->ids->len; i += matrix_side) {
        guint end = MIN(plot->ids->len, i + matrix_side) - 1;
        g_autofree char *range =
            g_strdup_printf("%s – %s", (char *)g_ptr_array_index(plot->labels, i),
                            (char *)g_ptr_array_index(plot->labels, end));
        gtk_string_list_append(options, range);
    }
    GtkWidget *drop = put(line, gtk_drop_down_new(G_LIST_MODEL(options), NULL), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(drop), start / matrix_side);
    return drop;
}

static void matrix_controls(struct page *p, GtkWidget *matrix, struct plot *plot, guint top,
                            guint left)
{
    if (plot->ids->len <= matrix_side)
        return;
    GtkWidget *line = row(matrix, 8);
    caption(line, "small", "ROWS");
    GtkWidget *rows = choose_block(line, plot, top);
    caption(line, "small", "COLUMNS");
    GtkWidget *columns = choose_block(line, plot, left);
    cc_control_name(rows, "Matrix row range");
    cc_control_name(columns, "Matrix column range");
    GtkWidget *go = action(line, "Show block", "border", G_CALLBACK(switch_block), p);
    g_object_set_data_full(G_OBJECT(go), "ids", g_ptr_array_ref(plot->ids),
                           (GDestroyNotify)g_ptr_array_unref);
    g_object_set_data(G_OBJECT(go), "rows", rows);
    g_object_set_data(G_OBJECT(go), "columns", columns);
    g_object_set_data(G_OBJECT(matrix), "rows", rows);
    g_object_set_data(G_OBJECT(matrix), "columns", columns);
    caption(matrix, "sub", "Scroll horizontally and vertically. Each cell shows row / column.");
    caption(matrix, "sub",
            "The pair list follows the visible block. The graph and combinations use the whole "
            "selection.");
}

/* Positive links arrive sorted by their two checked source positions.
 * All other pairs are empty. Do not allocate an N-by-N widget array. */
static struct edge lookup_edge(struct plot *plot, guint a, guint b)
{
    guint lo = 0, hi = plot->edges->len;
    while (lo < hi) {
        guint mid = lo + (hi - lo) / 2;
        struct edge e = g_array_index(plot->edges, struct edge, mid);
        if (e.a == a && e.b == b)
            return e;
        if (e.a < a || (e.a == a && e.b < b))
            lo = mid + 1;
        else
            hi = mid;
    }
    return (struct edge){.a = a, .b = b};
}

static void pair_details(GtkWidget *pairs, struct plot *plot, guint a, guint b, gboolean partial)
{
    struct edge e = lookup_edge(plot, a, b);
    const char *x = plot->ids->pdata[a], *y = plot->ids->pdata[b];
    char **sa = lookup(plot->desk, x), **sb = lookup(plot->desk, y);
    if (!sa || !sb)
        return;
    g_autofree char *size = g_format_size_full(e.bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *name = g_strdup_printf("%s    ↔    %s      /      %" G_GUINT64_FORMAT
                                             " groups    ·    %s", sa[label], sb[label], e.groups, size);
    GtkWidget *line = row(pairs, 10);
    g_autofree char *only = g_strdup_printf("%s,%s", x, y);
    stretch(put(line, group_button(plot, name, "contains", only), NULL));
    g_autofree char *ratio_left = coverage_text(e.bytes, sa);
    g_autofree char *right = coverage_text(e.bytes, sb);
    caption(line, "sub", "%s  %s   /   %s  %s", (char *)plot->labels->pdata[a],
            ratio_left, (char *)plot->labels->pdata[b], right);
    if (partial)
        return;
    GtkWidget *subsets = row(pairs, 6);
    put(subsets, group_button(plot, "Only these two", "only", only), NULL);
    g_autofree char *local = g_format_size_full(e.bytes - e.elsewhere, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *extra = g_format_size_full(e.elsewhere, G_FORMAT_SIZE_IEC_UNITS);
    if (e.exclusive != G_MAXUINT64)
        caption(subsets, "sub", "%" G_GUINT64_FORMAT "   /   %s", e.exclusive, local);
    else
        caption(subsets, "sub", "%s", local);
    g_autofree char *text = e.exclusive == G_MAXUINT64
        ? g_strdup_printf("Also on others   ·   %s", extra)
        : g_strdup_printf("Also on others   ·   %" G_GUINT64_FORMAT "   /   %s",
                          e.groups - MIN(e.groups, e.exclusive), extra);
    put(subsets, group_button(plot, text, "extra", only), NULL);
    GtkWidget *differences = row(pairs, 14);
    difference(differences, plot, a, b, e.bytes, e.groups);
    difference(differences, plot, b, a, e.bytes, e.groups);
}

struct matrix_view {
    struct plot *plot;
    GtkWidget *pairs, *frame, *titles, *axes[2];
    guint unit[2];
    gboolean partial, restoring;
    guint tick;
};

static void render_pairs(struct matrix_view *m)
{
    clear_box(m->pairs);
    struct plot *plot = m->plot;
    guint top = plot->view->start[0], left = plot->view->start[1];
    for (guint a = top; a < MIN(top + matrix_side, plot->ids->len); ++a)
        for (guint b = left; b < MIN(left + matrix_side, plot->ids->len); ++b)
            if (a < b || (a > b && top != left))
                pair_details(m->pairs, plot, MIN(a, b), MAX(a, b), m->partial);
}

static GtkWidget *matrix_cell(struct plot *plot, guint a, guint b)
{
    const char *x = plot->ids->pdata[a], *y = plot->ids->pdata[b];
    char **sa = lookup(plot->desk, x), **sb = lookup(plot->desk, y);
    guint64 bytes = a == b ? g_ascii_strtoull(sa[distinct], NULL, 10)
                            : lookup_edge(plot, MIN(a, b), MAX(a, b)).bytes;
    g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *title = g_strdup_printf("%s / %s    %s", (char *)plot->labels->pdata[a],
                                             (char *)plot->labels->pdata[b], size);
    g_autofree char *pair = a == b ? g_strdup(x) : g_strdup_printf("%s,%s", x, y);
    GtkWidget *cell = group_button(plot, title, "contains", pair);
    gtk_label_set_max_width_chars(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(cell))), 1);
    g_autofree char *tip = g_strdup_printf("%s    ↔    %s    /    %" G_GUINT64_FORMAT " bytes",
                                           sa[label], sb[label], bytes);
    cc_initial_tooltip(cell, tip);
    g_object_set_data(G_OBJECT(cell), "matrix-position", GUINT_TO_POINTER(a * plot->ids->len + b));
    return cell;
}

/* Keep only the viewport plus a one-cell margin. Stable buttons within the
 * intersection retain keyboard focus. Both axes use one immutable snapshot. */
static gboolean update_matrix(GtkWidget *fixed, GdkFrameClock *clock, gpointer unused)
{
    (void)clock;
    (void)unused;
    struct matrix_view *m = g_object_get_data(G_OBJECT(fixed), "matrix");
    GtkScrolledWindow *frame = GTK_SCROLLED_WINDOW(m->frame);
    GtkAdjustment *axes[] = {gtk_scrolled_window_get_vadjustment(frame),
                             gtk_scrolled_window_get_hadjustment(frame)};
    if (!gtk_adjustment_get_page_size(axes[0]) || !gtk_adjustment_get_page_size(axes[1]))
        return G_SOURCE_CONTINUE;
    struct plot *plot = m->plot;
    guint n = plot->ids->len, first[2], end[2];
    gboolean changed = FALSE;
    for (guint i = 0; i < 2; ++i) {
        guint *anchor = &plot->view->start[i];
        if (m->restoring)
            gtk_adjustment_set_value(axes[i], *anchor * m->unit[i]);
        guint position = gtk_adjustment_get_value(axes[i]) / m->unit[i];
        first[i] = position ? position - 1 : 0;
        end[i] = MIN(n, position + (guint)ceil(gtk_adjustment_get_page_size(axes[i]) / m->unit[i]) + 2);
        guint start = position / matrix_side * matrix_side;
        if (!m->restoring && start != *anchor && start < n) {
            *anchor = start;
            g_strlcpy(plot->view->anchor[i], plot->ids->pdata[start], sizeof(plot->view->anchor[i]));
            gtk_drop_down_set_selected(GTK_DROP_DOWN(m->axes[i]), start / matrix_side);
            changed = TRUE;
        }
    }
    m->restoring = FALSE;
    m->tick = 0;
    /* Mirror just the visible source names in the fixed header. */
    for (GtkWidget *w = gtk_widget_get_first_child(m->titles), *next; w; w = next) {
        next = gtk_widget_get_next_sibling(w);
        guint b = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(w), "source-index"));
        if (b < first[1] || b >= end[1])
            gtk_fixed_remove(GTK_FIXED(m->titles), w);
    }
    for (guint b = first[1]; b < end[1]; ++b) {
        GtkWidget *w = gtk_widget_get_first_child(m->titles);
        while (w && GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(w), "source-index")) != b)
            w = gtk_widget_get_next_sibling(w);
        if (w)
            continue;
        char **s = lookup(plot->desk, plot->ids->pdata[b]);
        GtkWidget *name = caption(NULL, "strong", "%s    %s", (char *)plot->labels->pdata[b],
                                  s ? s[label] : "");
        gtk_label_set_max_width_chars(GTK_LABEL(name), 1);
        gtk_widget_set_size_request(name, m->unit[1] - 4, -1);
        gtk_widget_set_tooltip_text(name, s ? s[label] : "");
        g_object_set_data(G_OBJECT(name), "source-index", GUINT_TO_POINTER(b));
        gtk_fixed_put(GTK_FIXED(m->titles), name, b * m->unit[1], 0);
    }
    guint width = end[1] - first[1];
    g_autofree gboolean *present = g_new0(gboolean, width * (end[0] - first[0]));
    for (GtkWidget *w = gtk_widget_get_first_child(fixed), *next; w; w = next) {
        next = gtk_widget_get_next_sibling(w);
        guint key = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(w), "matrix-position"));
        guint a = key / n, b = key % n;
        if (a < first[0] || a >= end[0] || b < first[1] || b >= end[1])
            gtk_fixed_remove(GTK_FIXED(fixed), w);
        else
            present[(a - first[0]) * width + b - first[1]] = TRUE;
    }
    for (guint a = first[0]; a < end[0]; ++a) {
        for (guint b = first[1]; b < end[1]; ++b) {
            if (present[(a - first[0]) * width + b - first[1]])
                continue;
            GtkWidget *cell = matrix_cell(plot, a, b);
            gtk_widget_set_size_request(cell, m->unit[1] - 4, m->unit[0] - 4);
            gtk_fixed_put(GTK_FIXED(fixed), cell, b * m->unit[1], a * m->unit[0]);
        }
    }
    if (changed)
        render_pairs(m);
    return G_SOURCE_REMOVE;
}

static void schedule_matrix(GtkWidget *fixed)
{
    struct matrix_view *m = g_object_get_data(G_OBJECT(fixed), "matrix");
    if (!m->tick && gtk_widget_get_mapped(fixed))
        m->tick = gtk_widget_add_tick_callback(fixed, update_matrix, NULL, NULL);
}

static void matrix_scroll(GtkWidget *matrix, struct plot *plot, GtkWidget *pairs, gboolean partial)
{
    GtkWidget *fixed = gtk_fixed_new();
    GtkWidget *frame = scroll(matrix, fixed);
    struct matrix_view *m = g_new0(struct matrix_view, 1);
    g_object_set_data_full(G_OBJECT(fixed), "matrix", m, g_free);
    m->plot = plot;
    m->pairs = pairs;
    m->partial = partial;
    m->restoring = TRUE;
    m->frame = frame;
    m->axes[0] = g_object_get_data(G_OBJECT(matrix), "rows");
    m->axes[1] = g_object_get_data(G_OBJECT(matrix), "columns");
    double scale = MAX(1., plot->desk->scale / 100.);
    m->unit[0] = ceil(50 * scale);
    m->unit[1] = ceil(170 * scale);
    guint n = plot->ids->len;
    gtk_widget_set_size_request(fixed, n * m->unit[1], n * m->unit[0]);
    m->titles = gtk_fixed_new();
    gtk_widget_set_size_request(m->titles, n * m->unit[1], ceil(26 * scale));
    cc_column_strip(frame, m->titles, 0);
    gtk_widget_set_size_request(frame, 280, 330);
    GtkAdjustment *axes[] = {gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame)),
                             gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(frame))};
    for (guint i = 0; i < 2; ++i) {
        g_signal_connect_object(axes[i], "value-changed", G_CALLBACK(schedule_matrix), fixed,
                                G_CONNECT_SWAPPED);
        g_signal_connect_object(axes[i], "changed", G_CALLBACK(schedule_matrix), fixed,
                                G_CONNECT_SWAPPED);
    }
    g_signal_connect(fixed, "map", G_CALLBACK(schedule_matrix), NULL);
    g_object_set_data(G_OBJECT(matrix), "matrix-scroll", frame);
    render_pairs(m);
}

static void matrix_entry(GtkWidget *grid, struct plot *plot, const char *label_text,
                         const char *pair, guint top, guint left, guint a, guint b)
{
    if (a >= top && a - top < matrix_side && b >= left && b - left < matrix_side)
        gtk_grid_attach(GTK_GRID(grid), group_button(plot, label_text, "contains", pair),
                        b - left + 1, a - top + 1, 1, 1);
}

static void copy_bin(struct plot *plot, GtkWidget *box, gboolean by_source,
                     gboolean partial, struct cc_multiplicity bin, guint64 *group_count,
                     guint64 *bytes)
{
    GtkWidget *line = row(box, 6);
    g_autofree char *copies = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)bin.copies);
    if (!partial) {
        g_autofree char *amount = g_format_size_full(bin.bytes, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *name = g_strdup_printf("Exactly %s   ·   %" G_GUINT64_FORMAT "   /   %s",
                                               copies, (guint64)bin.groups, amount);
        stretch(put(line, group_button(plot, name, by_source ? "sources" : "paths", copies), NULL));
    }
    g_autofree char *total = g_format_size_full(*bytes, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *at_least = g_strdup_printf("≥ %s   ·   %" G_GUINT64_FORMAT "   /   %s",
                                               copies, *group_count, total);
    stretch(put(line, group_button(plot, at_least, by_source ? "min-sources" : "min-paths",
                                   copies), NULL));
    *group_count -= bin.groups;
    *bytes -= bin.bytes;
}

void cc_compare_rows(struct desk *d, struct page *p, char **lines)
{
    GtkWidget *box = p->content;
    struct cc_compare_actions *actions = g_object_get_data(G_OBJECT(p->box), "compare-actions");
    guint available = 0, selected = 0;
    gboolean partial = FALSE;
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        if (!g_hash_table_contains(p->omit, s[uuid])) {
            ++selected;
            available += !missing_catalog(s);
            partial |= missing_catalog(s) || strcmp(s[pending], "0") ||
                       (actions && !strcmp(s[scan_timestamp], "0"));
        }
    }
    if (!actions && available == selected)
        report_menu(p, p->header);
    if (available < selected) {
        caption(box, "gold",
                "%u of %u checked catalogs available. Missing contributions are unknown.",
                available, selected);
        for (guint i = 0; i < d->sources->len; ++i) {
            char **s = g_ptr_array_index(d->sources, i);
            if (!g_hash_table_contains(p->omit, s[uuid]) && missing_catalog(s)) {
                g_autofree char *title = g_strdup_printf("%s    /    Locate catalog", s[label]);
                link_view(box, d, scan, s[uuid], title, "link");
            }
        }
        if (!available)
            return;
    }
    guint top = p->comparison.start[0], left = p->comparison.start[1];
    GtkWidget *graph = card(box, partial ? "Verified overlap    /    Partial coverage"
                                         : "Shared content    /    Checked sources");
    GtkWidget *plot_row = row(graph, 20);
    GtkWidget *surface = stretch(plot_row);
    if (available > 12) {
        GtkWidget *frame = stretch(put(plot_row, cc_scrolled_window_new(), NULL));
        gtk_widget_set_size_request(frame, 430, 340);
        surface = column(NULL, 0);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(frame), surface);
    }
    struct plot *plot = chart(d, surface, TRUE, NULL);
    plot->view = &p->comparison;
    plot->actions = actions;
    GtkWidget *area = plot->canvas;
    GtkGesture *press = gtk_gesture_click_new();
    g_signal_connect(press, "released", G_CALLBACK(inspect_edge), plot);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(press));
    gtk_widget_set_cursor_from_name(area, "pointer");
    GtkWidget *legend = column(NULL, 6);
    if (available > 6) {
        GtkWidget *scroll = stretch(put(plot_row, cc_scrolled_window_new(), NULL));
        gtk_widget_set_size_request(scroll, 230, 260);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), legend);
    } else {
        put(plot_row, legend, NULL);
    }
    GtkWidget *matrix = card(box, "Pair matrix    /    Select a cell to inspect shared files");
    gboolean wide = available > matrix_side;
    GtkWidget *grid = wide ? NULL : gtk_grid_new();
    if (grid) {
        gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
        gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    }
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        if (g_hash_table_contains(p->omit, s[uuid]) || missing_catalog(s))
            continue;
        char *letter = i < 26 ? g_strdup_printf("%c", 'A' + i) : g_strdup_printf("%u", i + 1);
        g_ptr_array_add(plot->labels, letter);
        g_ptr_array_add(plot->ids, g_strdup(s[uuid]));
        guint n = plot->ids->len - 1;
        g_autofree char *title = g_strdup_printf("%s    %s", letter, s[label]);
        GtkWidget *source = row(legend, 8);
        if (actions) {
            stretch(put(source, group_button(plot, title, "contains", s[uuid]), NULL));
        } else {
            stretch(link_view(source, d, files, s[uuid], title, "link"));
            link_view(source, d, scan, s[uuid], "Details", "link");
            cc_contribution_button(source, p, s[uuid]);
        }
        gint64 timestamp =
            s[field_count] && s[scan_timestamp] ? g_ascii_strtoll(s[scan_timestamp], NULL, 10) : 0;
        g_autoptr(GDateTime) scanned =
            timestamp > 0 ? g_date_time_new_from_unix_local(timestamp) : NULL;
        g_autofree char *when =
            scanned ? g_date_time_format(scanned, "%Y-%m-%d %H:%M") : g_strdup("Unknown");
        caption(legend, strcmp(s[pending], "0") ? "gold" : "sub",
                "Full scan  %s   ·   %s   ·   %s unverified", when, connection_label(s),
                s[pending]);
        if (wide)
            continue;
        if (n >= left && n - left < matrix_side)
            gtk_grid_attach(GTK_GRID(grid), caption(NULL, "strong", "%s", letter), n - left + 1, 0,
                            1, 1);
        if (n >= top && n - top < matrix_side) {
            gtk_grid_attach(GTK_GRID(grid), caption(NULL, "strong", "%s", title), 0, n - top + 1, 1,
                            1);
            if (left == top) {
                g_autofree char *bytes = size_text(s[distinct]);
                gtk_grid_attach(GTK_GRID(grid), group_button(plot, bytes, "contains", s[uuid]),
                                n - left + 1, n - top + 1, 1, 1);
            }
        }
    }
    matrix_controls(p, matrix, plot, top, left);
    GtkWidget *matrix_frame = wide ? NULL : scroll(matrix, grid);
    GtkWidget *counts = row(box, 10);
    GtkWidget *buckets = card(counts, "Copies by source count");
    GtkWidget *paths = card(counts, "Copies by path count");
    GtkWidget *sets = card(box, "Exact source combinations    /    Checked sources");
    if (partial)
        caption(sets, "gold",
                "Exact combinations and differences require complete coverage. Counts below are "
                "verified lower bounds.");
    GtkWidget *pairs = card(box, "Pair comparison    /    Distinct bytes counted once per pair");
    const struct cc_matrix_page *native = matrix_reply(p);
    if (native) {
        if (native->count != plot->ids->len) {
            caption(graph, "gold", "The checked source list changed. Refresh this view.");
            return;
        }
        if (native->unverified) {
            caption(graph, "gold", "%" G_GUINT64_FORMAT
                    " unverified files can change overlaps and exclusive groups.",
                    (guint64)native->unverified);
            caption(sets, "gold", "Partial coverage    ·    %" G_GUINT64_FORMAT
                    " unverified files excluded", (guint64)native->unverified);
        }
        if (!partial && (!actions || actions->plan)) {
            g_autofree char *amount = g_format_size_full(native->single_bytes, G_FORMAT_SIZE_IEC_UNITS);
            g_autofree char *name = g_strdup_printf("One checked source, outside the plan    ·    %"
                G_GUINT64_FORMAT " groups    /    %s", (guint64)native->single_groups, amount);
            put(graph, group_button(plot, name, "unplanned", "1"), NULL);
        }
        for (int i = 0; i < 2; ++i) {
            guint64 group_count = native->groups, bytes = native->bytes;
            size_t n = i ? native->path_bins : native->count;
            const struct cc_multiplicity *bins = native->bins + (i ? native->count : 0);
            for (size_t j = 0; j < n; ++j)
                copy_bin(plot, i ? paths : buckets, !i, partial, bins[j], &group_count, &bytes);
        }
        for (size_t i = 0; i < native->links; ++i) {
            const struct cc_matrix_link *e = &native->edges[i];
            edge(plot, e->a, e->b, e->bytes);
            struct edge *v = &g_array_index(plot->edges, struct edge, plot->edges->len - 1);
            v->groups = e->groups;
            v->elsewhere = partial ? G_MAXUINT64 : e->elsewhere;
            v->exclusive = e->exclusive;
        }
        if (!wide)
            for (guint a = 0; a < available; ++a)
                for (guint b = a + 1; b < available; ++b) {
                    struct edge e = lookup_edge(plot, a, b);
                    g_autofree char *size = g_format_size_full(e.bytes, G_FORMAT_SIZE_IEC_UNITS);
                    g_autofree char *only = g_strdup_printf("%s,%s", (char *)plot->ids->pdata[a],
                                                            (char *)plot->ids->pdata[b]);
                    matrix_entry(grid, plot, size, only, top, left, a, b);
                    matrix_entry(grid, plot, size, only, top, left, b, a);
                    pair_details(pairs, plot, a, b, partial);
                }
    }
    guint64 remaining_count[2] = {0}, remaining_size[2] = {0};
    for (char **item = lines; !native && item && *item; item++) {
        g_auto(GStrv) entry = fields(*item, 2);
        if (!entry) {
            continue;
        }
        if (!strcmp(entry[0], "unverified") && strcmp(entry[1], "0")) {
            caption(graph, "gold", "%s unverified files can change overlaps and exclusive groups.",
                    entry[1]);
            caption(sets, "gold", "Partial coverage    ·    %s unverified files excluded",
                    entry[1]);
        } else if ((!actions || actions->plan) && !partial &&
                   !strcmp(entry[0], "single-outside") && entry[2]) {
            g_autofree char *amount = size_text(entry[2]);
            g_autofree char *name =
                g_strdup_printf("One checked source, outside the plan    ·    %s groups    /    %s",
                                entry[1], amount);
            put(graph, group_button(plot, name, "unplanned", "1"), NULL);
        } else if (!strcmp(entry[0], "total") && entry[2]) {
            remaining_count[0] = remaining_count[1] = g_ascii_strtoull(entry[1], NULL, 10);
            remaining_size[0] = remaining_size[1] = g_ascii_strtoull(entry[2], NULL, 10);
        }
    }
    for (char **item = lines; !native && item && *item; item++) {
        g_auto(GStrv) entry = fields(*item, 4);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "bucket") || !strcmp(entry[0], "paths")) {
            gboolean by_source = !strcmp(entry[0], "bucket");
            guint index = by_source ? 0 : 1;
            struct cc_multiplicity bin = {g_ascii_strtoull(entry[1], NULL, 10),
                                          g_ascii_strtoull(entry[2], NULL, 10),
                                          g_ascii_strtoull(entry[3], NULL, 10)};
            copy_bin(plot, by_source ? buckets : paths, by_source, partial, bin,
                     &remaining_count[index], &remaining_size[index]);
        } else if (!strcmp(entry[0], "link") && entry[4] && entry[5]) {
            guint a = g_ascii_strtoull(entry[1], NULL, 10);
            guint b = g_ascii_strtoull(entry[2], NULL, 10);
            if (a >= plot->ids->len || b >= plot->ids->len)
                continue;
            edge(plot, a, b, g_ascii_strtoull(entry[3], NULL, 10));
            struct edge *current_edge =
                &g_array_index(plot->edges, struct edge, plot->edges->len - 1);
            current_edge->groups = g_ascii_strtoull(entry[5], NULL, 10);
            current_edge->elsewhere = partial ? G_MAXUINT64 : g_ascii_strtoull(entry[4], NULL, 10);
            current_edge->exclusive = entry[6] ? g_ascii_strtoull(entry[6], NULL, 10) : G_MAXUINT64;
        } else if (!wide && !strcmp(entry[0], "pair") && entry[4]) {
            guint a = source_number(plot, entry[1]), b = source_number(plot, entry[2]);
            if (a >= plot->ids->len || b >= plot->ids->len)
                continue;
            guint64 bytes = g_ascii_strtoull(entry[4], NULL, 10);
            char **sa = lookup(d, entry[1]), **sb = lookup(d, entry[2]);
            g_autofree char *size = size_text(entry[4]);
            g_autofree char *name = g_strdup_printf("%s    ↔    %s      /      %s groups    ·    %s",
                                                    sa[label], sb[label], entry[3], size);
            GtkWidget *line = row(pairs, 10);
            g_autofree char *only = g_strdup_printf("%s,%s", entry[1], entry[2]);
            stretch(put(line, group_button(plot, name, "contains", only), NULL));
            g_autofree char *ratio_left = coverage_text(bytes, sa);
            g_autofree char *right = coverage_text(bytes, sb);
            caption(line, "sub", "%s  %s   /   %s  %s", (char *)g_ptr_array_index(plot->labels, a),
                    ratio_left, (char *)g_ptr_array_index(plot->labels, b), right);
            guint64 shared_count = g_ascii_strtoull(entry[3], NULL, 10);
            matrix_entry(grid, plot, size, only, top, left, a, b);
            matrix_entry(grid, plot, size, only, top, left, b, a);
            if (partial)
                continue;
            GtkWidget *subsets = row(pairs, 6);
            put(subsets, group_button(plot, "Only these two", "only", only), NULL);
            if (entry[5] && entry[6]) {
                guint64 only_count = g_ascii_strtoull(entry[5], NULL, 10);
                guint64 only_size = g_ascii_strtoull(entry[6], NULL, 10);
                guint64 elsewhere = bytes - MIN(bytes, only_size);
                g_autofree char *local = size_text(entry[6]);
                caption(subsets, "sub", "%s   /   %s", entry[5], local);
                g_autofree char *extra = g_format_size_full(elsewhere, G_FORMAT_SIZE_IEC_UNITS);
                g_autofree char *text =
                    g_strdup_printf("Also on others   ·   %" G_GUINT64_FORMAT "   /   %s",
                                    shared_count - MIN(shared_count, only_count), extra);
                put(subsets, group_button(plot, text, "extra", only), NULL);
            } else {
                put(subsets, group_button(plot, "Also on others", "extra", only), NULL);
            }
            GtkWidget *differences = row(pairs, 14);
            difference(differences, plot, a, b, bytes, shared_count);
            difference(differences, plot, b, a, bytes, shared_count);
        }
    }
    if (wide)
        matrix_scroll(matrix, plot, column(pairs, 6), partial);
    else if (available)
        cc_grid_strip(matrix_frame, grid, available + 1);
    if (!partial) {
        g_object_set_data(G_OBJECT(sets), "combination-plot", plot);
        cc_append_combinations(p, lines);
    }
    graph_controls(graph, plot);
    caption(graph, "sub",
            actions ? "Select a node to focus or double-click it for files. Select a link for shared files."
                    : "Select a node to focus or double-click it for details. Select a link to inspect "
                      "shared files.");
    caption(pairs, "sub",
            "Percentages show the fraction of each source’s verified distinct bytes.");
}

static void toggle_chart(GtkWidget *button, gpointer data)
{
    struct plot *plot = data;
    plot->treemap = !plot->treemap;
    struct page *p = g_object_get_data(G_OBJECT(button), "usage-page");
    p->usage_treemap = plot->treemap;
    gtk_button_set_label(GTK_BUTTON(button), plot->treemap ? "Rings" : "Treemap");
    GtkWidget *area = g_object_get_data(G_OBJECT(button), "area");
    gtk_widget_queue_draw(area);
}

static void open_bucket(struct page *p, const char *bucket)
{
    /* A location belongs to a member of this group only. */
    g_object_set_data(G_OBJECT(p->box), "location-id", NULL);
    g_object_set_data(G_OBJECT(p->box), "location-path", NULL);
    replace(&p->selection, bucket);
    p->offset = 0;
    render(p);
}

static void usage_hit(GtkGestureClick *gesture, int count, double x, double y, gpointer data)
{
    (void)gesture;
    struct plot *plot = data;
    if (count != 1 || !plot->targets || plot->total <= 0)
        return;
    double w = gtk_widget_get_width(plot->canvas), h = gtk_widget_get_height(plot->canvas);
    double r = .39 * MIN(w, h);
    double dx = x - w / 2., dy = y - h / 2.;
    if (!plot->treemap && fabs(hypot(dx, dy) - r) > r / 7)
        return;
    double angle = atan2(dy, dx) + G_PI / 2;
    if (angle < 0)
        angle += 2 * G_PI;
    double point = angle * plot->total / (2 * G_PI);
    for (guint i = 0; i < plot->targets->len; ++i) {
        struct edge e = g_array_index(plot->edges, struct edge, i);
        const cairo_rectangle_t *box = plot->bounds + i;
        point -= e.bytes;
        if (plot->treemap ? (x >= box->x && x < box->x + box->width && y >= box->y &&
                             y < box->y + box->height)
                          : point < 0) {
            const char *bucket = g_ptr_array_index(plot->targets, i);
            if (bucket)
                open_bucket(plot->usage_tab, bucket);
            else
                gtk_widget_activate_action(plot->buckets, "list.scroll-to-item", "u", i);
            return;
        }
    }
}

static void cancel_usage(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    stop_directory(p);
    gtk_widget_set_sensitive(button, FALSE);
    gtk_button_set_label(GTK_BUTTON(button), "Stopping…");
}

static const char *usage_modes[] = {NULL,     "extension", "year",   "created", "size",
                                    "copies", "status",    "format", "source",  "folder"};
static const char *usage_headings[] = {"Folder tree",
                                       "Extension",
                                       "Modified year (UTC)",
                                       "Created year (UTC)",
                                       "Size band",
                                       "Known sources",
                                       "Verification and plan",
                                       "Detected format",
                                       "Source",
                                       "Containing folder",
                                       NULL};

const char *cc_usage_dimension(struct page *p)
{
    return p->usage_mode ? usage_modes[p->usage_mode] : "folder";
}

static void usage_apply(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    p->usage_mode = gtk_drop_down_get_selected(g_object_get_data(G_OBJECT(button), "mode"));
    p->usage_measure = gtk_drop_down_get_selected(g_object_get_data(G_OBJECT(button), "measure"));
    GtkEditable *query = g_object_get_data(G_OBJECT(button), "usage-query");
    if (query) {
        replace(&p->usage_query, gtk_editable_get_text(query));
    }
    if (!p->usage_mode && p->usage_measure >= 2) {
        p->sort_key = (p->sort_key & ELIGIBLE) |
                      (p->usage_measure == 3 ? 4 : p->usage_measure == 5 ? 5 : 3);
        p->usage_measure = 0;
        message(p->desk,
                "Tree areas use logical bytes. Use grouping for non-additive measurements.");
    }
    cc_usage_reset(p);
    render(p);
}

static void filter_usage(GtkEntry *entry, gpointer data)
{
    (void)entry;
    g_signal_emit_by_name(data, "clicked");
}

static void usage_scope(GtkWidget *button, gpointer data)
{
    open_bucket(data, g_object_get_data(G_OBJECT(button), "bucket"));
}

static void usage_match(GtkWidget *button, gpointer data)
{
    cc_usage_open(data, g_object_get_data(G_OBJECT(button), "source"),
                  g_object_get_data(G_OBJECT(button), "path"));
}

/* Source and folder groups carry stable catalog UUIDs, including when
 * duplicate display labels or paths occur on different disks. */
static char *usage_label(struct page *p, const char *key)
{
    if (p->usage_mode == 8 || p->usage_mode == 9) {
        const char *slash = strchr(key, '/');
        g_autofree char *id = slash ? g_strndup(key, slash - key) : g_strdup(key);
        char **s = lookup(p->desk, id);
        if (s)
            return g_strdup_printf("%s    [%.8s]%s%s", s[label], id, slash ? "    " : "",
                                   slash ? slash : "");
    }
    return g_strdup(key);
}

static void usage_setup(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    gboolean members = g_object_get_data(G_OBJECT(factory), "members") != NULL;
    GtkWidget *line = row(NULL, 8);
    if (members)
        caption(line, "sub", "%s", "");
    GtkWidget *button = stretch(action(line, "", "link",
                                      members ? G_CALLBACK(usage_match) : G_CALLBACK(usage_scope),
                                      data));
    if (!members)
        caption(line, "mono", "%s", "");
    caption(line, "mono", "%s", "");
    g_object_set_data(G_OBJECT(item), "open", button);
    gtk_list_item_set_child(item, line);
}

static void usage_text(GtkWidget *widget, const char *value)
{
    g_autofree char *text = g_utf8_make_valid(value, -1);
    GtkWidget *child = GTK_IS_BUTTON(widget) ? gtk_button_get_child(GTK_BUTTON(widget)) : widget;
    gtk_label_set_text(GTK_LABEL(child), text);
    gtk_widget_set_tooltip_text(widget, text);
}

static guint64 usage_value(const struct cc_usage_entry *entry, guint measure)
{
    switch (measure) {
    case 1: return entry->files;
    case 2: return entry->distinct;
    case 3: return entry->bytes - entry->distinct - entry->unverified;
    case 4: return entry->growth;
    case 5: return entry->unverified;
    default: return entry->bytes;
    }
}

static void usage_bind(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    struct page *p = data;
    gboolean members = g_object_get_data(G_OBJECT(factory), "members") != NULL;
    GtkWidget *line = gtk_list_item_get_child(item);
    GtkWidget *button = g_object_get_data(G_OBJECT(item), "open");
    GtkWidget *amount = gtk_widget_get_last_child(line);
    const struct cc_usage_entry *entry = cc_usage_item(item);
    gtk_widget_set_sensitive(button, entry != NULL);
    GtkWidget *detail = members ? gtk_widget_get_first_child(line)
                                : gtk_widget_get_next_sibling(button);
    if (!entry) {
        usage_text(button, "Cannot read measurement");
        usage_text(detail, "");
        usage_text(amount, "");
        return;
    }
    if (members) {
        char **s = lookup(p->desk, entry->id);
        g_autofree char *name = g_strdup_printf("%s    [%.8s]", s ? s[label] : "Unavailable", entry->id);
        usage_text(detail, name);
        g_autofree char *path = cc_display_path(entry->path);
        usage_text(button, path);
        g_object_set_data_full(G_OBJECT(button), "source", g_strdup(entry->id), g_free);
        g_object_set_data_full(G_OBJECT(button), "path", g_strdup(entry->path), g_free);
    } else {
        g_autofree char *name = usage_label(p, entry->path);
        usage_text(button, name);
        g_object_set_data_full(G_OBJECT(button), "bucket", g_strdup(entry->path), g_free);
        g_autofree char *files_text = g_strdup_printf("%" G_GUINT64_FORMAT " files", (guint64)entry->files);
        usage_text(detail, files_text);
    }
    guint measure = members || p->usage_measure == 1 ? 0 : p->usage_measure;
    g_autofree char *value = g_format_size_full(usage_value(entry, measure), G_FORMAT_SIZE_IEC_UNITS);
    usage_text(amount, value);
}

static GtkWidget *usage_list(struct page *p, GtkWidget *box, GListModel *model, gboolean members)
{
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_object_set_data(G_OBJECT(factory), "members", GINT_TO_POINTER(members));
    g_signal_connect(factory, "setup", G_CALLBACK(usage_setup), p);
    g_signal_connect(factory, "bind", G_CALLBACK(usage_bind), p);
    GtkNoSelection *selection = gtk_no_selection_new(g_object_ref(model));
    GtkWidget *list = gtk_list_view_new(GTK_SELECTION_MODEL(selection), factory);
    gtk_widget_add_css_class(list, "path-list");
    cc_control_name(list, members ? "Files in group" : "Disk Usage groups");
    GtkWidget *frame = cc_file_scroll(scroll(box, list));
    gtk_widget_set_size_request(frame, 240, 290);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(frame), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    return list;
}

static void usage_detail(struct page *p, GListModel *model)
{
    GtkWidget *nav = row(p->content, 10);
    action(nav, "Back to groups", "border", G_CALLBACK(usage_scope), p);
    g_autofree char *title = usage_label(p, p->selection);
    guint n = g_list_model_get_n_items(model);
    stretch(caption(nav, "strong", "%s    /    %u files", title, n));
    if (n)
        usage_list(p, p->content, model, TRUE);
    else
        caption(p->content, "sub", "No files in this group.");
}

static void usage_rows(struct page *p)
{
    struct cc_usage_index *index = g_object_steal_data(G_OBJECT(p->content), "usage-index");
    const struct cc_usage_page *page = cc_usage_page(index);
    gboolean members = p->selection && *p->selection;
    if (!page || page->kind != (members ? CC_USAGE_MEMBERS : CC_USAGE_GROUPS)) {
        cc_usage_index_free(index);
        caption(p->content, "gold", "Missing usage index. Apply this selection again.");
        return;
    }
    g_autoptr(GListModel) model = cc_usage_model(index);
    {
        char **s = lookup(p->desk, cc_usage_source(p));
        report_menu(p, p->header);
        GtkWidget *scope = row(p->content, 8);
        caption(scope, "sub", "%s    /%s", s ? s[label] : cc_usage_title(p), p->path);
        if (*cc_usage_expression(p))
            stretch(caption(scope, "mono", "Matching    /    %s", cc_usage_expression(p)));
        if (cc_usage_child(p))
            stretch(caption(scope, "mono", "Child names containing %s", cc_usage_child(p)));
        if (p->sort_key & ELIGIBLE)
            caption(scope, "gold", "Project rejections excluded");
    }
    if (p->selection && *p->selection) {
        usage_detail(p, model);
        return;
    }
    GtkWidget *area = card(p->content, usage_headings[p->usage_mode]);
    {
        const struct cc_usage_entry *scope = &page->total;
        g_autofree char *logical_bytes = g_format_size_full(scope->bytes, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *unique = g_format_size_full(scope->distinct, G_FORMAT_SIZE_IEC_UNITS);
        guint64 n = page->groups;
        GtkWidget *nav = row(area, 8);
        stretch(caption(nav, "strong", "%" G_GUINT64_FORMAT " files    /    %s logical    /    %s verified distinct",
                        (guint64)scope->files, logical_bytes, unique));
        if (n != g_list_model_get_n_items(model)) {
            caption(area, "gold", "Incomplete group index. Apply this selection again.");
            return;
        }
        caption(nav, "sub", "%" G_GUINT64_FORMAT " groups", n);
        if (page->pending)
            caption(area, "gold", "%" G_GUINT64_FORMAT " unverified files excluded from distinct bytes.",
                    (guint64)page->pending);
        g_autofree char *repeated = g_format_size_full(usage_value(scope, 3), G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *growth = g_format_size_full(scope->growth, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *unverified_size = g_format_size_full(scope->unverified, G_FORMAT_SIZE_IEC_UNITS);
        caption(area, "mono", "%s repeated    /    %s potential plan growth    /    %s unverified",
                repeated, growth, unverified_size);
        cc_capacity_scope(p, area, scope->distinct, scope->unverified, page->pending, TRUE);
        if (p->usage_measure >= 2 && p->usage_measure != 5)
            caption(area, "sub",
                    "Groups may overlap. The overall total counts identical bytes once.");
        if (p->usage_mode == 1)
            caption(
                area, "sub",
                "Based on the last extension. File contents were not used to identify formats.");
        if (p->usage_mode == 5)
            caption(area, "sub",
                    "Known verified copies in all catalogs. An unverified file may add another "
                    "source.");
        if (p->usage_mode == 7)
            caption(area, "sub",
                    "Header signatures only. Unknown means no signature matched. "
                    "Rehash to populate unobserved files.");
    }
    GtkWidget *line = row(area, 20);
    GtkWidget *canvas = stretch(column(line, 12));
    struct plot *plot = chart(p->desk, canvas, FALSE, "");
    plot->treemap = p->usage_treemap;
    plot->usage_tab = p;
    plot->targets = g_ptr_array_new_with_free_func(g_free);
    GtkGesture *press = gtk_gesture_click_new();
    g_signal_connect(press, "pressed", G_CALLBACK(usage_hit), plot);
    gtk_widget_add_controller(plot->canvas, GTK_EVENT_CONTROLLER(press));
    GtkWidget *drawing = gtk_widget_get_first_child(canvas);
    gtk_widget_add_css_class(drawing, "usage-buckets");
    gtk_widget_set_size_request(drawing, 285, 285);
    GtkWidget *toggle = action(canvas, plot->treemap ? "Rings" : "Treemap", "border",
                               G_CALLBACK(toggle_chart), plot);
    g_object_set_data(G_OBJECT(toggle), "area", drawing);
    g_object_set_data(G_OBJECT(toggle), "usage-page", p);
    g_object_set_data(G_OBJECT(p->header), "chart-toggle", toggle);
    plot->buckets = usage_list(p, line, model, FALSE);
    guint64 total = 0;
    guint64 individual = page->groups - page->remaining;
    for (guint64 i = 0; i < individual + !!page->remaining; ++i) {
        struct cc_usage_entry entry = page->tail;
        gboolean rest = i == individual;
        if (!rest && !cc_usage_entry(index, i, &entry))
            break;
        guint64 weight = usage_value(&entry, p->usage_measure);
        total += weight;
        edge(plot, 0, 0, weight);
        g_autofree char *name = rest ? g_strdup_printf("%" G_GUINT64_FORMAT " more groups",
                                                       (guint64)page->remaining)
                                     : usage_label(p, entry.path);
        g_ptr_array_add(plot->labels, g_utf8_make_valid(name, -1));
        g_ptr_array_add(plot->targets, rest ? NULL : g_strdup(entry.path));
        if (rest)
            caption(canvas, "sub", "Last segment combines %" G_GUINT64_FORMAT " more groups.",
                    (guint64)page->remaining);
    }
    plot->bounds = g_new0(cairo_rectangle_t, plot->labels->len);
    g_free(plot->text);
    plot->text = p->usage_measure == 1
                     ? g_strdup_printf("%" G_GUINT64_FORMAT " files", total)
                     : g_format_size_full(total, G_FORMAT_SIZE_IEC_UNITS);
    caption(canvas, "strong", "%s    /    Sum of all groups", plot->text);
}

struct capacity_inputs {
    GtkWidget *drive, *reserve, *records, *overhead, *unit, *result;
    guint64 low, extra, plan;
    gboolean known;
};

static char *units(long double bytes)
{
    if (bytes > 0 && bytes < 10000000.L)
        return g_strdup_printf("%.0Lf bytes", bytes);
    return g_strdup_printf("%.2Lf GB   /   %.2Lf GiB", bytes / 1e9L, bytes / 1073741824.L);
}

static GtkWidget *amount_entry(GtkWidget *line, const char *label_text, const char *initial)
{
    GtkWidget *cell = stretch(column(line, 5));
    GtkWidget *title = caption(cell, "small", "%s", label_text);
    GtkWidget *entry = input(cell, "0", initial);
    gtk_label_set_mnemonic_widget(GTK_LABEL(title), entry);
    gtk_entry_set_input_purpose(GTK_ENTRY(entry), GTK_INPUT_PURPOSE_NUMBER);
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 10);
    cc_field_hint(cell, entry);
    return entry;
}

static gboolean amount(GtkWidget *entry, long double *number)
{
    g_autofree char *value = g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry)));
    g_strstrip(value);
    char *comma = strchr(value, ',');
    if (comma)
        *comma = '.';
    char *end;
    double parsed = g_ascii_strtod(value, &end);
    if (*end || end == value || !isfinite(parsed) || parsed < 0 || parsed > 2e10)
        return FALSE;
    *number = parsed;
    return TRUE;
}

static void requirement(GtkWidget *box, const char *title, long double payload,
                        long double allowance, long double fraction, long double drive)
{
    long double needed = ceill((payload + allowance) / fraction);
    long double delta = drive - needed;
    g_autofree char *required = units(needed);
    g_autofree char *balance = units(fabsl(delta));
    GtkWidget *line = row(box, 12);
    GtkWidget *subject = stretch(caption(line, "strong", "%s", title));
    gtk_widget_set_size_request(subject, 190, -1);
    GtkWidget *value = stretch(caption(line, "mono", "%s", required));
    gtk_widget_set_size_request(value, 230, -1);
    GtkWidget *status = stretch(caption(line, delta >= 0 ? "mint" : "gold", "%s    %s",
                                        delta >= 0 ? "Headroom" : "Shortfall", balance));
    gtk_widget_set_size_request(status, 290, -1);
}

static void estimate(GtkWidget *widget, gpointer data)
{
    struct capacity_inputs *inputs = data;
    GtkWidget *box = inputs->result;
    (void)widget;
    clear_box(box);
    long double drive, reserve, records, overhead;
    gboolean valid_drive = amount(inputs->drive, &drive) && drive > 0;
    gboolean valid_reserve = amount(inputs->reserve, &reserve) && reserve < 100;
    gboolean valid_records = amount(inputs->records, &records);
    gboolean valid_overhead = amount(inputs->overhead, &overhead);
    cc_field_problem(inputs->drive, valid_drive ? NULL : "Enter a capacity above zero.");
    cc_field_problem(inputs->reserve, valid_reserve ? NULL : "Use 0 to less than 100 percent.");
    cc_field_problem(inputs->records, valid_records ? NULL : "Enter zero or more.");
    cc_field_problem(inputs->overhead, valid_overhead ? NULL : "Enter zero or more.");
    if (!valid_drive || !valid_reserve || !valid_records || !valid_overhead)
        return;
    static const long double scales[] = {1e9L, 1073741824.L, 1e12L, 1099511627776.L};
    guint unit = gtk_drop_down_get_selected(GTK_DROP_DOWN(inputs->unit));
    if (unit >= G_N_ELEMENTS(scales))
        return;
    drive = roundl(drive * scales[unit]);
    long double allowance = roundl(records * scales[unit % 2]) + roundl(overhead * scales[unit % 2]);
    long double fraction = (100.L - reserve) / 100.L;
    g_autofree char *drive_text = units(drive);
    g_autofree char *space = units(allowance);
    caption(box, "link", "Drive    %s      ·      Allowances    %s", drive_text, space);
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(box, "small", "CAPACITY REQUIRED    /    INCLUDING %.2Lf%% FREE SPACE", reserve);
    requirement(box, "Verified only", inputs->low, allowance, fraction, drive);
    if (inputs->known)
        requirement(box, "All files, high end", (long double)inputs->low + inputs->extra, allowance,
                    fraction, drive);
    else
        caption(box, "gold",
                "Upper bound unknown. Complete the missing inventory before sizing a drive.");
    requirement(box, "Current plan", inputs->plan, allowance, fraction, drive);
    caption(
        box, "sub",
        "Headroom compares drive capacity with the required capacity after reserving free space.");
}

static void change_unit(GtkDropDown *unit, GParamSpec *spec, gpointer data)
{
    (void)spec;
    estimate(GTK_WIDGET(unit), data);
}

static void capacity_form(struct page *p, GtkWidget *parent, const char *title,
                          guint64 unique_bytes, guint64 extra, guint64 count, gboolean known)
{
    GtkWidget *form = card(parent, title);
    struct capacity_inputs *inputs = g_new0(struct capacity_inputs, 1);
    g_object_set_data_full(G_OBJECT(form), "capacity", inputs, g_free);
    inputs->low = unique_bytes;
    inputs->plan = p->desk->planned;
    inputs->extra = extra;
    inputs->known = known;
    g_autofree char *minimum = units(inputs->low);
    g_autofree char *maximum =
        inputs->known ? units((long double)inputs->low + inputs->extra) : g_strdup("Unknown");
    g_autofree char *planned = units(inputs->plan);
    GtkWidget *stats = row(form, 14);
    const char *titles[] = {"MINIMUM FILE DATA", "MAXIMUM FILE DATA", "CURRENT PLAN"};
    const char *values[] = {minimum, maximum, planned};
    for (guint i = 0; i < G_N_ELEMENTS(titles); i++) {
        GtkWidget *cell = stretch(column(stats, 6));
        caption(cell, "small", "%s", titles[i]);
        caption(cell, "strong", "%s", values[i]);
    }
    if (inputs->known) {
        g_autofree char *unresolved = units(inputs->extra);
        if (count == 1)
            caption(form, "gold", "1 unverified file    /    %s    /    May repeat or be new.",
                    unresolved);
        else if (count)
            caption(form, "gold",
                    "%" G_GUINT64_FORMAT
                    " unverified files    /    %s    /    May all repeat or all be new.",
                    count, unresolved);
        else
            caption(form, "sub", "No unverified files in this scope.");
    }
    GtkWidget *line = row(form, 12);
    inputs->drive = amount_entry(line, "DRIVE CAPACITY", "500");
    const char *sizes[] = {"GB", "GiB", "TB", "TiB", NULL};
    inputs->unit = put(line, gtk_drop_down_new_from_strings(sizes), NULL);
    gtk_widget_set_tooltip_text(inputs->unit, "Drive capacity unit");
    gtk_accessible_update_property(GTK_ACCESSIBLE(inputs->unit), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Drive capacity unit", -1);
    inputs->reserve = amount_entry(line, "KEEP FREE (%)", "20");
    inputs->records = amount_entry(line, "ARCHIVE RECORDS", "2");
    inputs->overhead = amount_entry(line, "OTHER OVERHEAD", "10");
    caption(form, "sub", "Allowances use GB for GB or TB drives and GiB for GiB or TiB drives.");
    inputs->result = column(form, 14);
    GtkWidget *entries[] = {inputs->drive, inputs->reserve, inputs->records, inputs->overhead};
    for (guint i = 0; i < G_N_ELEMENTS(entries); i++)
        g_signal_connect(entries[i], "changed", G_CALLBACK(estimate), inputs);
    g_signal_connect(inputs->unit, "notify::selected", G_CALLBACK(change_unit), inputs);
    estimate(NULL, inputs);
    GtkWidget *notes = card(parent, "How the estimate works");
    caption(notes, "sub",
            "Required capacity = (file data + archive records + other overhead) ÷ (1 − reserve "
            "fraction).");
    caption(notes, "sub",
            "Assumes a complete listing and unchanged lengths. Excluded subtrees are outside this "
            "estimate.");
    caption(
        notes, "sub",
        "Logical lengths may differ from allocated space. Check the actual target before copying.");
}

/* Only build the calculator when requested. A rapidly following Statistics
 * panel must not create controls or perform a second merge on every click. */
struct capacity_scope {
    struct page *p;
    guint64 unique_bytes, extra, count;
    gboolean known;
};

static void expand_capacity(GtkExpander *expander, GParamSpec *property, gpointer context)
{
    (void)property;
    struct capacity_scope *scope = context;
    if (!gtk_expander_get_expanded(expander) || gtk_expander_get_child(expander))
        return;
    GtkWidget *box = column(NULL, 8);
    gtk_expander_set_child(expander, box);
    capacity_form(scope->p, box, "Selected scope    /    Current plan across all sources",
                  scope->unique_bytes, scope->extra, scope->count, scope->known);
}

void cc_capacity_scope(struct page *p, GtkWidget *box, guint64 unique_bytes, guint64 extra,
                       guint64 count, gboolean known)
{
    struct capacity_scope *scope = g_new(struct capacity_scope, 1);
    *scope = (struct capacity_scope){p, unique_bytes, extra, count, known};
    GtkWidget *expander = put(box, gtk_expander_new("Capacity Planner for this scope"), NULL);
    g_object_set_data_full(G_OBJECT(expander), "capacity-scope", scope, g_free);
    g_signal_connect(expander, "notify::expanded", G_CALLBACK(expand_capacity), scope);
}

static void inventory_units(GtkToggleButton *toggle, gpointer data)
{
    GtkWidget *grid = data;
    const char *metric = gtk_toggle_button_get_active(toggle) ? "groups" : "volume";
    for (GtkWidget *w = gtk_widget_get_first_child(grid); w; w = gtk_widget_get_next_sibling(w)) {
        const char *value = g_object_get_data(G_OBJECT(w), metric);
        if (value) {
            GtkWidget *text = gtk_button_get_child(GTK_BUTTON(w));
            gtk_label_set_text(GTK_LABEL(text), value);
        }
    }
}

static GtkWidget *inventory_cell(struct plot *scope, const char *metric, const char *id,
                                 const char *volume, const char *count)
{
    GtkWidget *button = group_button(scope, volume, metric, id);
    g_object_set_data_full(G_OBJECT(button), "volume", g_strdup(volume), g_free);
    g_object_set_data_full(G_OBJECT(button), "groups", g_strdup(count), g_free);
    g_autofree char *tip =
        g_strdup_printf("%s verified groups    /    %s    ·    Inspect files", count, volume);
    gtk_widget_set_tooltip_text(button, tip);
    return button;
}

static void inventory(struct desk *d, GtkWidget *parent, const struct cc_overview *data,
                      gboolean partial)
{
    GtkWidget *box = card(parent, "Source inventory");
    GtkWidget *options = row(box, 12);
    GtkWidget *units =
        put(options, gtk_toggle_button_new_with_label("Show group counts"), "border");
    stretch(caption(
        options, "sub", "%s",
        partial ? "Available verified content. Exclusive totals are unknown."
                : "Distinct, shared and only here use verified content across the project."));
    GtkWidget *grid = gtk_grid_new();
    GtkWidget *inventory_frame = scroll(box, grid);
    g_signal_connect(units, "toggled", G_CALLBACK(inventory_units), grid);
    g_autoptr(GPtrArray) ids = g_ptr_array_new_with_free_func(g_free);
    struct plot scope = {.desk = d, .ids = ids};
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        if (!missing_catalog(s))
            g_ptr_array_add(ids, g_strdup(s[uuid]));
    }
    g_autoptr(GHashTable) by_id = g_hash_table_new(g_str_hash, g_str_equal);
    for (size_t i = 0; i < data->count; ++i)
        g_hash_table_insert(by_id, data->sources[i].uuid, data->sources + i);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 16);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 9);
    const char *head[] = {"SOURCE", "FILES",     "LOGICAL", "DISTINCT",
                          "SHARED", "ONLY HERE", "PENDING", "CATALOG"};
    for (guint i = 0; i < G_N_ELEMENTS(head); i++) {
        GtkWidget *w = caption(NULL, "small", "%s", head[i]);
        gtk_grid_attach(GTK_GRID(grid), stretch(w), i, 0, 1, 1);
    }
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        if (missing_catalog(s)) {
            gtk_grid_attach(GTK_GRID(grid), link_view(NULL, d, scan, s[uuid], s[label], "link"), 0,
                            i + 1, 1, 1);
            gtk_grid_attach(GTK_GRID(grid),
                            caption(NULL, "gold", "Missing catalog    /    Unknown contribution"),
                            1, i + 1, 7, 1);
            continue;
        }
        g_autofree char *db = size_text(s[catalog_size]);
        g_autofree char *all = size_text(s[logical]);
        g_autofree char *unique = size_text(s[distinct]);
        g_autofree char *shared = NULL, *common = NULL, *local = NULL, *exclusive = NULL;
        const struct cc_overlap_row *e = g_hash_table_lookup(by_id, s[uuid]);
        if (e) {
            guint64 total = g_ascii_strtoull(s[distinct], NULL, 10);
            guint64 part = e->bytes;
            guint64 n = g_ascii_strtoull(s[groups], NULL, 10);
            guint64 overlap = e->groups;
            if (part <= total && overlap <= n) {
                shared = g_format_size_full(part, G_FORMAT_SIZE_IEC_UNITS);
                common = g_strdup_printf("%" G_GUINT64_FORMAT, overlap);
                if (!partial) {
                    local = g_format_size_full(total - part, G_FORMAT_SIZE_IEC_UNITS);
                    exclusive = g_strdup_printf("%" G_GUINT64_FORMAT, n - overlap);
                }
                cc_statistics_overlap(d, s, e);
            }
        }
        GtkWidget *cells[] = {link_view(NULL, d, files, s[uuid], s[label], "link"),
                              cc_statistics_link(d, s[uuid], "logical", s[n_files]),
                              cc_statistics_link(d, s[uuid], "logical", all),
                              inventory_cell(&scope, "contains", s[uuid], unique, s[groups]),
                              shared ? inventory_cell(&scope, "extra", s[uuid], shared, common)
                                     : caption(NULL, NULL, "—"),
                              local ? inventory_cell(&scope, "only", s[uuid], local, exclusive)
                                    : caption(NULL, NULL, "—"),
                              cc_statistics_link(d, s[uuid], "pending", s[pending]),
                              caption(NULL, NULL, "%s", db)};
        for (guint j = 0; j < G_N_ELEMENTS(cells); j++) {
            gtk_grid_attach(GTK_GRID(grid), cells[j], j, i + 1, 1, 1);
        }
    }
    cc_grid_strip(inventory_frame, grid, G_N_ELEMENTS(head));
    caption(box, "sub",
            "Project totals count shared content once. Catalog size is the index file.");
    if (partial)
        return;
    GtkWidget *unplanned = row(box, 6);
    caption(unplanned, "small", "ONE SOURCE, OUTSIDE THE PLAN");
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        put(unplanned, pair_button(d, s[label], s[uuid], NULL), NULL);
    }
}

/* A matrix is expensive for a wide project. Build it on demand in a fresh
 * comparison, without mutating a pinned or independently filtered tab. */
static void open_scope_matrix(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct page *view = cc_new_tab(p->desk, compare, NULL, main_group);
    if (p->type == capacity) {
        GHashTableIter iter;
        gpointer id;
        g_hash_table_iter_init(&iter, p->omit);
        while (g_hash_table_iter_next(&iter, &id, NULL))
            g_hash_table_add(view->omit, g_strdup(id));
    }
    render(view);
}

static void bind_copy_count(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer unused)
{
    (void)factory;
    (void)unused;
    GtkStringObject *record = gtk_list_item_get_item(item);
    gtk_list_item_set_child(item, caption(NULL, "mono", "%s", gtk_string_object_get_string(record)));
}

static void copy_counts(struct page *p, const struct cc_overview *data)
{
    if (!data->groups)
        return;
    GtkWidget *box = column(p->content, 6);
    GtkWidget *bar = row(box, 10);
    GtkWidget *expander = put(bar, gtk_toggle_button_new_with_label("Verified copy counts"), "border");
    action(bar, "Open pair matrix", "link", G_CALLBACK(open_scope_matrix), p);
    GtkStringList *model = gtk_string_list_new(NULL);
    for (guint i = 0; i < 2; ++i) {
        size_t length = i ? data->path_bins : data->source_bins;
        const struct cc_multiplicity *bins = i ? data->by_path : data->by_source;
        for (size_t j = 0; j < length; ++j) {
            g_autofree char *size = g_format_size_full(bins[j].bytes, G_FORMAT_SIZE_IEC_UNITS);
            g_autofree char *line = g_strdup_printf(
                "%s  %8" G_GUINT64_FORMAT "    /    %8" G_GUINT64_FORMAT " groups    /    %s",
                i ? "Paths  " : "Sources", bins[j].copies, bins[j].groups, size);
            gtk_string_list_append(model, line);
        }
    }
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "bind", G_CALLBACK(bind_copy_count), NULL);
    GtkWidget *counts = column(box, 5);
    caption(counts, "sub", "%zu of %zu catalogs    /    Verified content only    /    "
                           "Multiple paths can share one source.", data->count, data->requested);
    GtkWidget *list = gtk_list_view_new(GTK_SELECTION_MODEL(gtk_no_selection_new(G_LIST_MODEL(model))),
                                        factory);
    gtk_accessible_update_property(GTK_ACCESSIBLE(list), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Verified copy counts by source and path", -1);
    GtkWidget *frame = scroll(counts, list);
    gtk_widget_set_vexpand(frame, FALSE);
    gtk_widget_set_size_request(frame, -1, 150);
    gtk_widget_set_visible(counts, FALSE);
    g_object_bind_property(expander, "active", counts, "visible", G_BINDING_SYNC_CREATE);
    g_object_set_data(G_OBJECT(expander), "counts", list);
}

static void overview_rows(struct desk *d, struct page *p, char **lines, const char *error)
{
    clear_box(p->content);
    if (error) {
        if (p->type == capacity)
            caption(p->content, "strong", "Incomplete inventory    /    Upper bound unknown");
        caption(p->content, "gold", "%s", error);
        return;
    }
    if (p->type == usage) {
        usage_rows(p);
        return;
    }
    if (p->type == compare) {
        cc_compare_rows(d, p, lines);
        return;
    }
    const struct cc_overview *data = d->overview_reply;
    if (!data) {
        caption(p->content, "gold", "No comparison result available");
        return;
    }
    if (!data->count) {
        caption(p->content, "title", "%s", d->name);
        caption(p->content, "gold", "0 of %zu catalogs available. Project totals unknown.",
                data->requested);
        inventory(d, p->content, data, TRUE);
        return;
    }
    if (p->type == capacity) {
        const char *title = data->requested == d->sources->len
                                ? "Capacity Planner    /    Offline    /    All project catalogs"
                                : "Capacity Planner    /    Offline    /    Selected catalogs";
        capacity_form(p, p->content, title, data->bytes, data->unresolved, data->pending,
                      data->requested == data->count);
        copy_counts(p, data);
        return;
    }
    guint64 bytes = data->bytes, on_one = data->single, unverified = data->pending;
    guint64 outside = data->outside;
    guint available = data->count;
    GtkWidget *box = p->content;
    GtkWidget *headline = row(box, 10);
    stretch(caption(headline, "title", "%s", d->name));
    link_view(headline, d, output, NULL, "Open virtual output", "primary");
    caption(box, "sub", "%u %s    /    %" G_GUINT64_FORMAT " distinct verified %s    /    %s",
            d->sources->len, d->sources->len == 1 ? "source" : "sources", data->groups,
            data->groups == 1 ? "file" : "files", d->approved ? "Approved" : "Draft");
    if (available < d->sources->len || unverified || d->unavailable) {
        caption(box, "gold",
                "%u of %u catalogs available    /    %" G_GUINT64_FORMAT
                " known unverified files. Missing content and exclusivity are unknown.",
                available, d->sources->len, unverified);
        GtkWidget *known = card(box, "Verified content    /    Lower bounds");
        measure(d, known, "Distinct", bytes, "mint", "distinct");
        measure(d, known, "In the plan", bytes - MIN(bytes, outside), "mint", "planned");
        measure(d, known, "Outside the plan", outside, "gold", "outside");
        link_view(known, d, compare, NULL, "Inspect verified overlaps", "link");
        if (!d->unavailable)
            link_view(known, d, capacity, NULL, "Estimate capacity range", "link");
        inventory(d, box, data, TRUE);
        copy_counts(p, data);
        return;
    }
    GtkWidget *cards = row(box, 14);
    GtkWidget *chart_box = card(cards, "All distinct content");
    GtkWidget *line = row(chart_box, 16);
    g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
    struct plot *plot = chart(d, line, FALSE, size);
    edge(plot, 0, 0, bytes - MIN(bytes, outside));
    edge(plot, 0, 0, on_one);
    edge(plot, 0, 0, outside - MIN(outside, on_one));
    GtkWidget *legend = stretch(column(line, 18));
    gtk_widget_set_valign(legend, GTK_ALIGN_CENTER);
    measure(d, legend, "●    In the plan", bytes - MIN(bytes, outside), "mint", "planned");
    measure(d, legend, "●    One source, outside plan", on_one, "gold",
            "? sources:1 plan:out distinct:yes");
    measure(d, legend, "●    Shared, outside plan", outside - MIN(outside, on_one), "link",
            "? sources:2.. plan:out distinct:yes");
    put(legend, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(legend, "sub", "%" G_GUINT64_FORMAT " %s verification", unverified,
            unverified == 1 ? "file needs" : "files need");
    GtkWidget *planning = card(cards, "Capacity Planner");
    put(planning, cc_statistics_link(d, NULL, "distinct", size), "section-title");
    caption(planning, NULL, "For all verified content");
    caption(planning, "link", "≈ %.2f GB", bytes / 1e9);
    caption(planning, "sub", "Before overhead and free space.");
    link_view(planning, d, capacity, NULL, "Test a drive size", "primary");
    inventory(d, box, data, FALSE);
    copy_counts(p, data);
}

static void show_folder(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    struct page *file_view = show(p->desk, files, p->id, main_group);
    if (strcmp(file_view->path, p->path) || g_strcmp0(file_view->folder_filter, p->folder_filter)) {
        replace(&file_view->path, p->path);
        replace(&file_view->folder_filter, p->folder_filter);
        file_view->offset = 0;
        replace(&file_view->selection, NULL);
        render(file_view);
    }
}

static void compare_scope(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkWidget *checks = g_object_get_data(G_OBJECT(button), "checks");
    p->offset = 0;
    g_hash_table_remove_all(p->omit);
    for (GtkWidget *w = gtk_widget_get_first_child(checks); w; w = gtk_widget_get_next_sibling(w)) {
        const char *id = g_object_get_data(G_OBJECT(w), "uuid");
        if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(w)))
            g_hash_table_add(p->omit, g_strdup(id));
    }
    render(p);
}

void dashboard(struct page *p)
{
    struct desk *d = p->desk;
    if (p->type == usage) {
        g_object_set_data(G_OBJECT(p->header), "chart-toggle", NULL);
        g_object_set_data(G_OBJECT(p->content), "next-page", NULL);
        gboolean local = *p->id && !p->usage_scope;
        gboolean available = cc_usage_groups_enabled(p);
        if (!available) {
            p->usage_mode = 0;
        }
        cc_usage_controls(p);
        if (local) {
            action(p->header, "Files", "link", G_CALLBACK(show_folder), p);
        }
        if (p->usage_mode >= G_N_ELEMENTS(usage_modes))
            p->usage_mode = 0;
        if (p->usage_measure > (p->usage_mode ? 5u : 1u))
            p->usage_measure = 0;
        const char *measures[] = {"Logical bytes",
                                  "File count",
                                  "Distinct bytes",
                                  "Repeated bytes",
                                  "Potential plan growth",
                                  "Unverified bytes",
                                  NULL};
        GtkWidget *group = put(p->header, gtk_drop_down_new_from_strings(usage_headings), NULL);
        GtkWidget *metric = put(p->header, gtk_drop_down_new_from_strings(measures), NULL);
        gtk_widget_set_visible(group, available);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(group), p->usage_mode);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(metric), p->usage_measure);
        GtkWidget *apply = action(p->header, "Apply", "border", G_CALLBACK(usage_apply), p);
        g_object_set_data(G_OBJECT(apply), "mode", group);
        g_object_set_data(G_OBJECT(apply), "measure", metric);
        g_object_set_data(G_OBJECT(p->header), "usage-apply", apply);
        if (cc_usage_editable(p)) {
            GtkWidget *expression = stretch(
                input(p->actions, "Filter this scope with a Find expression", p->usage_query));
            gtk_widget_set_tooltip_text(expression,
                                        "Enter a Find expression such as "
                                        "? ext:raw,cr2 year:2008..2015 sources:1 plan:out");
            g_object_set_data(G_OBJECT(apply), "usage-query", expression);
            g_signal_connect_object(expression, "activate", G_CALLBACK(filter_usage), apply, 0);
        }
        GtkWidget *loading = row(p->content, 8);
        GtkWidget *progress = stretch(caption(loading, "sub", "Measuring catalog…"));
        g_object_set_data(G_OBJECT(p->header), "directory-progress", progress);
        action(loading, "Cancel", "border", G_CALLBACK(cancel_usage), p);
        if (!p->usage_mode)
            cc_usage_start(p);
        else {
            const char *bucket = p->selection && *p->selection ? p->selection : NULL;
            const char *source = cc_usage_source(p);
            const char *child = cc_usage_child(p);
            if (cc_usage_extended(p)) {
                const char *values[] = {d->cli,
                                        "usage-groups",
                                        d->project,
                                        "--scope",
                                        *source ? source : "-",
                                        p->path,
                                        usage_modes[p->usage_mode],
                                        "0", "0",
                                        p->sort_key & ELIGIBLE ? "eligible" : "all",
                                        bucket ? bucket : ""};
                g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
                for (guint i = 0; i < G_N_ELEMENTS(values); ++i)
                    g_ptr_array_add(args, g_strdup(values[i]));
                if (!cc_usage_scope_args(p, args)) {
                    clear_box(p->content);
                    caption(p->content, "gold", "Selection unavailable. Choose the scope again.");
                    return;
                }
                g_ptr_array_add(args, NULL);
                submit(d, p, overview_rows, (const char **)args->pdata);
                return;
            }
            if (!cc_usage_editable(p) && !child && !*cc_usage_expression(p)) {
                clear_box(p->content);
                caption(p->content, "gold", "Search unavailable. Choose the scope again.");
                return;
            }
            request(d, p, overview_rows, "usage-groups", d->project, *source ? source : "--all",
                    p->path, usage_modes[p->usage_mode], "0", "0",
                    p->sort_key & ELIGIBLE ? "--eligible-report" : "--report",
                    cc_usage_expression(p), child ? "--children" : bucket, child, bucket, NULL);
        }
    } else if (p->type == compare || p->type == capacity) {
        GtkWidget *checks = column(NULL, 3);
        GtkWidget *selector = gtk_menu_button_new();
        gtk_menu_button_set_label(GTK_MENU_BUTTON(selector), "Select sources");
        GtkWidget *popover = gtk_popover_new();
        GtkWidget *form = column(NULL, 6);
        put(form, checks, NULL);
        GtkWidget *apply = action(form, "Apply", "primary", G_CALLBACK(compare_scope), p);
        g_object_set_data(G_OBJECT(apply), "checks", checks);
        cc_menu_content(popover, form);
        gtk_menu_button_set_popover(GTK_MENU_BUTTON(selector), popover);
        put(p->header, selector, NULL);
        g_autoptr(GPtrArray) args = g_ptr_array_new();
        g_ptr_array_add(args, d->cli);
        g_ptr_array_add(args, p->type == capacity ? "capacity" : "compare");
        g_ptr_array_add(args, d->project);
        guint selected = 0;
        for (guint i = 0; i < d->sources->len; i++) {
            char **s = g_ptr_array_index(d->sources, i);
            g_autofree char *valid = g_utf8_make_valid(s[label], -1);
            g_autofree char *title = missing_catalog(s)
                                         ? g_strdup_printf("%s   ·   Missing catalog", valid)
                                         : g_strdup(valid);
            GtkWidget *check = put(checks, gtk_check_button_new_with_label(title), NULL);
            g_object_set_data_full(G_OBJECT(check), "uuid", g_strdup(s[uuid]), g_free);
            if (!g_hash_table_contains(p->omit, s[uuid])) {
                ++selected;
                if (p->type == capacity || !missing_catalog(s))
                    g_ptr_array_add(args, s[uuid]);
                gtk_check_button_set_active(GTK_CHECK_BUTTON(check), TRUE);
            }
        }
        caption(p->header, "sub", "%s · %u sources    /    Project · %u sources",
                p->type == capacity ? "Capacity" : "Compare", selected, d->sources->len);
        cc_usage_button(p->header, p);
        if (p->type == capacity) {
            if (!selected) {
                caption(p->content, "gold", "Select at least one source");
                return;
            }
            g_ptr_array_add(args, NULL);
            submit(d, p, overview_rows, (const char **)args->pdata);
            caption(p->content, "sub", "Reading indexed content…");
            return;
        }
        resolve_comparison(p);
        guint available = args->len - 3;
        if (!available) {
            if (selected)
                cc_compare_rows(d, p, NULL);
            else
                caption(p->content, "gold", "Select at least one source");
            return;
        }
        p->offset = 0;
        request_comparison(p, args, overview_rows);
    } else {
        gtk_widget_set_visible(p->header, FALSE);
        if (!d->sources->len) {
            caption(p->content, "title", "%s", d->name);
            caption(p->content, "lead", "Start with a mounted folder or a saved catalog.");
            link_view(p->content, d, add_source, NULL, "＋    Add source", "primary");
            return;
        }
        request(d, p, overview_rows, "compare", d->project,
                p->type == overview ? "--explorer" : NULL, NULL);
    }
    caption(p->content, "sub", "Reading indexed content…");
}
