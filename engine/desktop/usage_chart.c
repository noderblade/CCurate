#include "chart_style.h"
#include "statistics.h"
#include "usage.h"
#include "usage_model.h"
#include <math.h>

/* Widget data belongs to the chart container. The paint and hit-test paths
 * use exactly the same geometry. Each branch retains the original path bytes
 * independently of shortened or escaped labels. */
struct chart;
struct branch {
    struct chart *chart;
    struct branch *parent;
    GtkWidget *button, *expander;
    char **fields; /* Only the external Windows reader passes serialized rows. */
    char *source, *path, *original_id, *original_path;
    gboolean directory;
    char *name, *description;
    GPtrArray *children;
    guint level;
    guint64 size, count, value, distinct, pending, branches;
    guint index;
    /* Radial bounds are (start, end, inner, outer). */
    double a, b, c, d;
    gboolean drawn;
};

struct chart {
    struct page *tab;
    struct branch *root, *hover, *cursor;
    GtkWidget *canvas, *info, *split, *list, *picker, *sort;
    GtkSizeGroup *columns[6];
    double x, y, radius, step;
    guint depth;
    gboolean waiting;
    GtkStringList *stream;
    char *continuation;
    struct cc_chart_style style;
};

static void free_branch(gpointer data)
{
    struct branch *v = data;
    g_ptr_array_unref(v->children);
    g_strfreev(v->fields);
    g_free(v->source);
    g_free(v->path);
    g_free(v->original_id);
    g_free(v->original_path);
    g_free(v->description);
    g_free(v->name);
    g_free(v);
}

static void free_chart(gpointer data)
{
    struct chart *view = data;
    for (guint i = 0; i < G_N_ELEMENTS(view->columns); ++i) {
        g_clear_object(&view->columns[i]);
    }
    g_free(view->continuation);
    free_branch(view->root);
    g_free(view);
}

static guint64 number(const char *text)
{
    return g_ascii_strtoull(text, NULL, 10);
}

static char *display_name(const char *name)
{
    if (!g_utf8_validate(name, -1, NULL) || strpbrk(name, "\n\r\t")) {
        return g_uri_escape_string(name, "/", FALSE);
    }
    return g_strdup(name);
}

static struct branch *append(struct chart *view, struct branch *parent, char **fields,
                             const struct cc_usage_entry *entry)
{
    struct branch *v = g_new0(struct branch, 1);
    v->chart = view;
    v->parent = parent;
    v->fields = fields;
    v->children = g_ptr_array_new_with_free_func(free_branch);
    if (entry) {
        v->size = entry->bytes;
        v->count = entry->files;
        v->distinct = entry->distinct;
        v->pending = entry->unverified;
        v->branches = entry->children;
    } else {
        v->size = number(fields[parent ? 5 : 1]);
        v->count = number(fields[parent ? 6 : 2]);
        v->distinct = number(fields[parent ? 7 : 3]);
        v->pending = number(fields[parent ? 8 : 5]);
        v->branches = number(fields[parent ? 9 : 10]);
    }
    v->value = view->tab->usage_measure == 1 ? v->count : v->size;
    if (parent) {
        v->level = parent->level + 1;
        view->depth = MAX(view->depth, v->level);
        v->index = parent->children->len;
        g_ptr_array_add(parent->children, v);
        v->source = g_strdup(entry ? entry->id : fields[3]);
        v->path = entry ? g_strconcat(entry->prefix, entry->path, NULL) : g_strdup(fields[4]);
        v->directory = entry ? entry->directory : !strcmp(fields[2], "dir");
        v->original_id = g_strdup(entry ? entry->original_id : fields[10]);
        v->original_path = g_strdup(entry ? entry->original_path : fields[11]);
        char **s = lookup(view->tab->desk, v->source);
        const char *path = v->path;
        const char *end = strrchr(path, '/');
        v->name = display_name(end ? end + 1 : !*path && s ? s[label] : path);
    } else {
        v->name = g_strdup("Scope");
    }
    v->description = g_strdup_printf(
        "%s    ·    %" G_GUINT64_FORMAT " files    ·    %" G_GUINT64_FORMAT
        " logical bytes    ·    %" G_GUINT64_FORMAT " distinct    ·    %" G_GUINT64_FORMAT
        " repeated    ·    %" G_GUINT64_FORMAT " unverified",
        v->name, v->count, v->size, v->distinct, v->size - v->distinct - v->pending, v->pending);
    if (parent) {
        g_autofree char *text = v->description;
        if (parent->value) {
            v->description = g_strdup_printf("%s    ·    %.2f%% of parent %s", text,
                                             100. * v->value / parent->value,
                                             view->tab->usage_measure == 1 ? "files" : "bytes");
        } else {
            v->description = g_strconcat(text, "    ·    No measured parent total", NULL);
        }
    }
    return v;
}

static GdkRGBA branch_color(const struct cc_chart_style *style, const struct branch *item)
{
    if (item->parent && item->index >= item->parent->children->len)
        return style->color[role_edge];
    if (!item->parent || !item->parent->level)
        return cc_chart_series(style, item->index);
    GdkRGBA parent = branch_color(style, item->parent);
    return cc_chart_mix(parent, style->color[item->index & 1 ? role_fg : role_tab], .2);
}

