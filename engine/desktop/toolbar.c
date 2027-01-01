#include "toolbar.h"
#include "icons.h"
#include "ui.h"
#include <string.h>

/* Store only the visible order. Commands outside the strip stay accessible
 * under More, with the original callbacks and menu models. */
static const struct {
    const char *id, *title, *icon;
    enum view page;
} items[] = {
    {"actions", "Actions", "utilities-terminal-symbolic", commands},
    {"layout", "Layout", "view-dual-symbolic", view_count},
    {"find", "Find files", "system-search-symbolic", search},
    {"activity", "Activity", "document-open-recent-symbolic", jobs},
    {"project", "Project", "document-properties-symbolic", view_count},
    {"sort", "Sort", "view-sort-ascending-symbolic", view_count},
    {"overview", "Overview", "view-grid-symbolic", overview},
    {"compare", "Compare", "cc-compare", compare},
    {"usage", "Disk Usage", "cc-usage", usage},
    {"statistics", "Statistics", "cc-statistics", statistics},
    {"output", "Virtual output", "folder-symbolic", output},
    {"integrity", "Integrity", "security-high-symbolic", integrity},
    {"capacity", "Capacity Planner", "cc-capacity", capacity},
    {"tags", "Collections and tags", "cc-tags", curation},
};

enum { tool_count = G_N_ELEMENTS(items) };
G_STATIC_ASSERT(tool_count <= G_N_ELEMENTS(((struct cc_toolbar_config *)0)->order));

struct toolbar {
    GtkWidget *strip, *header, *title, *start, *tools, *more, *overflow;
    GtkWidget *controls[tool_count], *labels[tool_count];
};

static struct cc_toolbar_config defaults(void)
{
    return (struct cc_toolbar_config){
        .order = {0, 1, 2, 3, 4, 5}, .count = 6, .labels = TRUE, .integrated = TRUE};
}

static int position(const struct cc_toolbar_config *cfg, guint id)
{
    for (guint i = 0; i < cfg->count; i++)
        if (cfg->order[i] == id)
            return (int)i;
    return -1;
}

static void place(GtkWidget *widget, GtkWidget *parent, GtkWidget *previous)
{
    GtkWidget *old = gtk_widget_get_parent(widget);
    if (old != parent) {
        g_object_ref(widget);
        gtk_box_remove(GTK_BOX(old), widget);
        gtk_box_insert_child_after(GTK_BOX(parent), widget, previous);
        g_object_unref(widget);
    } else if (gtk_widget_get_prev_sibling(widget) != previous) {
        gtk_box_reorder_child_after(GTK_BOX(parent), widget, previous);
    }
}

static struct toolbar *toolbar_for(const struct desk *d)
{
    return d->window ? g_object_get_data(G_OBJECT(d->window), "toolbar-state") : NULL;
}

static void refresh(struct desk *d)
{
    struct toolbar *bar = toolbar_for(d);
    if (!bar)
        return;
    const struct cc_toolbar_config *cfg = &d->toolbar;
    /* Install the titlebar only once, before the window is mapped.
     * Moving a single strip keeps menu state, focus targets and window
     * placement intact while previewing or cancelling a setting. */
    gboolean integrated = cfg->integrated && !gtk_window_is_fullscreen(GTK_WINDOW(d->window));
    place(bar->strip, integrated ? bar->header : d->body, integrated ? bar->start : NULL);
    gtk_widget_set_hexpand(bar->title, !integrated);
    gtk_label_set_max_width_chars(GTK_LABEL(bar->title), integrated ? 20 : 80);
    gtk_widget_set_size_request(bar->title, 86, -1);
    GtkWidget *prev = NULL;
    for (guint i = 0; i < cfg->count; ++i) {
        guint n = cfg->order[i];
        place(bar->controls[n], bar->tools, prev);
        gtk_widget_set_visible(bar->labels[n], cfg->labels);
        prev = bar->controls[n];
    }
    prev = NULL;
    for (guint i = 0; i < tool_count; i++) {
        if (position(cfg, i) >= 0)
            continue;
        place(bar->controls[i], bar->overflow, prev);
        gtk_widget_set_visible(bar->labels[i], TRUE);
        prev = bar->controls[i];
    }
}

