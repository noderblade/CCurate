#include "ui.h"
#include <math.h>

struct point {
    double x, y;
};

struct edge {
    unsigned a, b;
    guint64 bytes;
};

struct plot {
    gboolean graph, treemap;
    GPtrArray *labels;
    GArray *edges;
    double max, total;
    char *text;
    struct desk *desk;
    GPtrArray *ids;
};

static const double colors[][3] = {{.45, .85, .73}, {1, .79, .43},   {.55, .75, 1},
                                   {.82, .66, .96}, {.97, .52, .62}, {.2, .64, .68}};

static void free_plot(gpointer data)
{
    struct plot *plot = data;
    g_array_unref(plot->edges);
    g_ptr_array_unref(plot->labels);
    g_free(plot->text);
    g_ptr_array_unref(plot->ids);
    g_free(plot);
}

static struct point position(guint i, guint n, double w, double h)
{
    double angle = ((double)i / n) * 2 * G_PI - G_PI / 2;
    return (struct point){w / 2 + cos(angle) * (w * .36), h / 2 + sin(angle) * (h * .38)};
}

static void text_at(cairo_t *cr, double x, double y, const char *text, int size)
{
    cairo_text_extents_t ext = {0};
    cairo_set_font_size(cr, size);
    cairo_text_extents(cr, text, &ext);
    cairo_move_to(cr, x - ext.width / 2, y + ext.height / 2);
    cairo_show_text(cr, text);
}

static void draw_blocks(cairo_t *cr, struct plot *plot, guint start, guint end, double x, double y,
                        double w, double h, double total)
{
    if (start >= end || total <= 0 || w < 1 || h < 1)
        return;
    if (end - start == 1) {
        const double *c = colors[start % G_N_ELEMENTS(colors)];
        cairo_set_source_rgb(cr, c[0], c[1], c[2]);
        cairo_rectangle(cr, x, y, w - 1, h - 1);
        cairo_fill(cr);
        if (w > 35 && h > 20) {
            cairo_save(cr);
            cairo_rectangle(cr, x + 4, y + 1, w - 8, h - 2);
            cairo_clip(cr);
            cairo_set_source_rgb(cr, .09, .14, .20);
            text_at(cr, x + w / 2, y + h / 2, g_ptr_array_index(plot->labels, start), 13);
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

static void draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
    struct plot *plot = data;
    double r = .39 * MIN(w, h);
    double angle = -G_PI / 2;
    guint n = plot->labels->len;
    (void)area;
    if (plot->treemap) {
        draw_blocks(cr, plot, 0, n, 0, 0, w, h, plot->total);
        return;
    }
    if (!plot->graph) {
        cairo_set_source_rgb(cr, .25, .30, .36);
        cairo_set_line_width(cr, r / 4);
        cairo_arc(cr, w / 2., h / 2., r, 0, 2 * G_PI);
        cairo_stroke(cr);
    }
    for (guint i = 0; i < plot->edges->len; i++) {
        struct edge e = g_array_index(plot->edges, struct edge, i);
        const double *c = colors[i % G_N_ELEMENTS(colors)];
        if (!e.bytes)
            continue;
        if (plot->graph) {
            struct point a = position(e.a, n, w, h);
            struct point b = position(e.b, n, w, h);
            cairo_set_source_rgba(cr, .48, .72, 1, .72);
            cairo_set_line_width(cr, 1 + sqrt(e.bytes / plot->max) * 8);
            cairo_move_to(cr, a.x, a.y);
            cairo_line_to(cr, b.x, b.y);
            cairo_stroke(cr);
            if (n <= 5) {
                g_autofree char *size = g_format_size_full(e.bytes, G_FORMAT_SIZE_IEC_UNITS);
                cairo_set_source_rgb(cr, .09, .14, .20);
                cairo_rectangle(cr, (a.x + b.x) / 2 - 46, (a.y + b.y) / 2 - 11, 92, 22);
                cairo_fill(cr);
                cairo_set_source_rgb(cr, .8, .9, 1);
                text_at(cr, (a.x + b.x) / 2, (a.y + b.y) / 2, size, 13);
            }
        } else {
            cairo_set_source_rgb(cr, c[0], c[1], c[2]);
            double end = angle + (2 * G_PI * e.bytes / plot->total);
            cairo_arc(cr, w / 2., h / 2., r, angle, end);
            cairo_stroke(cr);
            angle = end;
        }
    }
    if (!plot->graph) {
        cairo_set_source_rgb(cr, .55, .72, .95);
        text_at(cr, w / 2., h / 2., plot->text, 22);
    } else
        for (guint i = 0; i < n; i++) {
            struct point a = position(i, n, w, h);
            const double *c = colors[i % G_N_ELEMENTS(colors)];
            cairo_set_source_rgb(cr, c[0], c[1], c[2]);
            cairo_arc(cr, a.x, a.y, 22, 0, G_PI * 2);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, .09, .14, .20);
            text_at(cr, a.x, a.y, g_ptr_array_index(plot->labels, i), 16);
        }
}

static struct plot *chart(GtkWidget *box, gboolean graph, const char *title)
{
    struct plot *plot = g_new0(struct plot, 1);
    plot->edges = g_array_new(FALSE, FALSE, sizeof(struct edge));
    plot->labels = g_ptr_array_new_with_free_func(g_free);
    plot->ids = g_ptr_array_new_with_free_func(g_free);
    plot->text = g_strdup(title);
    plot->graph = graph;
    GtkWidget *area = put(box, gtk_drawing_area_new(), NULL);
    gtk_widget_set_size_request(area, graph ? 510 : 225, graph ? 340 : 225);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), draw, plot, free_plot);
    return plot;
}