static void shade(cairo_t *cr, struct branch *item)
{
    const struct cc_chart_style *style = &item->chart->style;
    GdkRGBA color = branch_color(style, item);
    if (item->chart->hover == item)
        color = cc_chart_mix(color, style->color[role_fg], .35);
    gdk_cairo_set_source_rgba(cr, &color);
}

static void paint_key(GtkDrawingArea *widget, cairo_t *cr, int width, int height, gpointer data)
{
    (void)widget;
    struct branch *v = data;
    struct cc_chart_style style;
    cc_chart_theme(&style, v->chart->tab->desk);
    GdkRGBA color = branch_color(&style, v);
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_rectangle(cr, 0, (height - width) / 2., width, width);
    cairo_fill(cr);
}

static void paint_arc(struct chart *view, cairo_t *cr, double start, double end, double inner,
                      double outer)
{
    cairo_new_path(cr);
    cairo_arc(cr, view->x, view->y, outer, start, end);
    cairo_arc_negative(cr, view->x, view->y, inner, end, start);
    cairo_close_path(cr);
    cairo_fill(cr);
}

static void clear_geometry(struct branch *v)
{
    v->drawn = FALSE;
    for (guint i = 0; i < v->children->len; i++) {
        clear_geometry(g_ptr_array_index(v->children, i));
    }
}

static void sector(struct chart *view, cairo_t *cr, struct branch *v)
{
    double band = view->step;
    v->c = view->radius - band * (view->depth - v->level + 1);
    v->d = v->c + band;
    shade(cr, v);
    paint_arc(view, cr, v->a, v->b, v->c, v->d);
}

static void block(struct chart *view, cairo_t *cr, struct branch *v)
{
    shade(cr, v);
    cairo_rectangle(cr, v->a, v->b, v->c, v->d);
    cairo_fill(cr);
    double z = view->style.zoom;
    if (v->c > 65 * z && v->d > 25 * z) {
        /* Repeated nesting changes the fill, so keep a stable label surface. */
        const GdkRGBA *c = view->style.color;
        double y = v->b + (v->children->len ? 12 * z : v->d / 2);
        double width = v->c - 10 * z;
        if (v->level > 1) {
            gdk_cairo_set_source_rgba(cr, &c[role_tab]);
            cairo_rectangle(cr, v->a + 4 * z, y - 9 * z, width + 2 * z, 18 * z);
            cairo_fill(cr);
            gdk_cairo_set_source_rgba(cr, &c[role_fg]);
        } else {
            gdk_cairo_set_source_rgba(cr, &c[role_tab]);
        }
        cc_chart_label(view->canvas, cr, v->name, v->a + v->c / 2, y, width, 12 * z);
    }
}

/* Areas encode only additive metrics. Distinct content may appear under
 * multiple siblings, so distinct and repeat weights are reserved for sorting.
 * Gray is the exact remainder outside the fixed set of labeled segments. */
static void draw_children(struct chart *view, cairo_t *cr, struct branch *parent)
{
    if (!parent->value || !parent->children->len) {
        return;
    }
    gboolean map = view->tab->usage_treemap;
    double inset = map && parent->level ? 3 : 0;
    double z = view->style.zoom;
    double top = inset && parent->c > 65 * z && parent->d > 25 * z ? 23 * z : inset;
    double x = parent->a + inset, y = parent->b + top;
    double w = parent->c - 2 * inset, h = parent->d - inset - top;
    if (map && (w < 1 || h < 1)) {
        return;
    }
    gdk_cairo_set_source_rgba(cr, &view->style.color[role_edge]);
    if (map) {
        cairo_rectangle(cr, x, y, w, h);
        cairo_fill(cr);
    } else {
        double outer = view->radius - view->step * (view->depth - parent->level - 1);
        paint_arc(view, cr, parent->a, parent->b, outer - view->step, outer);
    }
    guint64 sum = 0;
    for (guint i = 0; i < parent->children->len; i++) {
        struct branch *v = g_ptr_array_index(parent->children, i);
        if (!v->value) {
            continue;
        }
        double first = (double)sum / parent->value;
        sum += v->value;
        double last = (double)sum / parent->value;
        v->drawn = TRUE;
        if (map) {
            if (w >= h) {
                v->a = x + first * w;
                v->b = y;
                v->c = (last - first) * w;
                v->d = h;
            } else {
                v->a = x;
                v->b = y + first * h;
                v->c = w;
                v->d = (last - first) * h;
            }
            block(view, cr, v);
        } else {
            v->a = parent->a + first * (parent->b - parent->a);
            v->b = parent->a + last * (parent->b - parent->a);
            sector(view, cr, v);
        }
        draw_children(view, cr, v);
    }
}

static void draw(GtkDrawingArea *canvas, cairo_t *cr, int width, int height, gpointer data)
{
    struct chart *view = data;
    struct branch *base = view->root;
    cc_chart_theme(&view->style, view->tab->desk);
    view->x = width * .5;
    view->y = height * .5;
    view->radius = MAX(1., MIN(width, height) * .475);
    view->step = view->radius * .69 / MAX(1u, view->depth);
    clear_geometry(base);
    if (view->tab->usage_treemap) {
        base->a = base->b = 4;
        base->c = width - 8;
        base->d = height - 8;
    } else {
        base->a = -G_PI_2;
        base->b = base->a + 2 * G_PI;
        gdk_cairo_set_source_rgba(cr, &view->style.color[role_tab]);
        cairo_arc(cr, view->x, view->y, view->radius * .31, 0, 2 * G_PI);
        cairo_fill(cr);
    }
    draw_children(view, cr, base);
    if (!base->value || !view->tab->usage_treemap) {
        g_autofree char *value = view->tab->usage_measure == 1
                                     ? g_strdup_printf("%" G_GUINT64_FORMAT " files", base->count)
                                     : g_format_size_full(base->size, G_FORMAT_SIZE_IEC_UNITS);
        gdk_cairo_set_source_rgba(cr, &view->style.color[role_fg]);
        cc_chart_label(GTK_WIDGET(canvas), cr, value, view->x, view->y, view->radius * .58,
                       12 * view->style.zoom);
    }
}