gboolean cc_toolbar_load(struct desk *d, GKeyFile *key)
{
    struct cc_toolbar_config cfg = defaults();
    g_autoptr(GError) err = NULL;
    if (g_key_file_has_key(key, "ui", "toolbar-labels", NULL))
        cfg.labels = g_key_file_get_boolean(key, "ui", "toolbar-labels", &err);
    if (!err && g_key_file_has_key(key, "ui", "integrated-title", NULL))
        cfg.integrated = g_key_file_get_boolean(key, "ui", "integrated-title", &err);
    if (!err && g_key_file_has_key(key, "ui", "toolbar", NULL)) {
        g_autofree char *value = g_key_file_get_string(key, "ui", "toolbar", &err);
        if (value) {
            g_auto(GStrv) order = g_strsplit(value, " ", tool_count + 1);
            cfg.count = 0;
            for (guint j = 0; order[j]; j++) {
                guint i = 0;
                while (i < tool_count && strcmp(items[i].id, order[j]))
                    i++;
                if (i == tool_count || position(&cfg, i) >= 0)
                    return FALSE;
                cfg.order[cfg.count++] = (guint8)i;
            }
        }
    }
    if (err)
        return FALSE;
    if (d) {
        d->toolbar = cfg;
        refresh(d);
    }
    return TRUE;
}

void cc_toolbar_save(const struct desk *d, GKeyFile *key)
{
    g_autoptr(GString) ids = g_string_new(NULL);
    for (guint i = 0; i < d->toolbar.count; i++) {
        if (i)
            g_string_append_c(ids, ' ');
        g_string_append(ids, items[d->toolbar.order[i]].id);
    }
    g_key_file_set_string(key, "ui", "toolbar", ids->str);
    g_key_file_set_boolean(key, "ui", "toolbar-labels", d->toolbar.labels);
    g_key_file_set_boolean(key, "ui", "integrated-title", d->toolbar.integrated);
}

static void configure(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    (void)button;
    gtk_menu_button_popdown(GTK_MENU_BUTTON(toolbar_for(d)->more));
    cc_open_appearance(d, "toolbar");
}

static void close_overflow(GtkWidget *button, gpointer data)
{
    struct toolbar *bar = data;
    if (gtk_widget_get_parent(button) == bar->overflow)
        gtk_menu_button_popdown(GTK_MENU_BUTTON(bar->more));
}

/* Keyboard commands can still activate a menu the user moved to More. */
void cc_toolbar_popup(GtkMenuButton *menu)
{
    GtkWidget *ancestor = gtk_widget_get_ancestor(GTK_WIDGET(menu), GTK_TYPE_POPOVER);
    if (ancestor)
        gtk_popover_popup(GTK_POPOVER(ancestor));
    gtk_menu_button_popup(menu);
}

static void sync_help(GtkStack *stack, GParamSpec *spec, gpointer data)
{
    struct desk *d = data;
    (void)spec;
    struct toolbar *bar = toolbar_for(d);
    if (bar)
        gtk_widget_set_sensitive(bar->strip, gtk_stack_get_visible_child(stack) == d->body &&
                                                 gtk_widget_get_sensitive(d->body));
}

static void sync_busy(GtkWidget *body, GParamSpec *spec, gpointer data)
{
    sync_help(GTK_STACK(gtk_widget_get_parent(body)), spec, data);
}

static GtkWidget *window_buttons(GtkWidget *parent, GtkPackType side)
{
    GtkWidget *controls = put(parent, gtk_window_controls_new(side), NULL);
#ifdef __linux__
    /* Keep left-handed decoration layouts. Some desktops publish only a
     * Close button, even for applications with resizable windows. */
    g_autofree char *layout = NULL;
    g_object_get(gtk_widget_get_settings(parent), "gtk-decoration-layout", &layout, NULL);
    const char *colon = layout ? strchr(layout, ':') : NULL;
    const char *close = layout ? strstr(layout, "close") : NULL;
    if (!layout || !close || !strstr(layout, "minimize") || !strstr(layout, "maximize"))
        gtk_window_controls_set_decoration_layout(GTK_WINDOW_CONTROLS(controls),
                                                  close && colon && close < colon
                                                      ? "close,minimize,maximize:"
                                                      : ":minimize,maximize,close");
#endif
    return controls;
}

/* A fullscreen compositor can hide the entire window handle. Keep the
 * commands in view without changing the saved title bar preference. */
static void fullscreen_changed(GtkWindow *window, GParamSpec *property, gpointer data)
{
    (void)window;
    (void)property;
    struct desk *d = data;
    if (!d->closing && !d->stopped)
        refresh(d);
}