static void edge(struct plot *plot, guint a, guint b, guint64 bytes)
{
    struct edge e = {a, b, bytes};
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

static void measure(GtkWidget *box, const char *name, guint64 bytes, const char *style)
{
    g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
    GtkWidget *line = row(box, 12);
    stretch(caption(line, g_str_has_prefix(name, "●") ? style : NULL, "%s", name));
    caption(line, style, "%s", size);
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

static void inspect_edge(GtkGestureClick *gesture, gint count, double x, double y, gpointer data)
{
    struct plot *plot = data;
    (void)count;
    GtkWidget *area = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    double w = gtk_widget_get_width(area), h = gtk_widget_get_height(area);
    double best = 14;
    const struct edge *chosen = NULL;
    for (guint i = 0; i < plot->edges->len; i++) {
        const struct edge *e = &g_array_index(plot->edges, struct edge, i);
        if (!e->bytes)
            continue;
        struct point a = position(e->a, plot->ids->len, w, h);
        struct point b = position(e->b, plot->ids->len, w, h);
        double dx = b.x - a.x, dy = b.y - a.y;
        double t = ((x - a.x) * dx + (y - a.y) * dy) / (dx * dx + dy * dy);
        double dist = hypot(a.x + t * dx - x, a.y + t * dy - y);
        if (t > 0 && t < 1 && dist < best) {
            best = dist;
            chosen = e;
        }
    }
    if (chosen)
        filter_matches(plot->desk, g_ptr_array_index(plot->ids, chosen->a),
                       g_ptr_array_index(plot->ids, chosen->b));
}

static void compare_rows(struct desk *d, struct page *p, char **lines)
{
    GtkWidget *box = p->content;
    GtkWidget *graph = card(box, "Shared content    /    Checked sources");
    GtkWidget *plot_row = row(graph, 20);
    struct plot *plot = chart(stretch(plot_row), TRUE, NULL);
    plot->desk = d;
    GtkWidget *area = gtk_widget_get_first_child(plot_row);
    GtkGesture *press = gtk_gesture_click_new();
    g_signal_connect(press, "released", G_CALLBACK(inspect_edge), plot);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(press));
    gtk_widget_set_cursor_from_name(area, "pointer");
    GtkWidget *legend = column(plot_row, 6);
    GtkWidget *matrix = card(box, "Pair matrix    /    Select a cell to inspect shared files");
    GtkWidget *grid = put(matrix, gtk_grid_new(), NULL);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        if (g_hash_table_contains(p->omit, s[uuid]))
            continue;
        char *letter = i < 26 ? g_strdup_printf("%c", 'A' + i) : g_strdup_printf("%u", i + 1);
        g_ptr_array_add(plot->labels, letter);
        g_ptr_array_add(plot->ids, g_strdup(s[uuid]));
        int n = (int)plot->ids->len;
        g_autofree char *title = g_strdup_printf("%s    %s", letter, s[label]);
        link_view(legend, d, files, s[uuid], title, "link");
        gtk_grid_attach(GTK_GRID(grid), caption(NULL, "strong", "%s", letter), n, 0, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), caption(NULL, "strong", "%s", title), 0, n, 1, 1);
        g_autofree char *bytes = size_text(s[distinct]);
        gtk_grid_attach(GTK_GRID(grid), caption(NULL, "mint", "%s", bytes), n, n, 1, 1);
    }
    GtkWidget *counts = row(box, 10);
    GtkWidget *buckets = card(counts, "Copies by source count");
    GtkWidget *paths = card(counts, "Copies by path count");
    GtkWidget *pairs = card(box, "Pair comparison    /    Distinct bytes counted once per pair");
    for (char **item = lines; *item; item++) {
        g_auto(GStrv) entry = fields(*item, 4);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "bucket") || !strcmp(entry[0], "paths")) {
            gboolean by_source = !strcmp(entry[0], "bucket");
            g_autofree char *name = g_strdup_printf("%s %s    /    %s files", entry[1],
                                                    by_source ? "sources" : "paths", entry[2]);
            measure(by_source ? buckets : paths, name, g_ascii_strtoull(entry[3], NULL, 10),
                    "mint");
        } else if (!strcmp(entry[0], "pair") && entry[4]) {
            guint a = source_number(plot, entry[1]), b = source_number(plot, entry[2]);
            if (a >= plot->ids->len || b >= plot->ids->len)
                continue;
            guint64 bytes = g_ascii_strtoull(entry[4], NULL, 10);
            edge(plot, a, b, bytes);
            char **sa = lookup(d, entry[1]), **sb = lookup(d, entry[2]);
            g_autofree char *size = size_text(entry[4]);
            g_autofree char *name = g_strdup_printf("%s    ↔    %s      /      %s files    ·    %s",
                                                    sa[label], sb[label], entry[3], size);
            put(pairs, pair_button(d, name, entry[1], entry[2]), NULL);
            gtk_grid_attach(GTK_GRID(grid), pair_button(d, size, entry[1], entry[2]), a + 1, b + 1,
                            1, 1);
            gtk_grid_attach(GTK_GRID(grid), pair_button(d, size, entry[2], entry[1]), b + 1, a + 1,
                            1, 1);
        }
    }
    caption(graph, "sub",
            "Select an edge to inspect shared files. Line width reflects shared bytes.");
}