static struct branch *find_hit(struct chart *view, struct branch *parent, double x, double y)
{
    for (guint i = 0; i < parent->children->len; i++) {
        struct branch *v = g_ptr_array_index(parent->children, i);
        if (!v->drawn) {
            continue;
        }
        if (view->tab->usage_treemap) {
            if (x < v->a || x > v->a + v->c || y < v->b || y > v->b + v->d) {
                continue;
            }
        } else if (x < v->a || x > v->b || y < v->c) {
            continue;
        }
        struct branch *child = find_hit(view, v, x, y);
        if (child) {
            return child;
        }
        if (view->tab->usage_treemap || y <= v->d) {
            return v;
        }
    }
    return NULL;
}

static struct branch *hit(struct chart *view, double x, double y)
{
    if (!view->tab->usage_treemap) {
        double dx = x - view->x, dy = y - view->y;
        x = atan2(dy, dx);
        if (x < -G_PI_2) {
            x += 2 * G_PI;
        }
        y = hypot(dx, dy);
    }
    return find_hit(view, view->root, x, y);
}

static void highlight(struct chart *view, struct branch *item)
{
    if (view->hover == item) {
        return;
    }
    view->hover = item;
    const char *text = (item ? item : view->root)->description;
    gtk_label_set_text(GTK_LABEL(view->info), text);
    gtk_widget_set_tooltip_text(view->info, text);
    gtk_widget_queue_draw(view->canvas);
}

static void point(GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
    (void)controller;
    highlight(data, hit(data, x, y));
}

static void leave(GtkEventControllerMotion *controller, gpointer data)
{
    (void)controller;
    struct chart *view = data;
    highlight(view, view->cursor);
}

static void enter_row(GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
    struct branch *v = data;
    (void)controller;
    (void)x;
    (void)y;
    highlight(v->chart, v);
}

static void watch(GtkWidget *widget, struct chart *view, struct branch *v)
{
    GtkEventController *motion = gtk_event_controller_motion_new();
    if (v) {
        g_signal_connect(motion, "enter", G_CALLBACK(enter_row), v);
    } else {
        g_signal_connect(motion, "motion", G_CALLBACK(point), view);
    }
    g_signal_connect(motion, "leave", G_CALLBACK(leave), view);
    gtk_widget_add_controller(widget, motion);
}

static struct cc_usage_actions *tree_actions(struct page *p)
{
    return g_object_get_data(G_OBJECT(p->box), "usage-actions");
}

static gboolean parent_folder(struct page *p)
{
    struct cc_usage_actions *actions = tree_actions(p);
    if (!actions)
        return cc_usage_key(p, GDK_KEY_BackSpace, 0);
    actions->up(actions->owner);
    return TRUE;
}

static void open_branch(GtkWidget *button, gpointer data)
{
    (void)button;
    struct branch *v = data;
    struct page *p = v->chart->tab;
    struct cc_usage_actions *actions = tree_actions(p);
    if (actions) {
        actions->open(actions->owner, v->fields);
    } else if (v->directory) {
        cc_usage_navigate(p, v->source, v->path);
    } else if (*v->original_id) {
        replace(&p->selection, v->path);
        cc_usage_open(p, v->original_id, v->original_path);
    } else {
        replace(&p->selection, v->path);
        cc_usage_open(p, v->source, v->path);
    }
}

static void press(GtkGestureClick *gesture, int count, double x, double y, gpointer data)
{
    (void)gesture;
    struct chart *view = data;
    if (count == 1 && !view->tab->usage_treemap &&
        hypot(x - view->x, y - view->y) < view->radius * .31) {
        parent_folder(view->tab);
        return;
    }
    struct branch *v = hit(view, x, y);
    if (count == 1 && v) {
        open_branch(NULL, v);
    }
}

static void toggle(GtkWidget *button, gpointer data)
{
    struct chart *view = data;
    view->tab->usage_treemap = !view->tab->usage_treemap;
    gtk_button_set_label(GTK_BUTTON(button), view->tab->usage_treemap ? "Rings" : "Treemap");
    clear_geometry(view->root);
    gtk_widget_queue_draw(view->canvas);
}

enum metric { FILES, LOGICAL, SHARE, DISTINCT, REPEATED, UNVERIFIED, METRICS };
static const char *const titles[] = {"Files",    "Logical",  "Share",
                                     "Distinct", "Repeated", "Unverified"};