void cc_toolbar_attach(struct desk *d, GtkWidget *strip)
{
    struct toolbar *bar = g_new0(struct toolbar, 1);
    GObject *win = G_OBJECT(d->window);
    g_object_set_data_full(win, "toolbar-state", bar, g_free);
    bar->strip = strip;
    bar->tools = g_object_get_data(win, "tools");
    GtkWidget *handle = gtk_window_handle_new();
    gtk_widget_add_css_class(handle, "work-header");
    bar->header = row(NULL, 0);
    gtk_window_handle_set_child(GTK_WINDOW_HANDLE(handle), bar->header);
    gtk_window_set_titlebar(GTK_WINDOW(win), handle);
    bar->start = window_buttons(bar->header, GTK_PACK_START);
    bar->title = caption(bar->header, "window-name", "CCurate");
    gtk_label_set_xalign(GTK_LABEL(bar->title), .5f);
    gtk_widget_set_tooltip_text(bar->title, "Drag to move the window. Double-click to maximize.");
    g_object_bind_property(d->project_title, "label", bar->title, "label", G_BINDING_SYNC_CREATE);
    window_buttons(bar->header, GTK_PACK_END);

    bar->more = put(bar->tools, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(bar->more), cc_icon("view-more-symbolic"));
    cc_control_name(bar->more, "More tools and toolbar settings");
    g_object_set_data(win, "more-tools", bar->more);
    GtkWidget *menu = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(bar->more), menu);
    GtkWidget *body = column(NULL, 5);
    gtk_widget_add_css_class(body, "more-tools");
    cc_menu_content(menu, body);
    action(body, "Customize toolbar", "border", G_CALLBACK(configure), d);
    bar->overflow = column(body, 3);
    gtk_widget_set_size_request(body, 210, -1);
    for (guint i = 0; i < tool_count; i++) {
        g_autofree char *key = g_strconcat("tool-", items[i].id, NULL);
        GtkWidget *button = g_object_get_data(win, key);
        if (!button) {
            button = link_view(bar->tools, d, items[i].page, NULL, items[i].title, NULL);
            g_object_set_data(win, key, button);
        }
        bar->controls[i] = button;
        if (GTK_IS_MENU_BUTTON(button)) {
            GtkWidget *line = row(NULL, 6);
            put(line, cc_icon(items[i].icon), "action-icon");
            bar->labels[i] = caption(line, NULL, "%s", items[i].title);
            gtk_menu_button_set_child(GTK_MENU_BUTTON(button), line);
            gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(button), TRUE);
        } else {
            cc_button_icon(button, items[i].icon);
            bar->labels[i] = gtk_widget_get_last_child(gtk_button_get_child(GTK_BUTTON(button)));
            g_signal_connect(button, "clicked", G_CALLBACK(close_overflow), bar);
        }
        cc_control_name(button, items[i].title);
    }
    refresh(d);
    g_signal_connect(win, "notify::fullscreened", G_CALLBACK(fullscreen_changed), d);
    g_signal_connect(gtk_widget_get_parent(d->body), "notify::visible-child", G_CALLBACK(sync_help),
                     d);
    g_signal_connect(d->body, "notify::sensitive", G_CALLBACK(sync_busy), d);
}

struct editor {
    GtkWidget *title, *labels, *visible, *hidden;
    struct {
        GtkWidget *line, *earlier, *later, *toggle;
    } slots[tool_count];
    gboolean syncing;
};

void cc_toolbar_sync(struct page *p)
{
    struct editor *e = g_object_get_data(G_OBJECT(p->box), "toolbar-editor");
    if (!e)
        return;
    const struct cc_toolbar_config *cfg = &p->desk->toolbar;
    e->syncing = TRUE;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(e->title), cfg->integrated);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(e->labels), cfg->labels);
    GtkWidget *prev = NULL;
    for (guint j = 0; j < cfg->count; ++j) {
        guint i = cfg->order[j];
        place(e->slots[i].line, e->visible, prev);
        prev = e->slots[i].line;
    }
    prev = NULL;
    for (guint i = 0; i < tool_count; i++) {
        int n = position(cfg, i);
        gboolean pinned = n >= 0;
        if (!pinned) {
            place(e->slots[i].line, e->hidden, prev);
            prev = e->slots[i].line;
        }
        gtk_widget_set_visible(e->slots[i].earlier, pinned);
        gtk_widget_set_visible(e->slots[i].later, pinned);
        gtk_widget_set_sensitive(e->slots[i].earlier, n > 0);
        gtk_widget_set_sensitive(e->slots[i].later, pinned && (guint)n + 1 < cfg->count);
        GtkWidget *toggle = e->slots[i].toggle;
        gtk_button_set_child(GTK_BUTTON(toggle),
                             cc_icon(pinned ? "list-remove-symbolic" : "list-add-symbolic"));
        g_autofree char *hint = g_strdup_printf("%s %s", pinned ? "Unpin" : "Pin", items[i].title);
        cc_control_name(toggle, hint);
    }
    e->syncing = FALSE;
}