static void toggle_chart(GtkWidget *button, gpointer data)
{
    struct plot *plot = data;
    plot->treemap = !plot->treemap;
    gtk_button_set_label(GTK_BUTTON(button), plot->treemap ? "Rings" : "Treemap");
    GtkWidget *area = g_object_get_data(G_OBJECT(button), "area");
    gtk_widget_queue_draw(area);
}

static void usage_rows(struct page *p, char **lines)
{
    GtkWidget *area = card(p->content, "Disk Usage    /    Direct children");
    GtkWidget *line = row(area, 20);
    GtkWidget *canvas = stretch(column(line, 12));
    struct plot *plot = chart(canvas, FALSE, "");
    GtkWidget *drawing = gtk_widget_get_first_child(canvas);
    gtk_widget_set_size_request(drawing, 285, 285);
    GtkWidget *toggle = action(canvas, "Treemap", "border", G_CALLBACK(toggle_chart), plot);
    g_object_set_data(G_OBJECT(toggle), "area", drawing);
    GtkWidget *rows = stretch(column(line, 10));
    for (char **item = lines; *item; item++) {
        g_auto(GStrv) entry = fields(*item, 4);
        if (!entry || strcmp(entry[0], "usage"))
            continue;
        guint64 bytes = g_ascii_strtoull(entry[2], NULL, 10);
        edge(plot, 0, 0, bytes);
        g_autofree char *filename = g_path_get_basename(entry[1]);
        g_ptr_array_add(plot->labels, g_utf8_make_valid(filename, -1));
        g_autofree char *name = g_strdup_printf("%s   ·   %s files", filename, entry[3]);
        measure(rows, name, bytes, "link");
    }
    g_free(plot->text);
    plot->text = g_format_size_full((guint64)plot->total, G_FORMAT_SIZE_IEC_UNITS);
    caption(canvas, "strong", "%s total", plot->text);
}

static void estimate(GtkWidget *button, gpointer data)
{
    GtkWidget *box = data;
    double bytes = *(guint64 *)g_object_get_data(G_OBJECT(button), "bytes");
    double overhead = gtk_spin_button_get_value(g_object_get_data(G_OBJECT(button), "overhead"));
    double margin = gtk_spin_button_get_value(g_object_get_data(G_OBJECT(button), "margin"));
    clear_box(box);
    caption(box, "title", "%.2f GB", (bytes / 1e9 + overhead) / (1 - margin / 100.));
    caption(box, "sub", "Decimal capacity for known content, including overhead and free space.");
}