static void metrics(struct chart *view, GtkWidget *line, struct branch *v, struct branch *parent)
{
    char *text[METRICS] = {0};
    if (v) {
        text[FILES] = g_strdup_printf("%" G_GUINT64_FORMAT, v->count);
        text[LOGICAL] = g_format_size_full(v->size, G_FORMAT_SIZE_IEC_UNITS);
        text[SHARE] =
            g_strdup_printf("%.1f%%", parent->value ? 100. * v->value / parent->value : 0);
        text[DISTINCT] = g_format_size_full(v->distinct, G_FORMAT_SIZE_IEC_UNITS);
        text[REPEATED] =
            g_format_size_full(v->size - v->distinct - v->pending, G_FORMAT_SIZE_IEC_UNITS);
        text[UNVERIFIED] = g_format_size_full(v->pending, G_FORMAT_SIZE_IEC_UNITS);
    }
    for (guint i = 0; i < METRICS; ++i) {
        GtkWidget *cell = caption(line, v ? "mono" : "small", "%s", v ? text[i] : titles[i]);
        g_free(text[i]);
        gtk_label_set_xalign(GTK_LABEL(cell), 1);
        gtk_label_set_ellipsize(GTK_LABEL(cell), PANGO_ELLIPSIZE_NONE);
        gtk_size_group_add_widget(view->columns[i], cell);
        gtk_widget_set_visible(cell, (view->tab->usage_columns & (1u << i)) != 0);
    }
}

static void visible_changed(GtkCheckButton *item, gpointer data)
{
    struct chart *view = data;
    guint index = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(item), "index"));
    gboolean visible = gtk_check_button_get_active(item);
    if (visible) {
        view->tab->usage_columns |= 1u << index;
    } else {
        view->tab->usage_columns &= ~(1u << index);
    }
    for (GSList *l = gtk_size_group_get_widgets(view->columns[index]); l; l = l->next) {
        gtk_widget_set_visible(l->data, visible);
    }
}

static void fit_names(GtkWidget *widget)
{
    if (g_object_get_data(G_OBJECT(widget), "branch-name")) {
        GtkWidget *name = gtk_button_get_child(GTK_BUTTON(widget));
        if (GTK_IS_LABEL(name)) {
            gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_NONE);
        }
    }
    for (GtkWidget *w = gtk_widget_get_first_child(widget); w; w = gtk_widget_get_next_sibling(w)) {
        if (gtk_widget_get_visible(w)) {
            fit_names(w);
        }
    }
}

static void position_split(struct chart *view, gboolean cycle)
{
    struct page *p = view->tab;
    if (cycle) {
        p->usage_layout = (p->usage_layout + 1) % 4;
    }
    int w = gtk_widget_get_width(view->split);
    int h = gtk_widget_get_height(view->split);
    gboolean stack =
        p->usage_layout == 3 || (!p->usage_layout && (w < 700 || p->desk->scale >= 200));
    gtk_orientable_set_orientation(GTK_ORIENTABLE(view->split),
                                   stack ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
    double ratio = p->usage_layout == 1 ? .33 : p->usage_layout == 2 ? .66 : .45;
    gtk_paned_set_position(GTK_PANED(view->split), (int)((stack ? h : w) * ratio));
}

static gboolean mapped(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    (void)widget;
    struct chart *view = data;
    (void)clock;
    if (gtk_widget_get_width(view->split) <= 0) {
        return G_SOURCE_CONTINUE;
    }
    position_split(view, FALSE);
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(view->list));
    gtk_adjustment_set_value(adj, view->tab->offset);
    return G_SOURCE_REMOVE;
}

static struct chart *active_chart(struct page *p)
{
    for (GtkWidget *w = gtk_widget_get_first_child(p->content); w;
         w = gtk_widget_get_next_sibling(w)) {
        struct chart *view = g_object_get_data(G_OBJECT(w), "chart");
        if (view) {
            return view;
        }
    }
    return NULL;
}

static void branch_focus(GtkEventControllerFocus *controller, gpointer data)
{
    (void)controller;
    struct branch *v = data;
    v->chart->cursor = v;
    highlight(v->chart, v);
}

static void track_branch(GtkWidget *widget, struct branch *v)
{
    g_object_set_data(G_OBJECT(widget), "usage-row", v);
    GtkEventController *observer = gtk_event_controller_focus_new();
    g_signal_connect(observer, "enter", G_CALLBACK(branch_focus), v);
    gtk_widget_add_controller(widget, observer);
}

static gboolean expanded(struct branch *v)
{
    return v->expander && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(v->expander));
}

static struct branch *visible_cursor(struct chart *view)
{
    struct branch *v = view->cursor;
    if (!v && view->root->children->len)
        v = g_ptr_array_index(view->root->children, 0);
    if (v) {
        for (struct branch *parent = v->parent; parent->level; parent = parent->parent)
            if (!expanded(parent))
                v = parent;
    }
    return v;
}