static void change_setting(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct editor *e = g_object_get_data(G_OBJECT(p->box), "toolbar-editor");
    if (!e || e->syncing)
        return;
    struct cc_toolbar_config *cfg = &p->desk->toolbar;
    if (button == e->title || button == e->labels) {
        cfg->integrated = gtk_check_button_get_active(GTK_CHECK_BUTTON(e->title));
        cfg->labels = gtk_check_button_get_active(GTK_CHECK_BUTTON(e->labels));
    } else {
        guint id = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "tool-index"));
        int n = position(cfg, id);
        if (id >= tool_count) {
            *cfg = defaults();
        } else if (button == e->slots[id].toggle) {
            if (n < 0)
                cfg->order[cfg->count++] = (guint8)id;
            else {
                for (guint i = (guint)n + 1; i < cfg->count; i++)
                    cfg->order[i - 1] = cfg->order[i];
                cfg->count--;
            }
        } else {
            int target = n + (button == e->slots[id].earlier ? -1 : 1);
            if (n < 0 || target < 0 || (guint)target >= cfg->count)
                return;
            cfg->order[n] = cfg->order[target];
            cfg->order[target] = (guint8)id;
        }
        cc_toolbar_sync(p);
        if (id < tool_count)
            gtk_widget_grab_focus(gtk_widget_is_sensitive(button) ? button : e->slots[id].toggle);
    }
    refresh(p->desk);
}

static GtkWidget *editor_button(GtkWidget *box, struct page *p, guint id, const char *name,
                                const char *icon)
{
    GtkWidget *button = action(box, "", "tool-edit", G_CALLBACK(change_setting), p);
    g_object_set_data(G_OBJECT(button), "tool-index", GUINT_TO_POINTER(id));
    gtk_button_set_child(GTK_BUTTON(button), cc_icon(icon));
    g_autofree char *hint = g_strdup_printf("%s %s", name, items[id].title);
    cc_control_name(button, hint);
    return button;
}

static GtkWidget *list_box(GtkWidget *flow, const char *title)
{
    GtkWidget *box = column(NULL, 4);
    gtk_widget_set_size_request(box, 290, -1);
    gtk_widget_set_valign(box, GTK_ALIGN_START);
    gtk_flow_box_insert(GTK_FLOW_BOX(flow), box, -1);
    caption(box, "strong", "%s", title);
    return column(box, 2);
}

void cc_toolbar_editor(GtkWidget *box, struct page *p)
{
    struct editor *e = g_new0(struct editor, 1);
    GObject *form = G_OBJECT(p->box);
    g_object_set_data_full(form, "toolbar-editor", e, g_free);
    e->title = put(box, gtk_check_button_new_with_label("Integrate toolbar into title bar"), NULL);
    e->labels = put(box, gtk_check_button_new_with_label("Show labels beside toolbar icons"), NULL);
    g_object_set_data(form, "toolbar", e->title);
    g_object_set_data(form, "toolbar-labels", e->labels);
    g_signal_connect(e->title, "toggled", G_CALLBACK(change_setting), p);
    g_signal_connect(e->labels, "toggled", G_CALLBACK(change_setting), p);
    GtkWidget *line = row(box, 6);
    GtkWidget *hint =
        stretch(caption(line, "sub",
                        "Use the arrows to reorder tools. File and "
                        "Appearance stay available. Unpinned commands move to More."));
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(hint), PANGO_ELLIPSIZE_NONE);
    GtkWidget *reset = action(line, "Reset toolbar", "border", G_CALLBACK(change_setting), p);
    g_object_set_data(G_OBJECT(reset), "tool-index", GUINT_TO_POINTER(tool_count));
    g_object_set_data(form, "toolbar-reset", reset);
    GtkWidget *flow = put(box, gtk_flow_box_new(), "settings");
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 2);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 24);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 10);
    e->visible = list_box(flow, "On the toolbar");
    e->hidden = list_box(flow, "More tools");
    for (guint i = 0; i < tool_count; i++) {
        GtkWidget *item = e->slots[i].line = row(e->hidden, 4);
        gtk_widget_add_css_class(item, "tool-row");
        put(item, cc_icon(items[i].icon), "action-icon");
        stretch(caption(item, NULL, "%s", items[i].title));
        e->slots[i].earlier = editor_button(item, p, i, "Move earlier", "go-up-symbolic");
        e->slots[i].later = editor_button(item, p, i, "Move later", "go-down-symbolic");
        e->slots[i].toggle = editor_button(item, p, i, "Pin", "list-add-symbolic");
        g_autofree char *key = g_strconcat("pin-", items[i].id, NULL);
        g_object_set_data(form, key, e->slots[i].toggle);
        g_autofree char *up = g_strconcat("earlier-", items[i].id, NULL);
        g_object_set_data(form, up, e->slots[i].earlier);
    }
    cc_toolbar_sync(p);
}