static void capacity_form(struct page *p, guint64 total)
{
    GtkWidget *box = card(p->content, "Capacity Planner    /    Offline");
    measure(box, "All distinct verified content", total, "mint");
    measure(box, "Current plan", p->desk->planned, "link");
    caption(box, "gold", "Unverified files and unreadable folders may increase this estimate.");
    GtkWidget *line = row(box, 10);
    caption(line, "sub", "Overhead (GB)");
    GtkWidget *overhead = put(line, gtk_spin_button_new_with_range(0, 1e6, 1), NULL);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(overhead), 12);
    caption(line, "sub", "Keep free (%%)");
    GtkWidget *margin = put(line, gtk_spin_button_new_with_range(0, 99, 1), NULL);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(margin), 20);
    GtkWidget *results = column(box, 8);
    for (int i = 0; i < 2; i++) {
        GtkWidget *btn = action(line, i ? "Plan" : "All verified", i ? "border" : "primary",
                                G_CALLBACK(estimate), results);
        guint64 *value = g_new(guint64, 1);
        *value = i ? p->desk->planned : total;
        g_object_set_data_full(G_OBJECT(btn), "bytes", value, g_free);
        g_object_set_data(G_OBJECT(btn), "overhead", overhead);
        g_object_set_data(G_OBJECT(btn), "margin", margin);
        if (!i)
            estimate(btn, results);
    }
}

static void inventory(struct desk *d, GtkWidget *parent, char **lines)
{
    GtkWidget *box = card(parent, "Source inventory");
    GtkWidget *grid = put(box, gtk_grid_new(), NULL);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 16);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 9);
    const char *head[] = {"SOURCE", "FILES", "LOGICAL", "DISTINCT", "SHARED", "PENDING", "CATALOG"};
    for (guint i = 0; i < G_N_ELEMENTS(head); i++) {
        GtkWidget *w = caption(NULL, "small", "%s", head[i]);
        gtk_grid_attach(GTK_GRID(grid), stretch(w), i, 0, 1, 1);
    }
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        g_autofree char *db = size_text(s[catalog_size]);
        g_autofree char *all = size_text(s[logical]);
        g_autofree char *unique = size_text(s[distinct]);
        g_autofree char *shared = NULL;
        for (char **line = lines; *line; line++) {
            if (!g_str_has_prefix(*line, "shared\t"))
                continue;
            g_auto(GStrv) e = fields(*line, 4);
            if (e && !strcmp(e[1], s[uuid])) {
                shared = size_text(e[3]);
                GtkWidget *stats = g_hash_table_lookup(d->stats, s[uuid]);
                g_autofree char *description =
                    g_strdup_printf("Shared    %s    /    %s files", shared, e[2]);
                if (stats)
                    gtk_label_set_text(GTK_LABEL(stats), description);
                break;
            }
        }
        const char *values[] = {s[label],   s[n_files], all, unique, shared ? shared : "—",
                                s[pending], db};
        for (guint j = 0; j < G_N_ELEMENTS(values); j++) {
            GtkWidget *w = j ? caption(NULL, j == 5 ? "gold" : NULL, "%s", values[j])
                             : link_view(NULL, d, files, s[uuid], s[label], "link");
            gtk_grid_attach(GTK_GRID(grid), w, j, i + 1, 1, 1);
        }
    }
    caption(box, "sub",
            "Project totals count shared content once. Catalog size is the index file.");
    GtkWidget *unplanned = row(box, 6);
    caption(unplanned, "small", "ONE SOURCE, OUTSIDE THE PLAN");
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        put(unplanned, pair_button(d, s[label], s[uuid], NULL), NULL);
    }
}