gboolean cc_usage_tree_key(struct page *p, guint key, GdkModifierType state)
{
    struct chart *view = active_chart(p);
    if (!view || (state & (GDK_ALT_MASK | GDK_SHIFT_MASK)))
        return FALSE;
    GtkRoot *window_root = gtk_widget_get_root(view->list);
    GtkWidget *focus = window_root ? gtk_root_get_focus(window_root) : NULL;
    struct branch *v = focus ? g_object_get_data(G_OBJECT(focus), "usage-row") : NULL;
    if (v && v->chart != view)
        v = NULL;
    gboolean details = focus == view->info;
    gboolean ctrl = (state & GDK_CONTROL_MASK) != 0;
    if ((ctrl && gdk_keyval_to_lower(key) == GDK_KEY_d) ||
        (!ctrl && key == GDK_KEY_Tab && v)) {
        view->cursor = v ? v : visible_cursor(view);
        highlight(view, view->cursor);
        return gtk_widget_grab_focus(view->info);
    }
    if (!ctrl && key == GDK_KEY_Tab && details) {
        v = visible_cursor(view);
        return v && v->button && gtk_widget_grab_focus(v->button);
    }
    if (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) {
        if (details && view->cursor)
            v = visible_cursor(view);
        if (!v)
            return FALSE;
        if (ctrl && !tree_actions(p))
            cc_usage_reveal_at(p, v->source, v->path);
        else
            open_branch(NULL, v);
        return TRUE;
    }
    if (ctrl || !v)
        return FALSE;
    if (key == GDK_KEY_Right || key == GDK_KEY_space) {
        if (v->expander) {
            if (key == GDK_KEY_Right && expanded(v)) {
                struct branch *child = g_ptr_array_index(v->children, 0);
                return gtk_widget_grab_focus(child->button);
            }
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(v->expander), !expanded(v));
            return TRUE;
        }
        if (key == GDK_KEY_Right && v->directory) {
            open_branch(NULL, v);
            return TRUE;
        }
    } else if (key == GDK_KEY_Left) {
        if (expanded(v))
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(v->expander), FALSE);
        else if (v->parent->level)
            return gtk_widget_grab_focus(v->parent->button);
        else
            return parent_folder(p);
        return TRUE;
    }
    return FALSE;
}

double cc_usage_scroll(struct page *p)
{
    struct chart *view = active_chart(p);
    if (!view) {
        return 0;
    }
    return gtk_adjustment_get_value(
        gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(view->list)));
}

void cc_usage_chart_action(struct page *p, guint key)
{
    struct chart *view = active_chart(p);
    if (!view) {
        message(p->desk, "Wait for the chart to finish.");
    } else if (key == GDK_KEY_s || key == GDK_KEY_c) {
        gtk_menu_button_popup(GTK_MENU_BUTTON(key == GDK_KEY_s ? view->sort : view->picker));
    } else if (key == GDK_KEY_l) {
        position_split(view, TRUE);
    } else if (key == GDK_KEY_w) {
        fit_names(view->list);
        message(p->desk, "Fitted the visible names and metrics.");
    }
}

static void menu_action(GtkWidget *button, gpointer data)
{
    guint key = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "key"));
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    if (tree_actions(data))
        cc_usage_chart_action(data, key);
    else
        cc_usage_key(data, key, key == GDK_KEY_F3 ? 0 : GDK_CONTROL_MASK | GDK_ALT_MASK);
}

static void menu_item(GtkWidget *box, const char *title, struct page *p, guint key)
{
    GtkWidget *item = action(box, title, "link", G_CALLBACK(menu_action), p);
    const char *binding = key == GDK_KEY_F3 ? "F3" : key == GDK_KEY_w ? "Ctrl+Alt+W" : "Ctrl+Alt+L";
    cc_shortcut_hint(p->desk, item, title, binding, CC_HINT_SUFFIX);
    g_object_set_data(G_OBJECT(item), "key", GUINT_TO_POINTER(key));
}

static void columns(struct chart *view, GtkWidget *box)
{
    struct page *p = view->tab;
    view->picker = put(box, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(view->picker), "Columns");
    GtkWidget *menu = gtk_popover_new();
    GtkWidget *body = column(NULL, 4);
    cc_menu_content(menu, body);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(view->picker), menu);
    if (!p->usage_columns) {
        p->usage_columns = 64 | 7;
    }
    for (guint i = 0; i < METRICS; ++i) {
        view->columns[i] = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
        GtkWidget *toggle = put(body, gtk_check_button_new_with_label(titles[i]), NULL);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(toggle), (p->usage_columns & (1u << i)) != 0);
        g_object_set_data(G_OBJECT(toggle), "index", GUINT_TO_POINTER(i));
        g_signal_connect(toggle, "toggled", G_CALLBACK(visible_changed), view);
    }
    menu_item(body, "Fit visible rows", p, GDK_KEY_w);
    menu_item(body, "Cycle split", p, GDK_KEY_l);
    if (!tree_actions(p))
        menu_item(body, "Reveal in Files or output", p, GDK_KEY_F3);
}

static void populate(struct branch *parent, GtkWidget *box);

static GHashTable *expanded_branches(struct page *p)
{
    GHashTable *set = g_object_get_data(G_OBJECT(p->box), "expanded");
    if (!set) {
        set = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        g_object_set_data_full(G_OBJECT(p->box), "expanded", set,
                               (GDestroyNotify)g_hash_table_unref);
    }
    return set;
}

static void expand(GtkToggleButton *button, gpointer data)
{
    struct branch *v = data;
    GtkWidget *detail = g_object_get_data(G_OBJECT(button), "children");
    gboolean active = gtk_toggle_button_get_active(button);
    GHashTable *set = expanded_branches(v->chart->tab);
    const char *path = g_object_get_data(G_OBJECT(button), "branch-path");
    if (active) {
        if (g_hash_table_size(set) < 4096) {
            g_hash_table_add(set, g_strdup(path));
        }
    } else {
        g_hash_table_remove(set, path);
    }
    if (active && !gtk_widget_get_first_child(detail)) {
        populate(v, detail);
    }
    gtk_widget_set_visible(detail, active);
    gtk_button_set_label(GTK_BUTTON(button), active ? "−" : "+");
}