static void overview_rows(struct desk *d, struct page *p, char **lines, const char *error)
{
    clear_box(p->content);
    if (error) {
        caption(p->content, "gold", "%s", error);
        return;
    }
    if (p->type == usage) {
        usage_rows(p, lines);
        return;
    }
    if (p->type == compare) {
        compare_rows(d, p, lines);
        return;
    }
    g_auto(GStrv) total = lines[0] ? fields(lines[0], 3) : NULL;
    if (!total || strcmp(total[0], "total")) {
        caption(p->content, "gold", "No comparison result available");
        return;
    }
    guint64 bytes = g_ascii_strtoull(total[2], NULL, 10), on_one = 0, unverified = 0;
    guint64 outside = bytes;
    for (char **item = lines; *item; item++) {
        g_auto(GStrv) b = fields(*item, 3);
        if (b && !strcmp(b[0], "single-outside"))
            on_one = g_ascii_strtoull(b[2], NULL, 10);
        if (b && !strcmp(b[0], "outside"))
            outside = g_ascii_strtoull(b[2], NULL, 10);
    }
    if (p->type == capacity) {
        capacity_form(p, bytes);
        return;
    }
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        unverified += g_ascii_strtoull(s[pending], NULL, 10);
    }
    GtkWidget *box = p->content;
    GtkWidget *headline = row(box, 10);
    stretch(caption(headline, "title", "%s", d->name));
    link_view(headline, d, output, NULL, "Open virtual output", "primary");
    caption(box, "sub", "All %u sources    /    %s distinct verified files    /    %s",
            d->sources->len, total[1], d->approved ? "Approved" : "Draft");
    GtkWidget *cards = row(box, 14);
    GtkWidget *chart_box = card(cards, "All distinct content");
    GtkWidget *line = row(chart_box, 16);
    g_autofree char *size = size_text(total[2]);
    struct plot *plot = chart(line, FALSE, size);
    edge(plot, 0, 0, bytes - MIN(bytes, outside));
    edge(plot, 0, 0, on_one);
    edge(plot, 0, 0, outside - MIN(outside, on_one));
    GtkWidget *legend = stretch(column(line, 18));
    gtk_widget_set_valign(legend, GTK_ALIGN_CENTER);
    measure(legend, "●    In the plan", bytes - MIN(bytes, outside), "mint");
    measure(legend, "●    One source, outside plan", on_one, "gold");
    measure(legend, "●    Shared, outside plan", outside - MIN(outside, on_one), "link");
    put(legend, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(legend, "sub", "%" G_GUINT64_FORMAT " files need verification", unverified);
    GtkWidget *planning = card(cards, "Capacity Planner");
    caption(planning, "title", "%s", size);
    caption(planning, NULL, "For all verified content");
    caption(planning, "link", "≈ %.2f GB", bytes / 1e9);
    caption(planning, "sub", "Before overhead and free space.");
    link_view(planning, d, capacity, NULL, "Test a drive size", "primary");
    inventory(d, box, lines);
}

static void show_folder(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    struct page *file_view = show(p->desk, files, p->id, main_group);
    if (strcmp(file_view->path, p->path)) {
        replace(&file_view->path, p->path);
        file_view->offset = 0;
        replace(&file_view->selection, NULL);
        render(file_view);
    }
}

static void compare_scope(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkWidget *checks = g_object_get_data(G_OBJECT(button), "checks");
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
        char **s = lookup(d, p->id);
        stretch(caption(p->header, "strong", "%s    /    %s", s[label], p->path));
        action(p->header, "Files", "link", G_CALLBACK(show_folder), p);
        request(d, p, overview_rows, "usage", d->project, p->id, p->path, "60", NULL);
    } else if (p->type == compare) {
        GtkWidget *checks = column(NULL, 3);
        GtkWidget *selector = gtk_menu_button_new();
        gtk_menu_button_set_label(GTK_MENU_BUTTON(selector), "Select sources");
        GtkWidget *popover = gtk_popover_new();
        GtkWidget *form = column(NULL, 6);
        put(form, checks, NULL);
        GtkWidget *apply = action(form, "Apply", "primary", G_CALLBACK(compare_scope), p);
        g_object_set_data(G_OBJECT(apply), "checks", checks);
        gtk_popover_set_child(GTK_POPOVER(popover), form);
        gtk_menu_button_set_popover(GTK_MENU_BUTTON(selector), popover);
        put(p->header, selector, NULL);
        g_autoptr(GPtrArray) args = g_ptr_array_new();
        g_ptr_array_add(args, d->cli);
        g_ptr_array_add(args, "compare");
        g_ptr_array_add(args, d->project);
        for (guint i = 0; i < d->sources->len; i++) {
            char **s = g_ptr_array_index(d->sources, i);
            GtkWidget *check = put(checks, gtk_check_button_new_with_label(s[label]), NULL);
            g_object_set_data_full(G_OBJECT(check), "uuid", g_strdup(s[uuid]), g_free);
            if (!g_hash_table_contains(p->omit, s[uuid])) {
                g_ptr_array_add(args, s[uuid]);
                gtk_check_button_set_active(GTK_CHECK_BUTTON(check), TRUE);
            }
        }
        caption(p->header, "sub", "%u of %u sources", args->len - 3, d->sources->len);
        if (args->len < 4) {
            caption(p->content, "gold", "Select at least one source");
            return;
        }
        g_ptr_array_add(args, NULL);
        submit(d, p, overview_rows, (const char **)args->pdata);
    } else {
        gtk_widget_set_visible(p->header, FALSE);
        if (!d->sources->len) {
            caption(p->content, "title", "%s", d->name);
            caption(p->content, "lead", "Start with a mounted folder or a saved catalog.");
            link_view(p->content, d, add_source, NULL, "＋    Add source", "primary");
            return;
        }
        request(d, p, overview_rows, "compare", d->project, NULL);
    }
    caption(p->content, "sub", "Reading indexed content…");
}