static void branch_line(struct branch *v, GtkWidget *box)
{
    struct branch *parent = v->parent;
    GtkWidget *line = row(box, 6);
    watch(line, parent->chart, v);
    if (v->children->len) {
        GtkWidget *expander = put(line, gtk_toggle_button_new_with_label("+"), "link");
        v->expander = expander;
        track_branch(expander, v);
        gtk_widget_set_tooltip_text(expander, "Expand or collapse this branch");
        GtkWidget *detail = column(box, 4);
        gtk_widget_set_margin_start(detail, 14);
        gtk_widget_set_visible(detail, FALSE);
        g_object_set_data(G_OBJECT(expander), "children", detail);
        char *path = g_strconcat(v->source, ":", v->path, NULL);
        g_object_set_data_full(G_OBJECT(expander), "branch-path", path, g_free);
        g_signal_connect(expander, "toggled", G_CALLBACK(expand), v);
        if (g_hash_table_contains(expanded_branches(v->chart->tab), path)) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(expander), TRUE);
        }
    }
    GtkWidget *swatch = put(line, gtk_drawing_area_new(), NULL);
    gtk_widget_add_css_class(swatch, "usage-key");
    gtk_widget_set_size_request(swatch, 10, 12);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(swatch), paint_key, v, NULL);
    g_autofree char *name =
        v->directory ? g_strconcat(v->name, "/", NULL) : g_strdup(v->name);
    GtkWidget *button = stretch(action(line, name, "link", G_CALLBACK(open_branch), v));
    v->button = button;
    track_branch(button, v);
    gtk_widget_set_tooltip_text(button, v->description);
    g_object_set_data(G_OBJECT(button), "branch-name", v);
    if (!g_strcmp0(v->path, v->chart->tab->selection) && *v->path) {
        gtk_widget_add_css_class(line, "selected");
    }
    metrics(v->chart, line, v, parent);
}

static void populate(struct branch *parent, GtkWidget *box)
{
    for (guint i = 0; i < parent->children->len; i++)
        branch_line(g_ptr_array_index(parent->children, i), box);
    if (parent->level && parent->branches > parent->children->len)
        caption(box, "sub", "Open this folder to browse all %" G_GUINT64_FORMAT " entries",
                parent->branches);
}

/* The native reader communicates with a separate process. Continue from its
 * last sort key and append siblings to the same list. Never replace the chart
 * or reuse a result with a different measurement or start position. */
static void read_more(GtkWidget *marker, gpointer data)
{
    (void)marker;
    struct chart *view = data;
    struct cc_usage_actions *actions = tree_actions(view->tab);
    if (actions && !view->waiting && view->continuation && *view->continuation) {
        view->waiting = TRUE;
        actions->page(actions->owner, view->continuation);
    }
}

static gboolean append_stream(struct chart *view, char **lines)
{
    g_auto(GStrv) totals = lines && lines[0] ? fields(lines[0], 13) : NULL;
    guint pos = g_list_model_get_n_items(G_LIST_MODEL(view->stream));
    if (!totals || number(totals[11]) != pos)
        return FALSE;
    for (guint i = 0; i <= 10; ++i)
        if (strcmp(totals[i], view->root->fields[i]))
            return FALSE;
    g_autoptr(GPtrArray) rows = g_ptr_array_new();
    for (char **s = lines + 1; *s && **s; ++s) {
        if (g_str_has_prefix(*s, "node\t1\t"))
            g_ptr_array_add(rows, *s);
    }
    if (!rows->len || pos + (guint64)rows->len > view->root->branches ||
        (!!*totals[12] != (pos + (guint64)rows->len < view->root->branches)))
        return FALSE;
    replace(&view->continuation, totals[12]);
    g_ptr_array_add(rows, NULL);
    view->waiting = FALSE;
    gtk_string_list_splice(view->stream, pos, 0, (const char **)rows->pdata);
    return TRUE;
}

gboolean cc_usage_extend(struct page *p, char **lines)
{
    struct chart *view = active_chart(p);
    return view && view->stream && view->waiting && append_stream(view, lines);
}

/* Only the ranked hierarchy belongs to the canvas. Other siblings live
 * exactly as long as their recycled GTK rows and share the same root. */
static void bind_branch(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    struct chart *view = data;
    guint position = gtk_list_item_get_position(item);
    GtkWidget *box = column(NULL, 3);
    gtk_list_item_set_child(item, box);
    struct branch *v;
    if (position < view->root->children->len) {
        v = g_ptr_array_index(view->root->children, position);
    } else {
        const struct cc_usage_entry *entry = cc_usage_item(item);
        GtkStringObject *wire = view->stream ? gtk_list_item_get_item(item) : NULL;
        g_auto(GStrv) r = wire ? fields(gtk_string_object_get_string(wire), 12) : NULL;
        if (!entry && (!r || strcmp(r[0], "node") || strcmp(r[1], "1"))) {
            caption(box, "gold", "Cannot read this entry. Refresh Disk Usage.");
            return;
        }
        v = append(view, view->root, g_steal_pointer(&r), entry);
        g_ptr_array_steal_index(view->root->children, v->index);
        v->index = position;
    }
    g_object_set_data(G_OBJECT(item), "usage-branch", v);
    branch_line(v, box);
    if (view->stream && position + 1 == g_list_model_get_n_items(G_LIST_MODEL(view->stream)) &&
        view->continuation && *view->continuation)
        cc_watch_tail(box, read_more, view);
}

static void reset_branch(struct chart *view, struct branch *v)
{
    if (view->hover == v) {
        if (gtk_widget_get_root(view->list))
            highlight(view, NULL);
        else
            view->hover = NULL;
    }
    if (view->cursor == v)
        view->cursor = NULL;
    v->button = v->expander = NULL;
    for (guint i = 0; i < v->children->len; i++)
        reset_branch(view, g_ptr_array_index(v->children, i));
}

static void unbind_branch(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    struct chart *view = data;
    struct branch *v = g_object_steal_data(G_OBJECT(item), "usage-branch");
    gtk_list_item_set_child(item, NULL);
    if (!v)
        return;
    reset_branch(view, v);
    if (v->index >= view->root->children->len)
        free_branch(v);
}

static GtkWidget *branch_list(struct chart *view, struct cc_usage_index *index, char **lines)
{
    GListModel *rows;
    if (index) {
        rows = cc_usage_model(index);
    } else {
        view->stream = gtk_string_list_new(NULL);
        rows = G_LIST_MODEL(view->stream);
        append_stream(view, lines);
    }
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "bind", G_CALLBACK(bind_branch), view);
    g_signal_connect(factory, "unbind", G_CALLBACK(unbind_branch), view);
    GtkWidget *list = gtk_list_view_new(GTK_SELECTION_MODEL(gtk_no_selection_new(rows)), factory);
    gtk_widget_add_css_class(list, "path-list");
    cc_control_name(list, "All entries in this location");
    return list;
}

static void order_click(GtkWidget *button, gpointer data)
{
    struct cc_usage_actions *actions = tree_actions(data);
    guint order = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "order"));
    if (actions)
        actions->order(actions->owner, order);
    else
        cc_usage_order(data, order);
}

static void controls(struct chart *view, GtkWidget *nav)
{
    struct page *p = view->tab;
    GtkWidget *button =
        action(nav, p->usage_treemap ? "Rings" : "Treemap", "border", G_CALLBACK(toggle), view);
    g_object_set_data(G_OBJECT(p->header), "chart-toggle", button);
    GtkWidget *picker = put(nav, gtk_menu_button_new(), NULL);
    view->sort = picker;
    static const char *const labels[] = {"Logical bytes",  "File count",     "Name",
                                         "Distinct bytes", "Repeated bytes", "Unverified bytes"};
    guint order = p->sort_key & ORDER_MASK;
    g_autofree char *title =
        g_strdup_printf("Sort    /    %s %s", labels[order],
                        ((order == 2) != ((p->sort_key & REVERSE_ORDER) != 0)) ? "↑" : "↓");
    gtk_menu_button_set_label(GTK_MENU_BUTTON(picker), title);
    GtkWidget *choices = column(NULL, 4);
    GtkWidget *menu = gtk_popover_new();
    cc_menu_content(menu, choices);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(picker), menu);
    GtkWidget *reverse = action(choices, "Reverse", "border", G_CALLBACK(order_click), p);
    cc_shortcut_hint(p->desk, reverse, "Reverse", "Ctrl+Shift+S", CC_HINT_SUFFIX);
    g_object_set_data(G_OBJECT(reverse), "order",
                      GUINT_TO_POINTER(order | ((p->sort_key ^ REVERSE_ORDER) & REVERSE_ORDER)));
    columns(view, nav);
    for (guint i = 0; i < G_N_ELEMENTS(labels); i++) {
        GtkWidget *item = action(choices, labels[i], "link", G_CALLBACK(order_click), p);
        g_object_set_data(G_OBJECT(item), "order", GUINT_TO_POINTER(i));
    }
}

static void summary(struct chart *view, const struct cc_usage_page *page)
{
    struct page *p = view->tab;
    char **r = view->root->fields;
    GtkWidget *box = column(p->content, 6);
    gtk_widget_add_css_class(box, "card");
    GtkWidget *nav = row(box, 6);
    if (page) {
        struct branch *root_branch = view->root;
        g_autofree char *volume = g_format_size_full(root_branch->size, G_FORMAT_SIZE_IEC_UNITS);
        stretch(caption(nav, "title", "%s    /    %" G_GUINT64_FORMAT " files", volume,
                        root_branch->count));
        controls(view, nav);
        caption(box, "mono", "%" G_GUINT64_FORMAT " logical bytes    =    %" G_GUINT64_FORMAT
                " distinct    +    %" G_GUINT64_FORMAT " repeated    +    %" G_GUINT64_FORMAT
                " unverified", root_branch->size, root_branch->distinct,
                root_branch->size - root_branch->distinct - root_branch->pending, root_branch->pending);
        caption(box, "sub", "%" G_GUINT64_FORMAT " groups    ·    %" G_GUINT64_FORMAT
                " empty files    ·    %" G_GUINT64_FORMAT " unverified files    ·    %"
                G_GUINT64_FORMAT " bytes in plan    ·    %" G_GUINT64_FORMAT " additional verified bytes",
                (guint64)page->groups, (guint64)page->empty, (guint64)page->pending,
                (guint64)page->covered, root_branch->distinct - (guint64)page->covered);
        return;
    }
    g_autofree char *volume = size_text(r[1]);
    stretch(caption(nav, "title", "%s    /    %s files", volume, r[2]));
    controls(view, nav);
    caption(box, "mono",
            "%s logical bytes    =    %s distinct    +    %s repeated    +    %s unverified", r[1],
            r[3], r[4], r[5]);
    struct cc_usage_actions *actions = tree_actions(p);
    if (actions && !actions->plan) {
        caption(box, "sub", "%s groups    ·    %s empty files    ·    %s unverified files",
                r[9], r[7], r[6]);
        return;
    }
    caption(box, "sub",
            "%s groups    ·    %s empty files    ·    %s unverified files    ·    %s bytes in plan "
            "   ·    %" G_GUINT64_FORMAT " additional verified bytes",
            r[9], r[7], r[6], r[8], number(r[3]) - number(r[8]));
}

void cc_usage_render_tree(struct page *p, char **lines)
{
    struct cc_usage_index *index = g_object_steal_data(G_OBJECT(p->content), "usage-index");
    const struct cc_usage_page *page = cc_usage_page(index);
    g_auto(GStrv) totals = tree_actions(p) && lines && *lines ? fields(lines[0], 13) : NULL;
    if (page ? page->kind != CC_USAGE_TREE || page->total.children != cc_usage_index_count(index)
             : !totals || strcmp(totals[0], "balance")) {
        cc_usage_index_free(index);
        caption(p->content, "gold", "Missing scope totals");
        return;
    }
    struct chart *view = g_new0(struct chart, 1);
    view->tab = p;
    view->root = append(view, NULL, g_steal_pointer(&totals), page ? &page->total : NULL);
    struct branch *levels[6] = {view->root};
    unsigned level = 0;
    for (size_t i = 0; page ? i < page->length : lines[i + 1] && *lines[i + 1]; ++i) {
        const struct cc_usage_entry *entry = page ? page->nodes + i : NULL;
        g_auto(GStrv) r = entry ? NULL : fields(lines[i + 1], 12);
        guint64 depth = entry ? entry->level : r ? number(r[1]) : 0;
        if ((!entry && (!r || strcmp(r[0], "node"))) || !depth || depth > 5 || depth > level + 1) {
            cc_usage_index_free(index);
            free_chart(view);
            caption(p->content, "gold", "Incomplete hierarchy");
            return;
        }
        level = depth;
        levels[level] = append(view, levels[level - 1], g_steal_pointer(&r), entry);
    }
    summary(view, page);
    if (page)
        cc_capacity_scope(p, p->content, page->total.distinct, page->total.unverified,
                          page->pending, TRUE);
    GtkWidget *container = column(p->content, 10);
    g_object_set_data_full(G_OBJECT(container), "chart", view, free_chart);
    GtkWidget *split = put(container, gtk_paned_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    view->split = split;
    gtk_paned_set_wide_handle(GTK_PANED(split), TRUE);
    gtk_widget_set_size_request(split, 370, 340);
    gtk_widget_set_vexpand(split, TRUE);
    view->canvas = gtk_drawing_area_new();
    gtk_widget_add_css_class(view->canvas, "usage-canvas");
    gtk_widget_set_size_request(view->canvas, 175, 280);
    gtk_widget_set_cursor_from_name(view->canvas, "pointer");
    gtk_paned_set_start_child(GTK_PANED(split), view->canvas);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(view->canvas), draw, view, NULL);
    watch(view->canvas, view, NULL);
    GtkGesture *pressing = gtk_gesture_click_new();
    g_signal_connect(pressing, "released", G_CALLBACK(press), view);
    gtk_widget_add_controller(view->canvas, GTK_EVENT_CONTROLLER(pressing));
    GtkWidget *table = column(NULL, 3);
    gtk_paned_set_end_child(GTK_PANED(split), table);
    GtkWidget *head = row(NULL, 6);
    stretch(caption(head, "small", "Name"));
    metrics(view, head, NULL, NULL);
    GtkWidget *rows;
    if (view->root->branches > view->root->children->len) {
        rows = branch_list(view, index, lines);
    } else {
        cc_usage_index_free(index);
        rows = column(NULL, 3);
        populate(view->root, rows);
    }
    view->list = cc_file_scroll(scroll(table, rows));
    cc_column_strip(view->list, head, 0);
    gtk_widget_set_size_request(view->list, 180, 280);
    g_object_set_data(G_OBJECT(p->content), "usage-scroll", view->list);
    g_object_set_data(G_OBJECT(p->content), "usage-canvas", view->canvas);
    gtk_widget_add_tick_callback(split, mapped, view, NULL);
    view->info = caption(container, "mono", "%s", view->root->description);
    gtk_widget_set_focusable(view->info, TRUE);
    gtk_label_set_selectable(GTK_LABEL(view->info), TRUE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(view->info), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Disk Usage details", -1);
    caption(container, "sub",
            "Select a folder to zoom or a file for its locations. Gray combines entries without individual segments. "
            "Areas use %s.",
            p->usage_measure == 1 ? "file counts" : "logical bytes");
    GtkWidget *tips = row(container, 12);
    cc_shortcut_hint(p->desk, caption(tips, "sub", "%s", ""), "Details", "Ctrl+D", CC_HINT_PREFIX);
    if (tree_actions(p))
        caption(tips, "sub", "Enter    Inspect");
    else
        cc_shortcut_hint(p->desk, caption(tips, "sub", "%s", ""), "Reveal", "Ctrl+Enter",
                         CC_HINT_PREFIX);
    cc_shortcut_hint(p->desk, caption(tips, "sub", "%s", ""), "Back", "Alt+Left", CC_HINT_PREFIX);
}
