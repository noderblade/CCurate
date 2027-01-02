#include "ui.h"
#include "confirmation.h"
#include "context.h"
#include "shortcuts.h"
#include "icons.h"
#include "marks.h"
#include "ccurate/status.h"
#include "folder_picker.h"
#include "file_legend.h"
#include "attempts.h"
#include "links.h"
#include "statistics.h"
#include "usage.h"

enum { default_explorer_width = 320 };

static const char *titles[] = {"Overview",         "Files",
                               "Disk Usage",       "Scan",
                               "Virtual output",   "Compare",
                               "Preview",          "Copy jobs",
                               "Add source",       "Find",
                               "Capacity Planner", "Analysis",
                               "Actions",          "Archive",
                               "Decisions",        "Integrity",
                               "Compare folders",  "Preferred original",
                               "Details",          "Source details",
                               "Statistics",       "File",
                               "Appearance"};
G_STATIC_ASSERT(G_N_ELEMENTS(titles) == view_count);

const char *cc_view_name(enum view type)
{
    return titles[type];
}

static struct page *current(struct desk *d, int pane)
{
    GtkNotebook *book = GTK_NOTEBOOK(d->books[pane]);
    GtkWidget *w = gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book));
    return w ? g_object_get_data(G_OBJECT(w), "page") : NULL;
}

static void identify_view(struct desk *d, const struct page *p, const char *id, const char *folder)
{
    GtkWidget *owner = g_object_get_data(G_OBJECT(d->window), "view-owner");
    if (!owner || !gtk_widget_get_root(p->box)) {
        return;
    }
    char code[20] = "";
    char **source = NULL;
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        if (!g_strcmp0(s[uuid], id)) {
            if (i < 26) {
                g_snprintf(code, sizeof(code), "    %c", 'A' + i);
            } else {
                g_snprintf(code, sizeof(code), "    %u", i + 1);
            }
            source = s;
            break;
        }
    }
    g_autofree char *brief = g_strdup_printf("G%d%s    %s", d->active + 1, code, titles[p->type]);
    gtk_label_set_text(GTK_LABEL(owner), brief);
    g_autofree char *description = g_strdup_printf(
        "%s    /    Group %d    /    %s%s%s%s%s%s%s", d->name ? d->name : "", d->active + 1,
        titles[p->type], source ? "\n" : "", source ? source[label] : "", source ? "    /    " : "",
        source ? source[uuid] : "", folder ? "\n/" : "", folder ? folder : "");
    g_autofree char *safe = g_utf8_make_valid(description, -1);
    gtk_widget_set_tooltip_text(owner, safe);
    gtk_widget_set_visible(owner, TRUE);
}

static void highlight_source(struct desk *d, struct page *p)
{
    if (!p || !d->tree || d->closing || d->restoring) {
        return;
    }
    gboolean inspector_view = p->type == preview || p->type == file_details;
    const char *id = inspector_view ? p->path : p->id;
    const char *folder = p->type == files || p->type == usage ? p->path : NULL;
    g_autofree char *parent = NULL;
    if (inspector_view && p->selection && *p->selection) {
        parent = g_path_get_dirname(p->selection);
        folder = !strcmp(parent, ".") ? "" : parent;
    }
    identify_view(d, p, id, folder);
    GtkWidget *rail = g_object_get_data(G_OBJECT(d->window), "rail");
    for (GtkWidget *button = gtk_widget_get_first_child(rail); button;
         button = gtk_widget_get_next_sibling(button)) {
        if (button == g_object_get_data(G_OBJECT(rail), "toggle"))
            continue;
        if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "type")) == (int)p->type)
            gtk_widget_add_css_class(button, "selected");
        else
            gtk_widget_remove_css_class(button, "selected");
    }
    for (GtkWidget *w = gtk_widget_get_first_child(d->tree); w;
         w = gtk_widget_get_next_sibling(w)) {
        const char *source = g_object_get_data(G_OBJECT(w), "source-id");
        if (!source) {
            continue;
        }
        GtkWidget *button = gtk_widget_get_first_child(w);
        if (!g_strcmp0(id, source))
            gtk_widget_add_css_class(button, "selected");
        else
            gtk_widget_remove_css_class(button, "selected");
    }
    if (!d->loading && current(d, d->active) == p) {
        cc_statistics_follow(p);
        cc_usage_follow(p);
    }
}

static void switch_tab(GtkNotebook *book, GtkWidget *child, guint pos, gpointer data)
{
    struct desk *d = data;
    if (d->closing || !gtk_widget_get_root(GTK_WIDGET(book)) ||
        gtk_widget_in_destruction(GTK_WIDGET(book))) {
        return;
    }
    struct page *p = g_object_get_data(G_OBJECT(child), "page");
    (void)pos;
    d->active = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(book), "group"));
    if (p) {
        if (g_object_get_data(G_OBJECT(child), "deferred-view")) {
            render(p);
        }
        p->visit_order = ++d->last_visit;
        highlight_source(d, p);
    }
}

static void page_focused(GtkEventControllerFocus *controller, gpointer data)
{
    struct desk *d = data;
    GtkWidget *book = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller));
    d->active = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(book), "group"));
    struct page *p = current(d, d->active);
    if (p) {
        p->visit_order = ++d->last_visit;
        highlight_source(d, p);
    }
}

static void free_page(gpointer data)
{
    struct page *p = data;
    stop_directory(p);
    g_free(p->folder_filter);
    g_free(p->usage_query);
    g_free(p->publication);
    g_free(p->id);
    g_free(p->path);
    g_free(p->selection);
    g_free(p->selection_id);
    g_hash_table_unref(p->omit);
    g_hash_table_unref(p->marks);
    g_free(p->batch_dest);
    g_ptr_array_unref(p->back);
    g_ptr_array_unref(p->forward);
    g_free(p);
}

static void watch_layout(struct desk *d, GtkWidget *widget);
static void remember_layout(struct desk *d);
static void forget_layout(struct desk *d);
static void set_group_lock(struct desk *d, int index, gboolean locked);
static void toggle_lock(struct desk *d, int index);
static void undo_layout(struct desk *d);
static void finish_layout(struct desk *d);
static int split_span(GtkWidget *pane);

/* Each split hides as a whole when its last visible tab is moved away.
 * The three built-in groups remain available for automatic placement. */
static gboolean update_branch(GtkWidget *child)
{
    if (!child)
        return FALSE;
    if (!GTK_IS_PANED(child))
        return gtk_widget_get_visible(child);
    GtkPaned *pane = GTK_PANED(child);
    gboolean first = update_branch(gtk_paned_get_start_child(pane));
    gboolean last = update_branch(gtk_paned_get_end_child(pane));
    gtk_widget_set_visible(child, first || last);
    return first || last;
}

static void refresh_docks(struct desk *d)
{
    if (d->maximized >= 0 && (d->floating[d->maximized] || !current(d, d->maximized)))
        d->maximized = -1;
    gboolean available = FALSE;
    for (int i = 0; i < d->n_groups; ++i) {
        gboolean visible = d->maximized >= 0 ? i == d->maximized : !d->floating[i] && current(d, i);
        gtk_widget_set_visible(d->docks[i], visible);
        available |= (i < base_groups || current(d, i)) && !d->locked[i];
    }
    if (!available)
        set_group_lock(d, main_group, FALSE);
    if (!update_branch(d->panes[2])) {
        gtk_widget_set_visible(d->docks[main_group], TRUE);
        update_branch(d->panes[2]);
    }
}

/* Undo holds a reference to a closed tab. Never let it keep a physical
 * destination open, even when the preflight is still in flight. */
static void release_checked_target(struct page *p)
{
    if (p->type == appearance_view)
        cc_appearance_closed(p);
    if (p->type == preview) {
        /* Undo retains the closed tab. A decoder cannot deliver to a
         * detached panel, so reload the same selection when shown again. */
        GtkWidget *panel = g_object_get_data(G_OBJECT(p->box), "preview-panel");
        gboolean checking = panel && g_object_get_data(G_OBJECT(panel), "pending-read");
        if (checking || (panel && g_object_get_data(G_OBJECT(panel), "decoder")) ||
            g_object_get_data(G_OBJECT(p->box), "pending-read")) {
            stop_directory(p);
            ++p->serial;
            if (checking) {
                struct page *query = g_object_get_data(G_OBJECT(panel), "preview-query");
                if (query)
                    ++query->serial;
            }
            if (panel)
                g_object_set_data(G_OBJECT(panel), "decoder", NULL);
            g_object_set_data(G_OBJECT(p->box), "deferred-view", GINT_TO_POINTER(1));
        }
    }
    if (p->type == scan && p->summary)
        cc_cancel_exclusion(p);
    if (p->type == archive)
        cc_close_archive(p);
    if (p->type == source_details && p->summary) {
        stop_directory(p);
        ++p->serial;
        gtk_widget_set_visible(p->summary, FALSE);
        clear_box(p->summary);
    }
    if (p->type != jobs)
        return;
    ++p->serial;
    if (g_object_get_data(G_OBJECT(p->box), "checked-target")) {
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
        clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    }
}

static gboolean utility_tab(enum view type)
{
    return type == appearance_view || type == file_menu_view;
}

static void set_tab_pin(struct page *p, gboolean pinned)
{
    if (utility_tab(p->type)) {
        message(p->desk, "File and Appearance are temporary tabs.");
        return;
    }
    p->tab_pinned = pinned;
    GtkNotebook *book = GTK_NOTEBOOK(gtk_widget_get_ancestor(p->box, GTK_TYPE_NOTEBOOK));
    GtkWidget *tab = gtk_notebook_get_tab_label(book, p->box);
    GtkWidget *close = gtk_widget_get_last_child(tab);
    gtk_button_set_child(GTK_BUTTON(close),
                         cc_icon(pinned ? "view-pin-symbolic" : "window-close-symbolic"));
    cc_shortcut_hint(p->desk, close, pinned ? "Unpin tab" : "Close tab",
                     pinned ? "Ctrl+Alt+P" : "Ctrl+W", CC_HINT_TOOLTIP);
}

static void home_clicked(GtkWidget *button, gpointer data);
static void leave_utility(struct page *p);

static void close_tab(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (p->type == appearance_view) {
        cc_close_settings(p);
        return;
    }
    if (!*p->desk->project) {
        home_clicked(NULL, p->desk);
        return;
    }
    if (p->tab_pinned) {
        if (button) {
            set_tab_pin(p, FALSE);
        } else {
            message(p->desk, "This tab is pinned. Use its pin button to unpin it before closing.");
        }
        return;
    }
    GtkNotebook *book = GTK_NOTEBOOK(gtk_widget_get_ancestor(p->box, GTK_TYPE_NOTEBOOK));
    if (utility_tab(p->type))
        leave_utility(p);
    else
        remember_layout(p->desk);
    release_checked_target(p);
    gtk_notebook_remove_page(book, gtk_notebook_page_num(book, p->box));
}

static gboolean key_pressed(GtkEventControllerKey *keys, guint key, guint code,
                            GdkModifierType state, gpointer data);

/* GtkNotebook consumes Page Up/Down when its tab strip has focus.
 * Handle only workspace shortcuts before the focused widget. */
static gboolean workspace_key(GtkEventControllerKey *keys, guint key, guint code,
                              GdkModifierType state, gpointer data)
{
    GtkWidget *window = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(window));
    if (focus && gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER)) {
        return FALSE;
    }
    if (cc_shortcut_record(focus, key, state))
        return TRUE;
    gboolean tab = key == GDK_KEY_Tab || key == GDK_KEY_ISO_Left_Tab;
    struct desk *d = data;
    struct page *p = current(d, d->active);
    /* Let the settings form keep its fixed confirmation key. */
    if (p && p->type == appearance_view &&
        (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) &&
        (state & gtk_accelerator_get_default_mod_mask()) == GDK_CONTROL_MASK)
        return FALSE;
    if (cc_shortcut_custom(d, key, state))
        return key_pressed(keys, key, code, state, data);
    gboolean reverse = p && p->type == search && gdk_keyval_to_lower(key) == GDK_KEY_s &&
                       (state & GDK_SHIFT_MASK);
    gboolean sort = p && (p->type == files || p->type == usage || reverse) &&
                    (state & GDK_CONTROL_MASK) && !(state & GDK_ALT_MASK) &&
                    (gdk_keyval_to_lower(key) == GDK_KEY_s || key == GDK_KEY_t);
    gboolean custom = (state & GDK_CONTROL_MASK) &&
        (key == GDK_KEY_Page_Down || key == GDK_KEY_Page_Up || key == GDK_KEY_F3 ||
         key == GDK_KEY_F6 || key == GDK_KEY_comma || key == GDK_KEY_End ||
         gdk_keyval_to_lower(key) == GDK_KEY_l ||
         ((state & GDK_SHIFT_MASK) && (gdk_keyval_to_lower(key) == GDK_KEY_d ||
                                       gdk_keyval_to_lower(key) == GDK_KEY_t)));
    gboolean arrows = key == GDK_KEY_Left || key == GDK_KEY_Right || key == GDK_KEY_Down ||
                      key == GDK_KEY_Up || key == GDK_KEY_Home || key == GDK_KEY_End ||
                      key == GDK_KEY_Page_Down || key == GDK_KEY_Page_Up;
    gboolean inspect = p && (p->type == preview || p->type == file_details);
    gboolean pan = p && arrows &&
                   ((state & GDK_ALT_MASK) || inspect ||
                    (p->type == jobs && focus && focus == p->activity_text));
    gboolean move = p && (p->type == files || p->type == search) &&
                    (key == GDK_KEY_Left || key == GDK_KEY_Right) && focus &&
                    (focus == d->books[d->active] ||
                     (p->table && gtk_widget_is_ancestor(focus, p->table)));
    if (!pan && !move && !(inspect && key == GDK_KEY_Escape) && !custom && (state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK)) !=
            (GDK_CONTROL_MASK | GDK_ALT_MASK) &&
        key != GDK_KEY_F10 && key != GDK_KEY_F1 && key != GDK_KEY_F2 &&
        key != GDK_KEY_F8 && key != GDK_KEY_F9 &&
        !tab && !sort) {
        return FALSE;
    }
    return key_pressed(keys, key, code, state, data);
}

static void install_keys(struct desk *d, GtkWidget *window)
{
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(key_pressed), d);
    gtk_widget_add_controller(window, keys);
    keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(workspace_key), d);
    gtk_widget_add_controller(window, keys);
}

static void reattach(struct desk *d, int index)
{
    GtkWidget *window = d->floating[index];
    if (!window)
        return;
    GtkWidget *book = g_object_ref(d->books[index]);
    d->float_width[index] = gtk_widget_get_width(window);
    d->float_height[index] = gtk_widget_get_height(window);
    d->floating[index] = NULL;
    /* Clear the old focus chain before the notebook gets a new root. A
     * closing toplevel can otherwise walk through the new paned ancestors
     * when it drops its final reference to the focused child. */
    gtk_window_set_focus(GTK_WINDOW(window), NULL);
    gtk_window_set_child(GTK_WINDOW(window), NULL);
    gtk_box_append(GTK_BOX(d->docks[index]), book);
    g_object_unref(book);
    refresh_docks(d);
    gtk_window_destroy(GTK_WINDOW(window));
}

static gboolean redock_window(GtkWindow *window, gpointer data)
{
    struct desk *d = data;
    for (int i = 1; i < d->n_groups; ++i)
        if (d->floating[i] == GTK_WIDGET(window)) {
            remember_layout(d);
            reattach(d, i);
            break;
        }
    return TRUE;
}

static void detach(struct desk *d, int index)
{
    if (index <= main_group || index >= d->n_groups || d->floating[index])
        return;
    GtkWidget *book = d->books[index];
    if (!gtk_notebook_get_n_pages(GTK_NOTEBOOK(book))) {
        message(d, "Move a tab into this group before opening a separate window.");
        return;
    }
    d->monitor_restore[index] = 0;
    GtkWidget *window = d->floating[index] = gtk_window_new();
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(d->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_widget_add_css_class(window, "cc");
    gtk_window_set_default_size(
        GTK_WINDOW(window),
        d->float_width[index] > 0 ? CLAMP(d->float_width[index], 360, 8192) : 900,
        d->float_height[index] > 0 ? CLAMP(d->float_height[index], 260, 8192) : 680);
    g_autofree char *title = g_strdup_printf("CCurate   /   %s   /   Group %d", d->name, index + 1);
    gtk_window_set_title(GTK_WINDOW(window), title);
    g_signal_connect(window, "close-request", G_CALLBACK(redock_window), d);
    install_keys(d, window);
    GtkWidget *focused = gtk_root_get_focus(GTK_ROOT(d->window));
    if (focused && (focused == book || gtk_widget_is_ancestor(focused, book))) {
        gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    }
    g_object_ref(book);
    gtk_box_remove(GTK_BOX(d->docks[index]), book);
    refresh_docks(d);
    gtk_window_set_child(GTK_WINDOW(window), book);
    g_object_unref(book);
    gtk_window_present(GTK_WINDOW(window));
}

static guint monitor_count(struct desk *d)
{
    GdkDisplay *display = gtk_widget_get_display(d->window);
    return g_list_model_get_n_items(gdk_display_get_monitors(display));
}

/* Do not save an emergency docking as a permanent loss of the floating
 * layout. Preserve live notebooks and their read jobs during the move. */
static void monitors_changed(GListModel *model, guint position, guint removed, guint added,
                             gpointer data)
{
    (void)position;
    struct desk *d = data;
    if (d->closing || d->restoring || !d->n_groups || removed <= added) {
        return;
    }
    guint before = g_list_model_get_n_items(model) + removed - added;
    gboolean changed = FALSE;
    for (int i = 1; i < d->n_groups; ++i) {
        if (d->floating[i]) {
            reattach(d, i);
            d->monitor_restore[i] = before;
            changed = TRUE;
        }
    }
    if (changed) {
        d->maximized = -1;
        refresh_docks(d);
        message(d, "Display removed. Windows docked. Use Layout to restore floating groups.");
    }
}

static void restore_windows(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    if (button) {
        gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    }
    for (int i = 1; i < d->n_groups; ++i) {
        if (d->monitor_restore[i] && !d->floating[i] && current(d, i)) {
            detach(d, i);
        }
    }
}

static void toggle_group(struct desk *d, int index)
{
    remember_layout(d);
    if (d->floating[index])
        reattach(d, index);
    else
        detach(d, index);
}

static void show_group(struct desk *d, int index)
{
    if (d->maximized >= 0 && d->maximized != index && !d->floating[index]) {
        d->maximized = -1;
        refresh_docks(d);
    }
    if (d->floating[index])
        gtk_window_present(GTK_WINDOW(d->floating[index]));
    if (d->active == index) {
        highlight_source(d, current(d, index));
    }
}

static void count_tabs(GtkNotebook *book, GtkWidget *child, guint page_num, gpointer data)
{
    (void)child;
    (void)page_num;
    /* Page removal during window disposal can outlive sibling groups. */
    if (!gtk_widget_get_root(GTK_WIDGET(book)))
        return;
    struct desk *d = data;
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(book), "group"));
    gboolean visible = gtk_notebook_get_n_pages(book) > 0;
    if (d->floating[i])
        gtk_widget_set_visible(d->floating[i], visible);
    if (!visible && d->active == i) {
        d->active = main_group;
        for (int j = 0; j < d->n_groups; ++j)
            if (current(d, j) && !d->floating[j]) {
                d->active = j;
                break;
            }
    }
    refresh_docks(d);
}

static void transfer_tab(struct page *p, int index, gboolean dragging)
{
    struct desk *d = p->desk;
    GtkNotebook *old = GTK_NOTEBOOK(gtk_widget_get_ancestor(p->box, GTK_TYPE_NOTEBOOK));
    GtkNotebook *next = GTK_NOTEBOOK(d->books[index]);
    if (old == next)
        return;
    GtkWidget *tab = gtk_notebook_get_tab_label(old, p->box);
    g_object_ref(tab);
    g_object_ref(p->box);
    if (dragging) {
        gtk_notebook_detach_tab(old, p->box);
    } else {
        gtk_notebook_remove_page(old, gtk_notebook_page_num(old, p->box));
    }
    int n = gtk_notebook_append_page(next, p->box, tab);
    gtk_notebook_set_tab_reorderable(next, p->box, TRUE);
    gtk_notebook_set_tab_detachable(next, p->box, TRUE);
    gtk_notebook_set_current_page(next, n);
    g_object_unref(tab);
    g_object_unref(p->box);
    d->active = index;
    show_group(d, index);
}

static void place_tab(struct page *p, int index)
{
    transfer_tab(p, index, FALSE);
}

static void move_tab(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    GtkWidget *book = gtk_widget_get_ancestor(p->box, GTK_TYPE_NOTEBOOK);
    int from = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(book), "group"));
    struct desk *d = p->desk;
    remember_layout(d);
    int next = (from + 1) % d->n_groups;
    while (next >= base_groups && !current(d, next))
        next = (next + 1) % d->n_groups;
    place_tab(p, next);
}

static GtkWidget *split(GtkWidget *first, GtkWidget *second, GtkOrientation direction, int pos)
{
    GtkWidget *splitter = gtk_paned_new(direction);
    gtk_paned_set_start_child(GTK_PANED(splitter), first);
    gtk_paned_set_end_child(GTK_PANED(splitter), second);
    gtk_paned_set_position(GTK_PANED(splitter), pos);
    gtk_paned_set_wide_handle(GTK_PANED(splitter), TRUE);
    return splitter;
}

static void create_group(struct desk *d, int i)
{
    GtkWidget *book = d->books[i] = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(book), TRUE);
    gtk_notebook_set_group_name(GTK_NOTEBOOK(book), "ccurate");
    g_object_set_data(G_OBJECT(book), "group", GINT_TO_POINTER(i));
    d->switch_handler[i] = g_signal_connect(book, "switch-page", G_CALLBACK(switch_tab), d);
    GtkEventController *focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(page_focused), d);
    gtk_widget_add_controller(book, focus);
    g_signal_connect_after(book, "page-added", G_CALLBACK(count_tabs), d);
    g_signal_connect_after(book, "page-removed", G_CALLBACK(count_tabs), d);
    d->docks[i] = column(NULL, 0);
    gtk_widget_set_vexpand(book, TRUE);
    gtk_widget_set_hexpand(book, TRUE);
    gtk_box_append(GTK_BOX(d->docks[i]), book);
    gtk_widget_set_visible(d->docks[i], i == 0);

    g_object_set_data(G_OBJECT(d->docks[i]), "group", GINT_TO_POINTER(i));
    watch_layout(d, d->books[i]);
}

/* Each dock is a leaf. In each split the child with the lowest numbered
 * leaf represents the existing group. The other child adds a new group at
 * the adjacent edge. This canonical ordering lets the restore path replay
 * a flat sequence, even after reusing an empty slot deep in another branch. */
static int index_branch(struct desk *d, GtkWidget *widget)
{
    if (!GTK_IS_PANED(widget))
        return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "group"));
    GtkPaned *pane = GTK_PANED(widget);
    int a = index_branch(d, gtk_paned_get_start_child(pane));
    int b = index_branch(d, gtk_paned_get_end_child(pane));
    int slot = MAX(a, b);
    gboolean horizontal =
        gtk_orientable_get_orientation(GTK_ORIENTABLE(pane)) == GTK_ORIENTATION_HORIZONTAL;
    d->panes[slot] = widget;
    d->branches[slot].anchor = MIN(a, b);
    d->branches[slot].edge =
        horizontal ? (a < b ? split_right : split_left) : (a < b ? split_below : split_above);
    return MIN(a, b);
}

static void index_tree(struct desk *d)
{
    index_branch(d, gtk_paned_get_start_child(GTK_PANED(d->panes[1])));
    index_branch(d, gtk_paned_get_end_child(GTK_PANED(d->panes[1])));
    index_branch(d, gtk_paned_get_end_child(GTK_PANED(d->panes[2])));
}

static void set_branch(GtkPaned *parent, gboolean first, GtkWidget *child)
{
    if (first)
        gtk_paned_set_start_child(parent, child);
    else
        gtk_paned_set_end_child(parent, child);
}

/* Retain a temporary reference to the detached leaf until its new parent
 * is in place. The other child (itself possibly a split) takes its place. */
static void unlink_group(struct desk *d, int index)
{
    GtkWidget *dock = g_object_ref(d->docks[index]);
    GtkWidget *node = gtk_widget_get_parent(dock);
    GtkPaned *outer = GTK_PANED(gtk_widget_get_parent(node));
    GtkPaned *inner = GTK_PANED(node);
    gboolean first = gtk_paned_get_start_child(inner) == dock;
    GtkWidget *other = first ? gtk_paned_get_end_child(inner) : gtk_paned_get_start_child(inner);
    g_object_ref(other);
    gtk_paned_set_start_child(inner, NULL);
    gtk_paned_set_end_child(inner, NULL);
    set_branch(outer, gtk_paned_get_start_child(outer) == node, other);
    g_object_unref(other);
}

static void insert_group(struct desk *d, int slot, int anchor, enum split_edge edge, int position)
{
    GtkWidget *dock = d->docks[slot];
    GtkWidget *base = g_object_ref(d->docks[anchor]);
    GtkPaned *parent = GTK_PANED(gtk_widget_get_parent(base));
    gboolean first = gtk_paned_get_start_child(parent) == base;
    gboolean before = edge == split_left || edge == split_above;
    GtkOrientation orientation = edge == split_left || edge == split_right
                                     ? GTK_ORIENTATION_HORIZONTAL
                                     : GTK_ORIENTATION_VERTICAL;
    set_branch(parent, first, NULL);
    GtkWidget *pane = split(before ? dock : base, before ? base : dock, orientation, position);
    watch_layout(d, pane);
    set_branch(parent, first, pane);
    g_object_unref(base);
}

/* Rebuild only the split containers. Existing notebooks and their live
 * views remain intact. Extra tabs survive reset and undo in the main group. */
static void restore_tree(struct desk *d, int count, const struct split_step *steps)
{
    d->maximized = -1;
    int previous = d->n_groups;
    gboolean unchanged = count == previous;
    for (int i = base_groups; unchanged && i < count; ++i)
        unchanged =
            d->branches[i].anchor == steps[i].anchor && d->branches[i].edge == steps[i].edge;
    if (unchanged) {
        refresh_docks(d);
        return;
    }
    gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    for (int i = count; i < previous; ++i) {
        reattach(d, i);
        set_group_lock(d, i, FALSE);
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        while (gtk_notebook_get_n_pages(book)) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, 0);
            place_tab(g_object_get_data(G_OBJECT(w), "page"), main_group);
        }
    }
    for (int i = previous - 1; i >= base_groups; --i) {
        unlink_group(d, i);
        if (i >= count) {
            g_clear_object(&d->docks[i]);
            d->books[i] = NULL;
            d->panes[i] = NULL;
        }
    }
    d->n_groups = count;
    if (d->active >= count)
        d->active = main_group;
    for (int i = base_groups; i < count; ++i) {
        if (i >= previous)
            create_group(d, i);
        insert_group(d, i, steps[i].anchor, steps[i].edge, 360);
        if (i < previous)
            g_object_unref(d->docks[i]);
    }
    index_tree(d);
    refresh_docks(d);
}

static gboolean split_at(struct desk *d, int anchor, enum split_edge edge, struct page *moving);

static int edge_at(GtkWidget *view, double x, double y)
{
    int width = gtk_widget_get_width(view);
    int height = gtk_widget_get_height(view);
    if (x < 0 || y < 0 || x >= width || y >= height) {
        return -1;
    }
    const double gap[] = {x, width - x, y, height - y};
    int edge = split_left;
    for (int i = split_right; i <= split_below; ++i) {
        if (gap[i] < gap[edge]) {
            edge = i;
        }
    }
    int span = edge == split_left || edge == split_right ? width : height;
    return gap[edge] <= MIN(80, span / 4) ? edge : -1;
}

/* The drop controller lives on the page body. GTK keeps its own notebook
 * controller for regular reordering and moving to another tab strip. */
static void show_edge(GtkWidget *view, int edge)
{
    const char *names[] = {"drop-left", "drop-right", "drop-above", "drop-below"};
    for (int i = split_left; i <= split_below; ++i) {
        if (edge == i) {
            gtk_widget_add_css_class(view, names[i]);
        } else {
            gtk_widget_remove_css_class(view, names[i]);
        }
    }
}

static struct page *dragged_page(struct page *target, const GValue *value, int *anchor)
{
    if (!value || !G_VALUE_HOLDS(value, GTK_TYPE_NOTEBOOK_PAGE)) {
        return NULL;
    }
    GtkNotebookPage *tab = g_value_get_object(value);
    GtkWidget *view = tab ? gtk_notebook_page_get_child(tab) : NULL;
    struct page *moving = view ? g_object_get_data(G_OBJECT(view), "page") : NULL;
    if (!moving || moving->desk != target->desk || !gtk_widget_get_root(view)) {
        return NULL;
    }
    GtkWidget *book = gtk_widget_get_ancestor(target->box, GTK_TYPE_NOTEBOOK);
    GtkWidget *from = gtk_widget_get_ancestor(view, GTK_TYPE_NOTEBOOK);
    if (!book || !from || (from == book && gtk_notebook_get_n_pages(GTK_NOTEBOOK(book)) < 2)) {
        return NULL;
    }
    *anchor = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(book), "group"));
    return target->desk->floating[*anchor] ? NULL : moving;
}

static GdkDragAction dock_motion(GtkDropTarget *drop, double x, double y, gpointer data)
{
    struct page *p = data;
    int anchor;
    int edge =
        dragged_page(p, gtk_drop_target_get_value(drop), &anchor) ? edge_at(p->box, x, y) : -1;
    show_edge(p->box, edge);
    return edge >= 0 ? GDK_ACTION_MOVE : 0;
}

static void dock_leave(GtkDropTarget *drop, gpointer data)
{
    (void)drop;
    struct page *p = data;
    show_edge(p->box, -1);
}

static gboolean dock_drop(GtkDropTarget *drop, const GValue *value, double x, double y,
                          gpointer data)
{
    struct page *p = data;
    dock_leave(drop, p);
    int anchor;
    struct page *moving = dragged_page(p, value, &anchor);
    int edge = edge_at(p->box, x, y);
    return moving && edge >= 0 && split_at(p->desk, anchor, edge, moving);
}

static void watch_edges(struct page *p)
{
    GtkDropTarget *drop = gtk_drop_target_new(GTK_TYPE_NOTEBOOK_PAGE, GDK_ACTION_MOVE);
    gtk_drop_target_set_preload(drop, TRUE);
    g_signal_connect(drop, "motion", G_CALLBACK(dock_motion), p);
    g_signal_connect(drop, "leave", G_CALLBACK(dock_leave), p);
    g_signal_connect(drop, "drop", G_CALLBACK(dock_drop), p);
    gtk_widget_add_controller(p->box, GTK_EVENT_CONTROLLER(drop));
}

/* Keep commands reachable even when the natural width of the strip exceeds
 * its pane. Focus navigation also scrolls the focused control into view. */
static GtkWidget *command_strip(GtkWidget *parent, int spacing)
{
    GtkWidget *frame = stretch(put(parent, cc_scrolled_window_new(), NULL));
    GtkWidget *viewport = gtk_viewport_new(NULL, NULL);
    GtkWidget *bar = row(NULL, spacing);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(frame), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(frame), TRUE);
    gtk_scrollable_set_hscroll_policy(GTK_SCROLLABLE(viewport), GTK_SCROLL_NATURAL);
    gtk_viewport_set_scroll_to_focus(GTK_VIEWPORT(viewport), TRUE);
    gtk_viewport_set_child(GTK_VIEWPORT(viewport), bar);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(frame), viewport);
    g_object_bind_property(bar, "visible", frame, "visible", G_BINDING_SYNC_CREATE);
    return bar;
}

static void size_title(GtkWidget *label_widget, guint scale)
{
    GtkLabel *text = GTK_LABEL(label_widget);
    int chars = (int)g_utf8_strlen(gtk_label_get_text(text), -1) + 2;
    int limit = CLAMP(3000 / (int)MAX(scale, 50), 8, 26);
    gtk_label_set_width_chars(text, CLAMP(chars, 8, limit));
}

static void rescale_workspace(struct desk *d)
{
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *page = gtk_notebook_get_nth_page(book, j);
            GtkWidget *tab = gtk_notebook_get_tab_label(book, page);
            size_title(gtk_widget_get_first_child(tab), d->scale);
        }
    }
    cc_scale_columns(d);
}

static struct page *new_tab(struct desk *d, enum view type, const char *id, int pane)
{
    GtkNotebook *book = GTK_NOTEBOOK(d->books[pane]);
    struct page *p = g_new0(struct page, 1);
    p->layout_serial = ++d->layout_serial;
    p->desk = d;
    p->omit = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    p->type = type;
    p->marks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    p->back = g_ptr_array_new_with_free_func(g_free);
    p->forward = g_ptr_array_new_with_free_func(g_free);
    p->box = column(NULL, 0);
    p->content = column(NULL, 10);
    p->header = command_strip(p->box, 6);
    gtk_widget_add_css_class(p->header, "band");
    gtk_widget_add_css_class(p->content, "pad");
    p->scroller = scroll(p->box, p->content);
    if (type == files || type == search || type == output || type == originals ||
        type == folder_compare || type == archive || type == file_details || type == preview) {
        cc_file_scroll(p->scroller);
    } else if (type == appearance_view || type == usage || type == commands) {
        gtk_widget_add_css_class(p->scroller, "scroll-shell");
    }
    p->review = command_strip(p->box, 6);
    gtk_widget_add_css_class(p->review, "band");
    gtk_widget_set_visible(p->review, FALSE);
    p->actions = command_strip(p->box, 8);
    replace(&p->id, id);
    replace(&p->path, "");
    g_object_set_data_full(G_OBJECT(p->box), "page", p, free_page);
    watch_edges(p);
    GtkWidget *tab = row(NULL, 3);
    char **s = lookup(d, id);
    char **pending_args = cc_running_scan(p);
    const char *name = s ? s[label] : pending_args ? pending_args[5] : NULL;
    g_autofree char *title =
        name ? g_strdup_printf("%s   /   %s", name, titles[type]) : g_strdup(titles[type]);
    GtkWidget *title_w = caption(tab, NULL, "%s", title);
    size_title(title_w, d->scale);
    GtkWidget *move = action(tab, "", "tab-action", G_CALLBACK(move_tab), p);
    gtk_button_set_child(GTK_BUTTON(move), cc_icon("go-next-symbolic"));
    gtk_widget_set_visible(move, *d->project != 0);
    cc_shortcut_hint(d, move, "Move to the next group", "Ctrl+M", CC_HINT_TOOLTIP);
    GtkWidget *close = action(tab, "", "tab-action", G_CALLBACK(close_tab), p);
    gtk_button_set_child(GTK_BUTTON(close), cc_icon("window-close-symbolic"));
    cc_shortcut_hint(d, close, "Close tab", "Ctrl+W", CC_HINT_TOOLTIP);
    int n = gtk_notebook_append_page(book, p->box, tab);
    gtk_notebook_set_tab_reorderable(book, p->box, TRUE);
    gtk_notebook_set_tab_detachable(book, p->box, TRUE);
    gtk_notebook_set_current_page(book, n);
    d->active = pane;
    show_group(d, pane);
    return p;
}

void cc_open_beside(struct desk *d, enum view type, const char *id)
{
    if (!lookup(d, id)) {
        message(d, "Locate the catalog to open this view.");
        return;
    }
    remember_layout(d);
    int target = d->active == side_group ? main_group : side_group;
    struct page *p = new_tab(d, type, id, target);
    render(p);
    finish_layout(d);
}

static int automatic_group(struct desk *d, int preferred)
{
    if (!d->locked[preferred])
        return preferred;
    /* A follow-up preview should leave the source visible when possible. */
    for (int i = 0; i < d->n_groups; ++i)
        if ((i < base_groups || current(d, i)) && !d->locked[i] &&
            (preferred != lower_group || i != d->active))
            return i;
    return d->active;
}

/* GTK keeps the old position while one side is empty. On a smaller
 * display the divider may no longer fit, hiding the first Details tab.
 * Preserve in-range positions, including a fully collapsed pane. */
static void fit_empty_inspector(struct desk *d, int group)
{
    GtkWidget *dock = d->docks[group];
    GtkWidget *parent = gtk_widget_get_parent(dock);
    if (current(d, group) || d->floating[group] || !GTK_IS_PANED(parent) ||
        gtk_paned_get_end_child(GTK_PANED(parent)) != dock) {
        return;
    }
    GtkPaned *pane = GTK_PANED(parent);
    int span = split_span(parent);
    if (span > (int)d->grip && gtk_paned_get_position(pane) > span - (int)d->grip) {
        gtk_paned_set_position(pane, span / 2);
    }
}

/* A pinned preview belongs to its own path. It must not swallow a request
 * to update a follower in another group or change the selection on restore. */
static struct page *inspector(struct desk *d, enum view type, gboolean explicit_focus)
{
    struct page *held = NULL, *follower = NULL;
    int group = -1;
    for (int i = 0; i < d->n_groups; ++i) {
        struct page *p = current(d, i);
        if (!p || p->type != type)
            continue;
        if (p->pinned) {
            held = p;
            continue;
        }
        render(p);
        if (!follower || i == lower_group || i == d->active) {
            follower = p;
            group = i;
        }
    }
    if (follower) {
        if (explicit_focus) {
            d->active = group;
            show_group(d, group);
        }
        return follower;
    }
    if (type == file_details && !explicit_focus) {
        /* Follow hidden Details panels in place without stealing focus. */
        for (int i = 0; i < d->n_groups; ++i) {
            GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
            for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
                GtkWidget *w = gtk_notebook_get_nth_page(book, j);
                struct page *p = g_object_get_data(G_OBJECT(w), "page");
                if (p->type == file_details && !p->pinned) {
                    render(p);
                    follower = p;
                }
            }
        }
        return follower;
    }
    for (int i = 0; i < d->n_groups; ++i) {
        struct page *visible = current(d, i);
        if (d->locked[i] || (!explicit_focus && i == d->active) ||
            (visible && (visible->type == preview || visible->type == file_details) &&
             visible->pinned))
            continue;
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (p->type != type || p->pinned)
                continue;
            gtk_notebook_set_current_page(book, j);
            d->active = i;
            show_group(d, i);
            render(p);
            return p;
        }
    }
    /* Browsing alone leaves existing pins on screen. F3 explicitly asks for
     * a following view, preferably without covering the pinned original. */
    if (held && !explicit_focus)
        return held;
    group = automatic_group(d, lower_group);
    struct page *visible = current(d, group);
    if (visible && (held || visible->type == preview || visible->type == file_details))
        for (int i = 0; i < base_groups; ++i)
            if (!d->locked[i] && !current(d, i)) {
                group = i;
                break;
            }
    fit_empty_inspector(d, group);
    follower = new_tab(d, type, NULL, group);
    render(follower);
    return follower;
}

static struct page *inspect_from(struct desk *d, enum view type, gboolean explicit_focus)
{
    struct page *owner = current(d, d->active);
    guint64 serial = !owner ? 0
                     : owner->type == preview || owner->type == file_details ? owner->action_owner
                     : owner->layout_serial;
    struct page *view = inspector(d, type, explicit_focus);
    if (view && serial && !view->pinned) {
        view->action_owner = serial;
    }
    return view;
}

struct page *show_preview(struct desk *d, gboolean explicit_focus)
{
    return inspect_from(d, preview, explicit_focus);
}

struct page *show_details(struct desk *d, gboolean explicit_focus)
{
    return inspect_from(d, file_details, explicit_focus);
}

struct page *cc_new_tab(struct desk *d, enum view type, const char *id, int pane)
{
    return new_tab(d, type, id, automatic_group(d, pane));
}

struct page *show(struct desk *d, enum view type, const char *id, int pane)
{
    if (type == preview) {
        return show_preview(d, FALSE);
    }
    if (type == file_details) {
        return show_details(d, TRUE);
    }
    for (int i = 0; i < d->n_groups; i++) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); j++) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (type == statistics || (type == usage && p->pinned) ||
                (p->tab_pinned && (type == files || type == search || type == usage))) {
                continue;
            }
            if (p->type == type && !g_strcmp0(p->id, id ? id : "")) {
                gtk_notebook_set_current_page(book, j);
                d->active = i;
                show_group(d, i);
                return p;
            }
        }
    }
    struct page *p = new_tab(d, type, id, automatic_group(d, pane));
    /* rank_folder supplies the selected subtree before the first full merge. */
    if (type != folder_compare && type != commands && !utility_tab(type))
        render(p);
    return p;
}

/* A repeated focus request may target a control already holding GTK focus.
 * Resolve the live notebook even when no switch-page or focus-enter fires. */
gboolean cc_activate_tab(struct page *p)
{
    GtkWidget *owner = gtk_widget_get_ancestor(p->box, GTK_TYPE_NOTEBOOK);
    if (!owner || !gtk_widget_get_root(owner))
        return FALSE;
    struct desk *d = p->desk;
    int group = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(owner), "group"));
    if (group < 0 || group >= d->n_groups || d->books[group] != owner)
        return FALSE;
    int index = gtk_notebook_page_num(GTK_NOTEBOOK(owner), p->box);
    if (index < 0)
        return FALSE;
    gtk_notebook_set_current_page(GTK_NOTEBOOK(owner), index);
    d->active = group;
    p->visit_order = ++d->last_visit;
    show_group(d, group);
    return TRUE;
}

/* Look up the live tab instead of storing a widget pointer in the action
 * list. A tab can be moved, closed or replaced while Actions is visible. */
struct page *cc_subject(struct page *owner, gboolean focus)
{
    struct desk *d = owner->desk;
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (p && p->type != commands && p->layout_serial == owner->action_owner) {
                if (focus) {
                    if (!cc_activate_tab(p))
                        return NULL;
                    gtk_widget_grab_focus(GTK_WIDGET(book));
                }
                return p;
            }
        }
    }
    return NULL;
}

static void palette_for(struct desk *d, gboolean typed, const char *explorer_id)
{
    struct page *subject = current(d, d->active);
    guint64 serial = !subject ? 0 : subject->type == commands ? subject->action_owner
                                                              : subject->layout_serial;
    /* A palette can be reopened in the other mode. Keep the Explorer
     * subject separate from the tab to return to on Escape. */
    if (!explorer_id && subject && subject->type == commands)
        explorer_id = g_object_get_data(G_OBJECT(subject->box), "explorer-source");
    g_autofree char *source = g_strdup(explorer_id);
    struct page *p = show(d, commands, NULL, main_group);
    p->action_owner = serial;
    g_object_set_data_full(G_OBJECT(p->box), "explorer-source", g_steal_pointer(&source), g_free);
    g_object_set_data(G_OBJECT(p->box), "typed", GINT_TO_POINTER(typed));
    render(p);
}

void cc_palette(struct desk *d, gboolean typed)
{
    palette_for(d, typed, NULL);
}

void go(GtkWidget *button, gpointer context)
{
    enum view type = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "type"));
    char *id = g_object_get_data(G_OBJECT(button), "id");
    if (type == commands) {
        cc_palette(context, FALSE);
        return;
    }
    show(context, type, id, (type == output || type == statistics) ? side_group : main_group);
}

GtkWidget *link_view(GtkWidget *parent, struct desk *d, enum view type, const char *id,
                     const char *title, const char *style)
{
    GtkWidget *b = action(parent, title, style, G_CALLBACK(go), d);
    if (g_utf8_strlen(title, -1) == 1)
        cc_control_name(b, titles[type]);
    g_object_set_data(G_OBJECT(b), "type", GINT_TO_POINTER(type));
    g_object_set_data_full(G_OBJECT(b), "id", g_strdup(id), g_free);
    return b;
}

/* File and Appearance share the usual docking and keyboard machinery.
 * They are singletons and their uncommitted form values are session-local. */
struct page *cc_file_tab(struct desk *d)
{
    struct page *origin = current(d, d->active);
    struct page *p = show(d, file_menu_view, NULL, main_group);
    if (origin != p)
        p->action_owner = origin ? origin->layout_serial : 0;
    return p;
}

struct page *cc_settings_tab(struct desk *d)
{
    gboolean from_home = gtk_widget_get_visible(d->home);
    if (d->restoring || d->closing || (from_home && !gtk_widget_is_sensitive(d->home)))
        return NULL;
    if (from_home) {
        gtk_widget_set_visible(d->home, FALSE);
        gtk_widget_set_visible(d->tree_scroll, FALSE);
        gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "rail"), FALSE);
        gtk_widget_set_visible(d->workspace, TRUE);
    }
    struct page *origin = current(d, d->active);
    struct page *p = show(d, appearance_view, NULL, main_group);
    if (origin != p)
        p->action_owner = origin ? origin->layout_serial : 0;
    if (from_home)
        g_object_set_data(G_OBJECT(p->box), "from-home", GINT_TO_POINTER(1));
    return p;
}

void cc_close_settings(struct page *p)
{
    struct desk *d = p->desk;
    GtkNotebook *book = GTK_NOTEBOOK(gtk_widget_get_ancestor(p->box, GTK_TYPE_NOTEBOOK));
    if (!book)
        return;
    gboolean home = g_object_get_data(G_OBJECT(p->box), "from-home") != NULL;
    leave_utility(p);
    cc_appearance_closed(p);
    gtk_notebook_remove_page(book, gtk_notebook_page_num(book, p->box));
    if (home) {
        gtk_widget_set_visible(d->workspace, FALSE);
        gtk_widget_set_visible(d->home, TRUE);
        gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "view-owner"), FALSE);
    }
}

void render(struct page *p)
{
    if (p->type == appearance_view)
        return;
    if (p->type == file_menu_view) {
        cc_file_page(p);
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "deferred-view", NULL);
    struct desk *d = p->desk;
    stop_directory(p);
    g_object_set_data(G_OBJECT(p->header), "rows-window", NULL);
    if (p->type == usage) {
        g_object_set_data(G_OBJECT(p->content), "usage-scroll", NULL);
        g_object_set_data(G_OBJECT(p->content), "usage-canvas", NULL);
        g_object_set_data(G_OBJECT(p->content), "usage-index", NULL);
    }
    cc_column_strip(p->scroller, NULL, 0);
    if (p->type == jobs || p->type == curation || p->type == integrity ||
        p->type == scan || p->type == analysis)
        cc_panel_scroll(p->scroller);
    p->stop = p->job_label = p->activity_text = p->log_filter = NULL;
    if (p->type == archive)
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    if (p->type == preview || p->type == archive)
        g_object_set_data(G_OBJECT(p->box), "preview-panel", NULL);
    clear_box(p->content);
    clear_box(p->header);
    clear_box(p->actions);
    clear_box(p->review);
    gtk_widget_set_visible(p->review, FALSE);
    p->table = p->headings = p->summary = p->apply = NULL;
    p->impact_pending = p->impact_valid = FALSE;
    p->serial++;
    p->entry = NULL;
    char **s = lookup(d, p->id);
    if (p->type == files) {
        const char *token = s && g_strv_length(s) > publication_token ? s[publication_token] : "";
        if (g_strcmp0(token, p->publication)) {
            if (g_hash_table_size(p->marks)) {
                g_hash_table_remove_all(p->marks);
                g_clear_pointer(&p->batch_dest, g_free);
                message(d, "Source catalog changed. Review the files before marking them again.");
            }
            replace(&p->publication, token);
        }
    }
    if (*p->id && !s && !(p->type == scan && *p->id == '~')) {
        caption(p->content, "gold", "Source unavailable. Attach its catalog to continue.");
        return;
    }
    switch (p->type) {
    case overview:
    case compare:
    case capacity:
    case usage:
        dashboard(p);
        break;
    case scan:
    case source_details:
    case add_source:
        edit_source(p);
        break;
    case files:
    case preview:
    case file_details:
    case search:
        browse(p);
        break;
    case originals:
        originals_page(p);
        break;
    case integrity:
        integrity_page(p);
        break;
    case folder_compare:
        folder_comparison(p);
        break;
    case curation:
        decisions_page(p);
        break;
    case statistics:
        cc_statistics_page(p);
        break;
    case commands:
        hotkeys(p);
        break;
    default:
        transfer(p);
    }
    if (current(d, d->active) == p) {
        highlight_source(d, p);
    }
}

static void explorer_item(GtkWidget *box, struct desk *d, enum view type, const char *title,
                          const char *icon)
{
    GtkWidget *button = link_view(box, d, type, NULL, title, NULL);
    cc_button_icon(button, icon);
}

static void explorer(struct desk *d)
{
    GtkWidget *box = d->tree;
    g_hash_table_remove_all(d->stats);
    clear_box(box);
    caption(box, "small", "PROJECT EXPLORER");
    caption(box, "strong", "%s", d->name);
    explorer_item(box, d, overview, "Overview", "view-grid-symbolic");
    explorer_item(box, d, statistics, "Statistics", "cc-statistics");
    explorer_item(box, d, search, "All content", "system-search-symbolic");
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    GtkWidget *line = row(box, 0);
    stretch(caption(line, "small", "SOURCES  %u", d->sources->len));
    cc_statistics_units(d, line);
    GtkWidget *add = link_view(line, d, add_source, NULL, "", "branch");
    gtk_button_set_child(GTK_BUTTON(add), cc_icon("list-add-symbolic"));
    cc_control_name(add, "Add source");
    cc_scan_rows(d);
    for (guint i = 0; i < d->sources->len; ++i)
        cc_source_row(d, g_ptr_array_index(d->sources, i), i);
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    explorer_item(box, d, compare, "Compare", "cc-compare");
    explorer_item(box, d, analysis, "Analysis", "system-run-symbolic");
    explorer_item(box, d, curation, "Project decisions", "cc-decisions");
    explorer_item(box, d, capacity, "Capacity Planner", "cc-capacity");
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    explorer_item(box, d, output, "Virtual output", "folder-symbolic");
    explorer_item(box, d, jobs, "Copy jobs", "edit-copy-symbolic");
    explorer_item(box, d, archive, "Physical archive", "drive-harddisk-symbolic");
    explorer_item(box, d, integrity, "Integrity", "security-high-symbolic");
    explorer_item(box, d, usage, "Disk Usage", "cc-usage");
    explorer_item(box, d, curation, "Collections and tags", "cc-tags");
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    explorer_item(box, d, add_source, "Add source", "list-add-symbolic");
}

static void open_attention(GtkWidget *button, gpointer data)
{
    const char *id = g_object_get_data(G_OBJECT(button), "id");
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    show(data, scan, id, main_group);
}

/* Allow the text in the two status menus to contract like the other
 * labels. Keep the complete value on the control for keyboard and AT use. */
static void status_amount(GtkMenuButton *button, const char *text, const char *description)
{
    GtkWidget *value = gtk_menu_button_get_child(button);
    if (!value) {
        value = caption(NULL, NULL, "%s", "");
        gtk_label_set_single_line_mode(GTK_LABEL(value), TRUE);
        gtk_menu_button_set_child(button, value);
        gtk_menu_button_set_always_show_arrow(button, TRUE);
    }
    gtk_label_set_text(GTK_LABEL(value), text);
    g_autofree char *full = g_strdup_printf("%s    /    %s", text, description);
    gtk_widget_set_tooltip_text(GTK_WIDGET(button), full);
    cc_control_name(GTK_WIDGET(button), full);
}

static void source_attention(struct desk *d)
{
    GtkWidget *button = g_object_get_data(G_OBJECT(d->window), "attention");
    GtkWidget *list = column(NULL, 4);
    guint count = 0;
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        guint n = g_strv_length(s);
        const char *partial = n > partial_metadata ? s[partial_metadata] : "0";
        const char *reason = NULL;
        if (s[field_count] && !strcmp(s[field_count], "missing")) {
            reason = "Locate catalog";
        } else if (n > binding_state &&
                   (binding_conflict(s) || !strcmp(s[binding_state], "ambiguous") ||
                    !strcmp(s[binding_state], "inaccessible") ||
                    !strcmp(s[binding_state], "missing"))) {
            reason = connection_label(s);
        } else if (s[field_count] && !strcmp(s[field_count], "changed")) {
            reason = "Catalog changed";
        } else if (n > scan_timestamp && !strcmp(s[scan_timestamp], "0")) {
            reason = "Scan required";
        } else if (strcmp(s[pending], "0")) {
            reason = "Retry files";
        } else if (strcmp(partial, "0")) {
            reason = "Review metadata";
        }
        if (!reason) {
            continue;
        }
        ++count;
        g_autofree char *title =
            g_strdup_printf("%s    /    %s    /    %.8s", s[label], reason, s[uuid]);
        GtkWidget *link = action(list, title, "link", G_CALLBACK(open_attention), d);
        g_object_set_data_full(G_OBJECT(link), "id", g_strdup(s[uuid]), g_free);
        if (strcmp(s[pending], "0")) {
            caption(list, "gold", "%s unverified files%s", s[pending],
                    *s[root] ? "" : "    /    Offline");
        }
        if (strcmp(partial, "0")) {
            caption(list, "gold", "%s incomplete metadata records%s", partial,
                    *s[root] || strcmp(s[pending], "0") ? "" : "    /    Offline");
        }
    }
    GtkWidget *popover = gtk_popover_new();
    GtkWidget *box = column(NULL, 6);
    caption(box, "strong", "Sources needing attention");
    GtkWidget *view = scroll(box, list);
    gtk_widget_set_size_request(view, 360, MIN(320, MAX(70, (int)count * 65)));
    cc_menu_content(popover, box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), popover);
    g_autofree char *title = g_strdup_printf("Attention    %u", count);
    status_amount(GTK_MENU_BUTTON(button), title, "Sources needing attention");
    gtk_widget_set_visible(button, count > 0);
}

static void opening_failed(struct desk *d, const char *error)
{
    d->restoring = FALSE;
    g_object_set_data(G_OBJECT(d->home), "--source", NULL);
    g_object_set_data(G_OBJECT(d->home), "--catalog", NULL);
    GtkWidget *warning = g_object_get_data(G_OBJECT(d->home), "form-status");
    if (gtk_widget_get_visible(d->home) && warning) {
        gtk_widget_set_sensitive(d->home, TRUE);
        g_autofree char *text = g_utf8_make_valid(error ? error : "Cannot open the project.", -1);
        gtk_label_set_text(GTK_LABEL(warning), text);
    } else {
        home_screen(d);
    }
    replace(&d->project, "");
}

static void storage_menu(GtkWidget *popover, gpointer data)
{
    struct desk *d = data;
    GtkWidget *box = column(NULL, 5);
    caption(box, "strong", "Project storage    /    %s", d->name);
    if (d->project_bytes) {
        g_autofree char *size = g_format_size_full(d->project_bytes, G_FORMAT_SIZE_IEC_UNITS);
        caption(box, "mono", "Project file    %s    /    %" G_GUINT64_FORMAT " bytes", size,
                d->project_bytes);
    } else {
        caption(box, "gold", "Project file size unavailable");
    }
    caption(box, "mono", "Planned payload    %" G_GUINT64_FORMAT " bytes", d->planned);
    caption(box, "small", "CATALOG FILES    /    %u linked", d->sources->len);
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        const char *bytes = s[catalog_size];
        if (g_ascii_strtoull(bytes, NULL, 10)) {
            g_autofree char *size = size_text(bytes);
            caption(box, "mono", "%s    %s    /    %s bytes", s[label], size, bytes);
        } else {
            caption(box, "gold", "%s    Size unavailable", s[label]);
        }
        g_autofree char *path = cc_display_path(s[catalog]);
        caption(box, "sub", "%s", path);
    }
    caption(box, "sub", "Check the destination in Copy jobs for free space and ledger growth.");
    cc_menu_content(popover, box);
}

static void storage_totals(struct desk *d)
{
    guint64 total = 0;
    guint missing = 0;
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        guint64 bytes = g_ascii_strtoull(s[catalog_size], NULL, 10);
        if (!bytes || bytes > G_MAXUINT64 - total) {
            missing++;
        } else {
            total += bytes;
        }
    }
    GtkMenuButton *button = g_object_get_data(G_OBJECT(d->window), "storage");
    g_autofree char *amount = g_format_size_full(total, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *text = g_strdup_printf("Index %s%s", amount, missing ? " + unknown" : "");
    status_amount(button, text, "Project and catalog sizes    Ctrl+Alt+I");
    if (gtk_widget_get_visible(GTK_WIDGET(gtk_menu_button_get_popover(button)))) {
        storage_menu(GTK_WIDGET(gtk_menu_button_get_popover(button)), d);
    }
}

/* Older widgets still use display strings. Only the desktop performs this
 * conversion. Raw paths never pass through an escaped text protocol. */
static void apply_sources(struct desk *d, const struct cc_status *state)
{
    g_ptr_array_set_size(d->sources, 0);
    d->unavailable = FALSE;
    for (size_t i = 0; i < state->count; i++) {
        const struct cc_source_status *src = &state->sources[i];
        char **s = g_new0(char *, overlapping_root + 2);
        s[kind] = g_strdup("source");
        s[uuid] = g_strdup(src->uuid);
        s[label] = g_strdup(src->label);
        s[root] = g_strdup(src->live);
        s[catalog] = g_strdup(src->file);
        s[n_files] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->files);
        s[groups] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->groups);
        s[logical] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->logical);
        s[distinct] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->distinct);
        s[pending] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->pending);
        s[catalog_size] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->bytes);
        s[note] = g_strdup(src->note);
        s[n_dirs] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->dirs);
        s[field_count] = g_strdup(src->missing ? "missing" : src->changed ? "changed" : "current");
        if (src->missing) {
            d->unavailable = TRUE;
            g_ptr_array_add(d->sources, s);
            continue;
        }
        s[scan_timestamp] = g_strdup_printf("%" G_GINT64_FORMAT, (gint64)src->scanned);
        s[empty_files] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->empty);
#ifdef G_OS_UNIX
        s[binding_state] = g_strdup(cc_connection_name(src->connection));
#else
        s[binding_state] = g_strdup("offline");
#endif
        s[expected_volume] = g_strdup(src->expected.volume);
        s[observed_volume] = g_strdup(src->observed.volume);
        s[bound_path] = g_strdup(src->saved);
        s[publication_token] = g_strdup(src->token);
        s[original_root] = g_strdup(src->original);
        s[partial_metadata] = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)src->incomplete);
        s[saved_birth] = g_strdup_printf("%" G_GINT64_FORMAT, (gint64)src->expected.birth_ns);
        if (src->overlap) {
            const struct cc_source_status *other = state->sources + src->overlap - 1;
            s[overlapping_root] = g_strdup_printf(
                "Root overlaps %s (%.8s). These sources may share physical files.",
                other->label, other->uuid);
        }
        s[observed_birth] = g_strdup_printf("%" G_GINT64_FORMAT, (gint64)src->observed.birth_ns);
        g_ptr_array_add(d->sources, s);
    }
}

/* Only a successful detach followed by authoritative status closes source tabs.
 * Do not turn the discarded views into a layout undo across project revisions. */
static void finish_removal(struct desk *d)
{
    g_autofree char *id = g_object_steal_data(G_OBJECT(d->window), "removed-source");
    if (!id || d->restoring || lookup(d, id))
        return;
    g_hash_table_remove(d->expanded, id);
    if (!g_strcmp0(d->selected_id, id)) {
        replace(&d->selected_id, "");
        replace(&d->selected, "");
    }
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = gtk_notebook_get_n_pages(book); j-- > 0;) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *tab = g_object_get_data(G_OBJECT(w), "page");
            if (tab && !tab->tab_pinned && !tab->pinned && !g_strcmp0(tab->id, id)) {
                stop_directory(tab);
                ++tab->serial;
                gtk_notebook_remove_page(book, j);
            }
        }
    }
    if (!current(d, d->active))
        show(d, overview, NULL, main_group);
    message(d, "Source removed from this project. The catalog and original files are unchanged.");
}

static void status_done(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    gboolean again = d->loading == 2;
    d->loading = 0;
    if (again) {
        update_project(d);
        return;
    }
    (void)lines;
    const struct cc_status *state = d->status_reply;
    if (error || !state) {
        if (d->restoring)
            opening_failed(d, error ? error : "Could not read project status");
        return;
    }
    /* A closed view retained for undo belongs to its original revision. */
    forget_layout(d);
    replace(&d->name, state->name);
    memcpy(d->source_revision, state->revision, sizeof(d->source_revision));
    g_strlcpy(d->snapshot, state->snapshot, sizeof(d->snapshot));
    d->approved = state->approved;
    d->placements = state->placements;
    d->planned = state->planned;
    apply_sources(d, state);
    finish_removal(d);
    storage_totals(d);
    cc_review_synced(d);
    cc_remember_catalog_links(d);
    gtk_label_set_text(GTK_LABEL(d->project_title), d->name);
    g_autofree char *location = g_utf8_make_valid(d->project, -1);
    gtk_widget_set_tooltip_text(d->project_title, location);
    gtk_widget_set_visible(d->home, FALSE);
    gtk_widget_set_sensitive(d->home, TRUE);
    gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "rail"), TRUE);
    gtk_widget_set_visible(d->destination_hint, TRUE);
    gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "tools"), TRUE);
    /* Avoid measuring an empty notebook while its saved tabs are still
     * loading. The old view is already closed and the new one appears as
     * a single complete workspace in restored(). */
    gtk_widget_set_visible(d->workspace, !d->restoring);
    source_attention(d);
    if (d->restoring) {
        /* Source expansion, labels and display units come from the layout.
         * Build Explorer once when those settings are known. */
        load_diagnostics(d);
        g_file_set_contents(d->recent, d->project, -1, NULL);
        reload_layout(d);
        return;
    }
    explorer(d);
    for (int i = 0; i < d->n_groups; i++) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); j++) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *tab = g_object_get_data(G_OBJECT(w), "page");
            char **s = lookup(d, tab->id);
            if (s) {
                GtkWidget *tab_label = gtk_notebook_get_tab_label(book, tab->box);
                GtkWidget *title_w = gtk_widget_get_first_child(tab_label);
                g_autofree char *new_title =
                    g_strdup_printf("%s   /   %s", s[label], titles[tab->type]);
                g_autofree char *title_text = g_utf8_make_valid(new_title, -1);
                gtk_label_set_text(GTK_LABEL(title_w), title_text);
                size_title(title_w, d->scale);
                gtk_widget_set_tooltip_text(title_w, title_text);
            }
            if ((tab->type != add_source || d->new_id) &&
                (!g_object_get_data(G_OBJECT(w), "deferred-view") ||
                 g_hash_table_size(tab->marks)))
                render(tab);
        }
    }
    if (d->new_id && lookup(d, d->new_id)) {
        show(d, scan, d->new_id, main_group);
        g_clear_pointer(&d->new_id, g_free);
    }
}

void update_project(struct desk *d)
{
    if (!d->loading) {
        d->loading = 1;
        request(d, NULL, status_done, "status", d->project, NULL);
    } else
        d->loading = 2;
}

void changed(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
#ifdef G_OS_UNIX
    (void)lines;
    const char *id = d->status_reply ? d->status_reply->registered : NULL;
#else
    const char *id = lines ? lines[0] : NULL;
#endif
    if (!error && id && g_uuid_string_is_valid(id)) {
        replace(&d->new_id, id);
        g_hash_table_add(d->expanded, g_strdup(d->new_id));
    }
    if (!error || !d->restoring)
        update_project(d);
    else
        opening_failed(d, error);
}

/* Keep the same scroller, live folder requests and group tree when moving
 * the Explorer. Only the outer splitter changes child order. */
static void place_explorer(struct desk *d, gboolean right)
{
    if (d->explorer_right == right) {
        return;
    }
    GtkPaned *pane = GTK_PANED(d->panes[0]);
    GtkWidget *tree = g_object_ref(d->tree_scroll);
    GtkWidget *docks = g_object_ref(d->panes[2]);
    int width = gtk_widget_get_width(tree);
    int span = gtk_widget_get_width(d->panes[0]);
    if (width <= 0) {
        width = default_explorer_width;
    }
    gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    gtk_paned_set_start_child(pane, NULL);
    gtk_paned_set_end_child(pane, NULL);
    gtk_paned_set_start_child(pane, right ? docks : tree);
    gtk_paned_set_end_child(pane, right ? tree : docks);
    gtk_paned_set_resize_start_child(pane, right);
    gtk_paned_set_resize_end_child(pane, !right);
    gtk_paned_set_position(pane, right ? MAX(1, span - width) : width);
    d->explorer_right = right;
    g_object_unref(docks);
    g_object_unref(tree);
}

static void move_explorer(struct desk *d)
{
    remember_layout(d);
    place_explorer(d, !d->explorer_right);
    gtk_widget_set_visible(d->tree_scroll, TRUE);
    message(d, "Project Explorer moved. Use Undo layout change to move it back.");
}

static void close_views(struct desk *d)
{
    gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    for (int i = 1; i < d->n_groups; i++)
        reattach(d, i);
    for (int i = 0; i < d->n_groups; i++) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        /* Teardown selects adjacent pages as each old tab is removed.
         * Do not turn those transient selections into new catalog queries. */
        g_signal_handler_block(book, d->switch_handler[i]);
        while (gtk_notebook_get_n_pages(book)) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, -1);
            release_checked_target(g_object_get_data(G_OBJECT(w), "page"));
            gtk_notebook_remove_page(book, -1);
        }
        g_signal_handler_unblock(book, d->switch_handler[i]);
    }
}

void reset_tabs(struct desk *d)
{
    if (d->busy)
        return;
    d->generation++;
    cc_clear_scan_rows(d);
    g_object_set_data(G_OBJECT(d->window), "advance-position", NULL);
    gtk_widget_set_visible(d->workspace, FALSE);
    d->snapshot[0] = 0;
    g_object_set_data(G_OBJECT(d->home), "--source", NULL);
    g_object_set_data(G_OBJECT(d->home), "--catalog", NULL);
    gtk_popover_popdown(GTK_POPOVER(d->project_menu));
    gtk_popover_set_child(GTK_POPOVER(d->project_menu), NULL);
    forget_layout(d);
    for (int i = 0; i < d->n_groups; ++i)
        set_group_lock(d, i, FALSE);
    memset(d->monitor_restore, 0, sizeof(d->monitor_restore));
    release_project_cache();
    d->restoring = TRUE;
    d->loading = 0;
    g_hash_table_remove_all(d->expanded);
    g_string_truncate(d->log, 0);
    g_clear_pointer(&d->log_path, g_free);
    g_clear_pointer(&d->new_id, g_free);
    replace(&d->dest, "");
    cc_update_destination(d);
    replace(&d->target, "");
    replace(&d->selected, "");
    replace(&d->selected_id, "");
    g_hash_table_remove_all(d->layouts);
    g_hash_table_remove_all(d->searches);
    close_views(d);
    place_explorer(d, FALSE);
    gtk_widget_set_visible(d->tree_scroll, TRUE);
    restore_tree(d, base_groups, NULL);
}

void load_project(struct desk *d, const char *path)
{
    if (d->busy)
        return;
    reset_tabs(d);
    replace(&d->project, path);
    update_project(d);
}

/* Keep the outgoing workspace alive until its layout is saved and the
 * incoming project has actually been read. A regular file can still be a
 * damaged project, or a catalog picked by mistake. */
void cc_switch_project(struct desk *d, const char *path, const char *name, GtkWidget *warning)
{
    if (d->busy || d->loading || d->restoring || d->closing || d->next_project) {
        gtk_label_set_text(GTK_LABEL(warning), "Wait for the current operation to finish.");
        return;
    }
    if (cc_notes_pending(d))
        return;
    if (!strcmp(path, d->project)) {
        gtk_label_set_text(GTK_LABEL(warning), "This project is already open.");
        message(d, "This project is already open.");
        return;
    }
    replace(&d->next_project, path);
    g_object_set_data_full(G_OBJECT(d->window), "next-name", g_strdup(name), g_free);
    g_object_set_data_full(G_OBJECT(d->window), "switch-warning", g_object_ref(warning),
                           g_object_unref);
    d->restoring = TRUE;
    gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    gtk_widget_set_sensitive(d->body, FALSE);
    for (int i = 1; i < d->n_groups; ++i)
        if (d->floating[i]) {
            gtk_window_set_focus(GTK_WINDOW(d->floating[i]), NULL);
            gtk_widget_set_sensitive(d->floating[i], FALSE);
        }
    save_layout(d);
}

static void finish_switch(struct desk *d, const char *error)
{
    GtkWidget *warning = g_object_get_data(G_OBJECT(d->window), "switch-warning");
    g_autofree char *path = g_steal_pointer(&d->next_project);
    d->restoring = FALSE;
    gtk_widget_set_sensitive(d->body, TRUE);
    for (int i = 1; i < d->n_groups; ++i)
        if (d->floating[i])
            gtk_widget_set_sensitive(d->floating[i], TRUE);
    if (error) {
        gtk_label_set_text(GTK_LABEL(warning), error);
        message(d, error);
    }
    g_object_set_data(G_OBJECT(d->window), "switch-warning", NULL);
    g_object_set_data(G_OBJECT(d->window), "next-name", NULL);
    if (error)
        return;
    reset_tabs(d);
    replace(&d->project, path);
    if (*path) {
        status_done(d, NULL, NULL, NULL);
    } else {
        g_ptr_array_set_size(d->sources, 0);
        g_hash_table_remove_all(d->stats);
        clear_box(d->tree);
        d->approved = d->unavailable = d->restoring = FALSE;
        d->placements = d->planned = d->project_bytes = 0;
        cc_load_default_appearance(d);
        home_screen(d);
    }
}

static void switch_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    (void)lines;
    finish_switch(d, error ? error : d->status_reply ? NULL : "Could not read project status.");
}

static void read_next_project(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    (void)lines;
    if (error)
        finish_switch(d, error);
    else
        request(d, NULL, switch_ready, "status", d->next_project, NULL);
}

static void saved(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    (void)lines;
    if (!error && !d->closing) {
        storage_totals(d);
    }
    if (d->pending_name && !error) {
        if (d->pending_layout)
            g_hash_table_replace(d->layouts, g_strdup(d->pending_name),
                                 g_strdup(d->pending_layout));
        else
            g_hash_table_remove(d->layouts, d->pending_name);
    }
    g_clear_pointer(&d->pending_name, g_free);
    g_clear_pointer(&d->pending_layout, g_free);
    if (d->next_project) {
        const char *name = g_object_get_data(G_OBJECT(d->window), "next-name");
        if (error || !*d->next_project)
            finish_switch(d, error);
        else if (name)
            request(d, NULL, read_next_project, "init", d->next_project, name, NULL);
        else
            read_next_project(d, NULL, NULL, NULL);
    } else if (error) {
        d->closing = FALSE;
    } else if (d->closing)
        gtk_window_destroy(GTK_WINDOW(d->window));
    else if (!gtk_widget_get_visible(d->home))
        message(d, "Workspace saved");
}

static void save_comparison(GKeyFile *key, const char *section, const struct cc_compare_view *view)
{
    g_key_file_set_string(key, section, "comparison-pair", view->pair);
    g_key_file_set_string(key, section, "comparison-focus", view->focus);
    g_key_file_set_integer(key, section, "comparison-minimum", view->minimum);
    g_key_file_set_string(key, section, "comparison-row", view->anchor[0]);
    g_key_file_set_string(key, section, "comparison-column", view->anchor[1]);
}

static void restore_comparison(GKeyFile *key, const char *section, struct cc_compare_view *view)
{
    /* Never truncate a saved subject into a different, valid UUID. The
     * tab resolves subjects against checked catalogs on its first render. */
    g_autofree char *pair = g_key_file_get_string(key, section, "comparison-pair", NULL);
    if (pair && strlen(pair) < sizeof(view->pair))
        g_strlcpy(view->pair, pair, sizeof(view->pair));
    const char *names[] = {"comparison-focus", "comparison-row", "comparison-column"};
    char *ids[] = {view->focus, view->anchor[0], view->anchor[1]};
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
        g_autofree char *id = g_key_file_get_string(key, section, names[i], NULL);
        if (id && g_uuid_string_is_valid(id))
            g_strlcpy(ids[i], id, sizeof(view->focus));
    }
    int percent = g_key_file_get_integer(key, section, "comparison-minimum", NULL);
    view->minimum = percent >= 0 && percent <= 100 ? (guint)percent : 0;
}

/* Only the active session restores marks. Applying an old layout preset
 * must never revive a previously applied batch. Raw paths may contain any
 * byte except NUL, including line breaks and non-UTF-8 names. */
static void save_marks(GKeyFile *key, const char *section, const struct page *p)
{
    gboolean whole = g_object_get_data(G_OBJECT(p->box), "whole-match") != NULL;
    if (!p->publication || !*p->publication ||
        (!whole && !g_hash_table_size(p->marks) && !p->hidden_excluded))
        return;
    if (p->hidden_excluded)
        g_key_file_set_uint64(key, section, "hidden-excluded", p->hidden_excluded);
    g_key_file_set_string(key, section, "marked-catalog", p->publication);
    if (whole) {
        cc_whole_save(key, section, p);
        return;
    }
    if (!g_hash_table_size(p->marks))
        return;
    g_autoptr(GString) packed = g_string_new(NULL);
    GHashTableIter iter;
    gpointer path;
    g_hash_table_iter_init(&iter, p->marks);
    while (g_hash_table_iter_next(&iter, &path, NULL)) {
        g_string_append(packed, path);
        g_string_append_c(packed, 0);
    }
    g_autofree char *data = g_base64_encode((const guchar *)packed->str, packed->len);
    g_key_file_set_string(key, section, "marks", data);
    g_key_file_set_string(key, section, "marked-folder", p->batch_dest ? p->batch_dest : "");
}

static void restore_marks(GKeyFile *key, const char *section, struct page *p)
{
    char **s = lookup(p->desk, p->id);
    g_autofree char *token = g_key_file_get_string(key, section, "marked-catalog", NULL);
    gboolean aggregate = p->type == search || ((p->type == usage || p->type == statistics) && !*p->id);
    g_autofree char *multi = aggregate ? search_publication(p->desk) : NULL;
    const char *expected = multi                                       ? multi
                           : s && g_strv_length(s) > publication_token ? s[publication_token]
                                                                       : NULL;
    if (!token || !*token || g_strcmp0(token, expected)) {
        return;
    }
    if (cc_whole_restore(key, section, p)) {
        replace(&p->publication, token);
        return;
    }
    if (p->type == statistics && p->usage_scope == MARKS) {
        guint64 hidden = g_key_file_get_uint64(key, section, "hidden-excluded", NULL);
        if (hidden && hidden <= G_MAXUINT) {
            p->hidden_excluded = (guint)hidden;
            replace(&p->publication, token);
        }
    }
    g_autofree char *data = g_key_file_get_string(key, section, "marks", NULL);
    if (!data || !*data)
        return;
    gsize length = 0;
    g_autofree guchar *raw = g_base64_decode(data, &length);
    if (!length || raw[length - 1] || !raw[0])
        return;
    for (gsize i = 0; i < length;) {
        const char *path = (const char *)raw + i;
        if (!*path || (p->type == search && (strlen(path) < 38 || path[36] != ':'))) {
            g_hash_table_remove_all(p->marks);
            return;
        }
        g_hash_table_add(p->marks, g_strdup(path));
        i += strlen(path) + 1;
    }
    replace(&p->publication, token);
    p->batch_dest = g_key_file_get_string(key, section, "marked-folder", NULL);
    if (!p->batch_dest)
        p->batch_dest = g_strdup("");
}

static void window_size(struct desk *d, int *width, int *height)
{
    *width = gtk_widget_get_width(d->window);
    *height = gtk_widget_get_height(d->window);
    if (*width <= 0 || *height <= 0) {
        gtk_window_get_default_size(GTK_WINDOW(d->window), width, height);
    }
    *width = MAX(1, *width);
    *height = MAX(1, *height);
}

/* A persisted pixel offset belongs to one view. GTK initially allocates a
 * placeholder while a catalog request is in flight. Wait for data and a new
 * allocation, then clamp offsets to the current viewport once. */
static gboolean scroll_after_load(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    (void)clock;
    struct page *p = data;
    if (p->directory_request || g_object_get_data(G_OBJECT(p->box), "deferred-view") ||
        !gtk_widget_get_width(widget)) {
        return G_SOURCE_CONTINUE;
    }
    GtkScrolledWindow *scroller = GTK_SCROLLED_WINDOW(widget);
    GtkAdjustment *x = gtk_scrolled_window_get_hadjustment(scroller);
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(scroller);
    gboolean fits = gtk_adjustment_get_upper(x) - gtk_adjustment_get_page_size(x) >= p->scroll_x &&
                    gtk_adjustment_get_upper(y) - gtk_adjustment_get_page_size(y) >= p->scroll_y;
    if (!fits && p->scroll_tries++ < 15) {
        return G_SOURCE_CONTINUE;
    }
    gtk_adjustment_set_value(x, p->scroll_x);
    gtk_adjustment_set_value(y, p->scroll_y);
    p->scroll_x = p->scroll_y = 0;
    return G_SOURCE_REMOVE;
}

static void schedule_scroll(struct page *p, double x, double y)
{
    p->scroll_x = x > 0 && x < G_MAXINT ? x : 0;
    p->scroll_y = y > 0 && y < G_MAXINT ? y : 0;
    if (p->scroll_x || p->scroll_y) {
        p->scroll_tries = 0;
        gtk_widget_add_tick_callback(p->scroller, scroll_after_load, p, NULL);
    }
}

static double scroll_position(const struct page *p, gboolean horizontal)
{
    double pending_position = horizontal ? p->scroll_x : p->scroll_y;
    if (pending_position > 0) {
        return pending_position;
    }
    GtkScrolledWindow *scroller = GTK_SCROLLED_WINDOW(p->scroller);
    GtkAdjustment *adjustment = horizontal ? gtk_scrolled_window_get_hadjustment(scroller)
                                           : gtk_scrolled_window_get_vadjustment(scroller);
    return gtk_adjustment_get_value(adjustment);
}

/* A restored pane has no allocation until GTK lays out the new children.
 * Keep the same scaled extent used for its dividers so an immediate save
 * preserves their proportions. Use live dimensions as soon as available. */
static void remember_extent(GtkWidget *dock, double width, double height)
{
    int x = (int)CLAMP(width + 0.5, 0.0, (double)G_MAXINT);
    int y = (int)CLAMP(height + 0.5, 0.0, (double)G_MAXINT);
    g_object_set_data(G_OBJECT(dock), "layout-width", GINT_TO_POINTER(x));
    g_object_set_data(G_OBJECT(dock), "layout-height", GINT_TO_POINTER(y));
}

static void dock_size(GtkWidget *dock, int window_width, int window_height, int *width, int *height)
{
    *width = gtk_widget_get_width(dock);
    *height = gtk_widget_get_height(dock);
    if (*width > 0 && *height > 0) {
        remember_extent(dock, *width, *height);
        return;
    }
    int x = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(dock), "layout-width"));
    int y = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(dock), "layout-height"));
    *width = x > 0 && x <= window_width ? x : MAX(1, window_width);
    *height = y > 0 && y <= window_height ? y : MAX(1, window_height);
}

static GKeyFile *capture_layout(struct desk *d, gboolean session)
{
    GKeyFile *key = g_key_file_new();
    GtkWidget *tree = d->tree_scroll;
    g_key_file_set_boolean(key, "ui", "explorer-right", d->explorer_right);
    g_key_file_set_boolean(key, "ui", "tree-hidden", !gtk_widget_get_visible(tree));
    int width, height;
    window_size(d, &width, &height);
    g_key_file_set_integer(key, "ui", "window-width", width);
    g_key_file_set_integer(key, "ui", "window-height", height);
    int dock_width, dock_height;
    dock_size(d->panes[2], width, height, &dock_width, &dock_height);
    g_key_file_set_integer(key, "ui", "dock-width", dock_width);
    g_key_file_set_integer(key, "ui", "dock-height", dock_height);
    /* A close or a layout save can arrive during an unconfirmed live
     * preview. Persist the last accepted appearance until Apply. */
    save_appearance(d, key);
    if (session) {
        store_searches(d, key);
        if (d->target && *d->target) {
            g_autofree char *target = g_base64_encode((const guchar *)d->target, strlen(d->target));
            g_key_file_set_string(key, "ui", "target", target);
        }
    }
    g_key_file_set_boolean(key, "ui", "reversed", d->reversed);
    g_key_file_set_string(key, "ui", "dest", d->dest);
    if (d->selected_id && *d->selected_id && d->selected) {
        g_autofree char *selected =
            g_base64_encode((const guchar *)d->selected, strlen(d->selected));
        g_key_file_set_string(key, "ui", "selected-id", d->selected_id);
        g_key_file_set_string(key, "ui", "selected", selected);
    }
    if (d->tree)
        g_key_file_set_integer(
            key, "ui", "source-units",
            GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(d->tree), "source-units")));
    /* Restore the most recent work view when a temporary form owned focus. */
    struct page *active = current(d, d->active);
    gboolean transient = active && utility_tab(active->type);
    int restore_group = d->active;
    guint64 recent = 0;
    g_key_file_set_integer(key, "ui", "groups", d->n_groups);
    g_key_file_set_integer(key, "ui", "maximized", d->maximized + 1);
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        if (g_hash_table_contains(d->expanded, s[uuid]))
            g_key_file_set_boolean(key, "expanded", s[uuid], TRUE);
    }
    for (int i = 0; i < d->n_groups; i++) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        g_autofree char *group = g_strdup_printf("group%d", i);
        int n = gtk_notebook_get_n_pages(book);
        int count = 0, selected = -1;
        guint64 last = 0;
        struct page *shown = current(d, i);
        for (int j = 0; j < n; ++j) {
            GtkWidget *child = gtk_notebook_get_nth_page(book, j);
            struct page *page = g_object_get_data(G_OBJECT(child), "page");
            if (utility_tab(page->type))
                continue;
            if (transient && page->visit_order > recent) {
                recent = page->visit_order;
                restore_group = i;
            }
            if (page == shown || (shown && utility_tab(shown->type) &&
                                  (selected < 0 || page->visit_order > last))) {
                selected = count;
                last = page->visit_order;
            }
            ++count;
        }
        g_key_file_set_integer(key, group, "tabs", count);
        if (i >= base_groups) {
            g_key_file_set_integer(key, group, "anchor", d->branches[i].anchor);
            g_key_file_set_integer(key, group, "edge", d->branches[i].edge);
        }
        g_key_file_set_boolean(key, group, "locked", d->locked[i]);
        if (count && d->monitor_restore[i] && !d->floating[i]) {
            g_key_file_set_boolean(key, group, "floating", TRUE);
            g_key_file_set_integer(key, group, "displays", d->monitor_restore[i]);
            g_key_file_set_integer(key, group, "width", d->float_width[i]);
            g_key_file_set_integer(key, group, "height", d->float_height[i]);
        }
        if (count && d->floating[i]) {
            g_key_file_set_integer(key, group, "displays", monitor_count(d));
            g_key_file_set_boolean(key, group, "floating", TRUE);
            int w = gtk_widget_get_width(d->floating[i]);
            int h = gtk_widget_get_height(d->floating[i]);
            if (w <= 0 || h <= 0) {
                gtk_window_get_default_size(GTK_WINDOW(d->floating[i]), &w, &h);
            }
            g_key_file_set_integer(key, group, "width", w);
            g_key_file_set_integer(key, group, "height", h);
        }
        g_key_file_set_integer(key, group, "pos", gtk_paned_get_position(GTK_PANED(d->panes[i])));
        g_key_file_set_integer(key, group, "active", selected);
        int index = 0;
        for (int j = 0; j < n; j++) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (utility_tab(p->type))
                continue;
            g_autofree char *section = g_strdup_printf("tab%d.%d", i, index++);
            g_key_file_set_integer(key, section, "view", p->type);
            g_key_file_set_integer(key, section, "sort", p->sort_key);
            if (p->type == jobs) {
                g_key_file_set_integer(key, section, "log-level", p->activity_level);
                g_key_file_set_boolean(key, section, "log-paused", p->activity_paused);
            }
            if (p->type == files) {
                g_key_file_set_boolean(key, section, "advance", p->advance);
                g_key_file_set_boolean(key, section, "eligible-only",
                                       g_object_get_data(G_OBJECT(p->box), "pending-only") != NULL);
            }
            if (p->type == output)
                g_key_file_set_boolean(key, section, "output-details", p->output_details);
            if (p->type == compare)
                save_comparison(key, section, &p->comparison);
            if (p->type == usage || p->type == statistics) {
                g_key_file_set_integer(key, section, "usage-mode", p->usage_mode);
                g_key_file_set_integer(key, section, "usage-depth", p->usage_depth);
                g_key_file_set_integer(key, section, "usage-scope", p->usage_scope);
                g_key_file_set_integer(key, section, "measure", p->usage_measure);
                if (p->usage_query && *p->usage_query) {
                    g_key_file_set_string(key, section, "usage-query", p->usage_query);
                }
                g_key_file_set_integer(key, section, "usage-columns", p->usage_columns);
                g_key_file_set_integer(key, section, "usage-layout", p->usage_layout);
                g_key_file_set_boolean(key, section, "treemap", p->usage_treemap);
            }
            if (p->type == files || p->type == usage || p->type == statistics || p->type == search) {
                g_key_file_set_string(key, section, "filter",
                                      p->folder_filter ? p->folder_filter : "");
                g_key_file_set_boolean(key, section, "created", p->show_created);
                if (session)
                    save_marks(key, section, p);
            }
            g_key_file_set_integer_list(key, section, "widths", p->widths, G_N_ELEMENTS(p->widths));
            g_key_file_set_string(key, section, "id", p->id);
            g_key_file_set_uint64(key, section, "offset", p->offset);
            g_key_file_set_boolean(key, section, "pinned", p->pinned);
            g_key_file_set_boolean(key, section, "tab-pin", p->tab_pinned);
            g_key_file_set_double(key, section, "scroll-x", scroll_position(p, TRUE));
            g_key_file_set_double(key, section, "scroll-y", scroll_position(p, FALSE));
            if (p->type == preview || p->type == file_details) {
                g_key_file_set_integer(key, section, "media-position", p->media_position);
                g_key_file_set_boolean(key, section, "hex-view", p->hex_view);
                g_key_file_set_uint64(key, section, "byte-offset", p->byte_offset);
            }
            for (guint k = 0; k < d->sources->len; k++) {
                char **s = g_ptr_array_index(d->sources, k);
                if (g_hash_table_contains(p->omit, s[uuid]))
                    g_key_file_set_boolean(key, section, s[uuid], TRUE);
            }
            g_autofree char *path = g_base64_encode((const guchar *)p->path, strlen(p->path));
            g_key_file_set_string(key, section, "path", path);
            if (p->selection_id)
                g_key_file_set_string(key, section, "selection-id", p->selection_id);
            if (p->selection) {
                g_autofree char *sel =
                    g_base64_encode((const guchar *)p->selection, strlen(p->selection));
                g_key_file_set_string(key, section, "selection", sel);
            }
        }
    }
    g_key_file_set_integer(key, "ui", "active", restore_group);
    return key;
}

static void store_preset(GKeyFile *key, guint index, const char *name, const char *snapshot)
{
    g_autofree char *section = g_strdup_printf("preset%u", index);
    g_key_file_set_string(key, section, "name", name);
    g_key_file_set_string(key, section, "workspace", snapshot);
}

void save_layout(struct desk *d)
{
    g_autoptr(GKeyFile) key = capture_layout(d, TRUE);
    guint index = 0;
    g_autoptr(GList) names =
        g_list_sort(g_hash_table_get_keys(d->layouts), (GCompareFunc)g_strcmp0);
    for (GList *node = names; node; node = node->next) {
        if (g_strcmp0(node->data, d->pending_name))
            store_preset(key, index++, node->data, g_hash_table_lookup(d->layouts, node->data));
    }
    if (d->pending_name && d->pending_layout)
        store_preset(key, index++, d->pending_name, d->pending_layout);
    g_key_file_set_integer(key, "ui", "presets", index);
    g_autofree char *data = g_key_file_to_data(key, NULL, NULL);
    g_autofree char *encoded = g_base64_encode((guchar *)data, strlen(data));
    request(d, NULL, saved, "layout-save", d->project, encoded, NULL);
}

static char *layout_string(GKeyFile *key, const char *section, const char *field)
{
    g_autofree char *data = g_key_file_get_string(key, section, field, NULL);
    if (!data || !*data)
        return g_strdup("");
    gsize len = 0;
    g_autofree guchar *raw = g_base64_decode(data, &len);
    return len ? g_strndup((char *)raw, len) : g_strdup("");
}

static void reverse_groups(struct desk *d, gboolean reversed)
{
    if (reversed == d->reversed)
        return;
    gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    GtkPaned *pane = GTK_PANED(d->panes[1]);
    GtkWidget *a = g_object_ref(gtk_paned_get_start_child(pane));
    GtkWidget *b = g_object_ref(gtk_paned_get_end_child(pane));
    gtk_paned_set_start_child(pane, NULL);
    gtk_paned_set_end_child(pane, NULL);
    gtk_paned_set_start_child(pane, b);
    gtk_paned_set_end_child(pane, a);
    g_object_unref(a);
    g_object_unref(b);
    d->reversed = reversed;
}

/* One in-memory edit. Keep the actual notebook widgets, including local
 * selections and pending controls, instead of replaying project commands. */
struct layout_slot {
    GtkWidget *view, *title;
    int group, position;
    gboolean selected;
};

struct layout_change {
    GArray *slots;
    guint64 before, after;
    int n_groups, maximized;
    struct split_step branches[max_groups];
    int active, position[max_groups], width[max_groups], height[max_groups];
    gboolean floating[max_groups], locked[max_groups], reversed, tree_visible, explorer_right;
    GtkWidget *divider;
    GKeyFile *appearance;
    GHashTable *expanded;
};

/* A dismissed form must not come back with Undo. Keep the rest of the
 * last edit, including a divider drag performed during a theme preview. */
static void leave_utility(struct page *p)
{
    struct desk *d = p->desk;
    struct layout_change *history[] = {d->layout_undo, d->layout_probe};
    for (guint h = 0; h < G_N_ELEMENTS(history); ++h) {
        struct layout_change *edit = history[h];
        if (!edit)
            continue;
        for (guint i = 0; i < edit->slots->len; ++i) {
            struct layout_slot slot = g_array_index(edit->slots, struct layout_slot, i);
            if (slot.view == p->box) {
                g_object_unref(slot.title);
                g_object_unref(slot.view);
                g_array_remove_index(edit->slots, i);
                break;
            }
        }
    }
    if (current(d, d->active) == p)
        cc_subject(p, TRUE);
}

static void free_layout_change(struct layout_change *edit)
{
    for (guint i = 0; i < edit->slots->len; ++i) {
        struct layout_slot *slot = &g_array_index(edit->slots, struct layout_slot, i);
        g_object_unref(slot->title);
        g_object_unref(slot->view);
    }
    g_array_unref(edit->slots);
    g_clear_pointer(&edit->appearance, g_key_file_unref);
    g_clear_pointer(&edit->expanded, g_hash_table_unref);
    g_free(edit);
}

static void forget_layout(struct desk *d)
{
    g_clear_pointer(&d->layout_probe, free_layout_change);
    g_clear_pointer(&d->layout_undo, free_layout_change);
}

static struct layout_change *layout_before(struct desk *d)
{
    struct layout_change *edit = g_new0(struct layout_change, 1);
    edit->slots = g_array_new(FALSE, FALSE, sizeof(struct layout_slot));
    edit->active = d->active;
    edit->n_groups = d->n_groups;
    edit->maximized = d->maximized;
    memcpy(edit->branches, d->branches, sizeof(edit->branches));
    edit->reversed = d->reversed;
    edit->explorer_right = d->explorer_right;
    edit->tree_visible = gtk_widget_get_visible(d->tree_scroll);
    edit->before = edit->after = d->layout_serial;
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        edit->locked[i] = d->locked[i];
        edit->position[i] = gtk_paned_get_position(GTK_PANED(d->panes[i]));
        if (d->floating[i]) {
            edit->floating[i] = TRUE;
            edit->width[i] = gtk_widget_get_width(d->floating[i]);
            edit->height[i] = gtk_widget_get_height(d->floating[i]);
        }
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            GtkWidget *label_widget = gtk_notebook_get_tab_label(book, w);
            struct layout_slot slot = {g_object_ref(w), g_object_ref(label_widget), i, j,
                                       gtk_notebook_get_current_page(book) == j};
            g_array_append_val(edit->slots, slot);
        }
    }
    return edit;
}

static void remember_layout(struct desk *d)
{
    forget_layout(d);
    d->layout_undo = layout_before(d);
}

static void finish_layout(struct desk *d)
{
    if (d->layout_undo)
        d->layout_undo->after = d->layout_serial;
}

static void toggle_lock(struct desk *d, int index)
{
    int available = 0;
    for (int i = 0; i < d->n_groups; ++i)
        available += (i < base_groups || current(d, i)) && !d->locked[i];
    if (!d->locked[index] && available <= 1) {
        message(d, "Leave one group unlocked for new tabs. Unlock another group first.");
        return;
    }
    remember_layout(d);
    set_group_lock(d, index, !d->locked[index]);
    message(d, d->locked[index] ? "Group locked. Drag or move tabs here to place them explicitly."
                                : "Group unlocked for new tabs.");
}

static void lock_clicked(GtkWidget *button, gpointer data)
{
    int index = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "lock-group"));
    GtkWidget *menu = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    if (menu)
        gtk_popover_popdown(GTK_POPOVER(menu));
    toggle_lock(data, index);
}

static void set_group_lock(struct desk *d, int index, gboolean locked)
{
    if (d->locked[index] == locked)
        return;
    d->locked[index] = locked;
    GtkWidget *badge = NULL;
    if (locked) {
        badge = action(NULL, "Locked", "gold", G_CALLBACK(lock_clicked), d);
        cc_shortcut_hint(d, badge, "Unlock this group for new tabs", "Ctrl+Alt+G", CC_HINT_TOOLTIP);
        g_object_set_data(G_OBJECT(badge), "lock-group", GINT_TO_POINTER(index));
    }
    gtk_notebook_set_action_widget(GTK_NOTEBOOK(d->books[index]), badge, GTK_PACK_END);
}

/* A press is only a candidate. Commit it when GTK actually changes the
 * notebook order, completes a drop or moves the pressed separator. */
static void layout_press(GtkGestureClick *gesture, int count, double x, double y, gpointer data)
{
    struct desk *d = data;
    if (count != 1 || d->restoring)
        return;
    GtkWidget *owner = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    GtkWidget *hit = gtk_widget_pick(owner, x, y, GTK_PICK_DEFAULT);
    if (!hit)
        return;
    gboolean divider = GTK_IS_PANED(owner);
    if (divider) {
        GtkWidget *a = gtk_paned_get_start_child(GTK_PANED(owner));
        GtkWidget *b = gtk_paned_get_end_child(GTK_PANED(owner));
        if (hit == a || hit == b || gtk_widget_is_ancestor(hit, a) ||
            gtk_widget_is_ancestor(hit, b))
            return;
    } else {
        GtkNotebook *book = GTK_NOTEBOOK(owner);
        GtkWidget *view = gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book));
        if (view && (hit == view || gtk_widget_is_ancestor(hit, view)))
            return;
    }
    g_clear_pointer(&d->layout_probe, free_layout_change);
    d->layout_probe = layout_before(d);
    if (divider)
        d->layout_probe->divider = owner;
}

static void commit_layout_probe(struct desk *d)
{
    g_clear_pointer(&d->layout_undo, free_layout_change);
    d->layout_undo = g_steal_pointer(&d->layout_probe);
}

static void layout_drop(GtkNotebook *book, GtkWidget *child, guint pos, gpointer data)
{
    (void)book;
    (void)pos;
    struct desk *d = data;
    struct page *p = g_object_get_data(G_OBJECT(child), "page");
    if (d->layout_probe && !d->layout_probe->divider && p &&
        p->layout_serial <= d->layout_probe->before)
        commit_layout_probe(d);
}

static void divider_changed(GtkPaned *pane, GParamSpec *property, gpointer data)
{
    (void)property;
    struct desk *d = data;
    if (d->layout_probe && d->layout_probe->divider == GTK_WIDGET(pane))
        commit_layout_probe(d);
}

static void watch_layout(struct desk *d, GtkWidget *widget)
{
    GtkGesture *press = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(press), GTK_PHASE_CAPTURE);
    g_signal_connect(press, "pressed", G_CALLBACK(layout_press), d);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(press));
    if (GTK_IS_PANED(widget))
        g_signal_connect(widget, "notify::position", G_CALLBACK(divider_changed), d);
    else {
        g_signal_connect_after(widget, "page-reordered", G_CALLBACK(layout_drop), d);
        g_signal_connect_after(widget, "page-added", G_CALLBACK(layout_drop), d);
    }
}

static void undo_layout(struct desk *d)
{
    if (!d->layout_undo || d->loading || d->closing || d->restoring) {
        message(d, "No workspace change available to undo.");
        return;
    }
    g_clear_pointer(&d->layout_probe, free_layout_change);
    struct layout_change *edit = g_steal_pointer(&d->layout_undo);
    /* Remove only views created by the edit. Keep new work, including any
     * tabs opened later and any batch marked after splitting a Files view. */
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = gtk_notebook_get_n_pages(book) - 1; j >= 0; --j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (p->layout_serial > edit->before && p->layout_serial <= edit->after &&
                p->type != add_source && !utility_tab(p->type) && !g_hash_table_size(p->marks) &&
                !cc_whole_marks(p))
                gtk_notebook_remove_page(book, j);
        }
        if (!edit->floating[i])
            reattach(d, i);
    }
    restore_tree(d, edit->n_groups, edit->branches);
    /* Restore slots in order. Never tear down views already in their
     * destination notebook. A retained closed view has no current parent. */
    GtkWidget *selected[max_groups] = {0};
    for (guint i = 0; i < edit->slots->len; ++i) {
        struct layout_slot slot = g_array_index(edit->slots, struct layout_slot, i);
        GtkNotebook *to = GTK_NOTEBOOK(d->books[slot.group]);
        GtkWidget *from = gtk_widget_get_ancestor(slot.view, GTK_TYPE_NOTEBOOK);
        struct page *p = g_object_get_data(G_OBJECT(slot.view), "page");
        /* A preset closes temporary forms. Reopening one creates a new
         * singleton whose preview and cancellation belong to it alone. */
        if (!from && utility_tab(p->type))
            continue;
        if (from != GTK_WIDGET(to)) {
            if (from)
                gtk_notebook_remove_page(GTK_NOTEBOOK(from),
                                         gtk_notebook_page_num(GTK_NOTEBOOK(from), slot.view));
            gtk_notebook_insert_page(to, slot.view, slot.title, slot.position);
            gtk_notebook_set_tab_reorderable(to, slot.view, TRUE);
            gtk_notebook_set_tab_detachable(to, slot.view, TRUE);
            if (!from) {
                sync_job(p);
                if (p->activity_text)
                    display_log(p);
            }
        } else if (gtk_notebook_page_num(to, slot.view) != slot.position)
            gtk_notebook_reorder_child(to, slot.view, slot.position);
        if (slot.selected)
            selected[slot.group] = slot.view;
    }
    if (edit->appearance) {
        restore_appearance(d, edit->appearance);
        g_hash_table_unref(d->expanded);
        d->expanded = g_steal_pointer(&edit->expanded);
        explorer(d);
    }
    reverse_groups(d, edit->reversed);
    place_explorer(d, edit->explorer_right);
    gtk_widget_set_visible(d->tree_scroll, edit->tree_visible);
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        set_group_lock(d, i, edit->locked[i]);
        if (selected[i])
            gtk_notebook_set_current_page(book, gtk_notebook_page_num(book, selected[i]));
        if (edit->floating[i] && !d->floating[i] && gtk_notebook_get_n_pages(book)) {
            d->float_width[i] = edit->width[i];
            d->float_height[i] = edit->height[i];
            detach(d, i);
        }
        gtk_paned_set_position(GTK_PANED(d->panes[i]), edit->position[i]);
    }
    d->active = edit->active;
    d->maximized = edit->maximized;
    refresh_docks(d);
    show_group(d, d->active);
    free_layout_change(edit);
    message(d, "Last workspace change undone.");
}

static void reset_arrangement(struct desk *d)
{
    remember_layout(d);
    restore_tree(d, base_groups, NULL);
    place_explorer(d, FALSE);
    const int positions[] = {default_explorer_width, 680, 490};
    for (int i = 0; i < d->n_groups; ++i) {
        set_group_lock(d, i, FALSE);
        reattach(d, i);
        gtk_paned_set_position(GTK_PANED(d->panes[i]), positions[i]);
    }
    reverse_groups(d, FALSE);
    gtk_widget_set_visible(d->tree_scroll, TRUE);
    message(d, "Default pane layout restored. All open views were kept.");
}

/* Project layouts can travel from a large monitor to a laptop. GTK clamps
 * an oversized absolute position at the edge on the first allocation.
 * Scale every nested split on its own axis before that can happen. The
 * rail, Explorer and toolbars normally keep their logical pixel sizes. */
static double dock_scale(int current_size, int saved_size, int dock)
{
    if (current_size <= 0 || saved_size <= 0)
        return 1.0;
    int fixed = saved_size - CLAMP(dock, 0, saved_size);
    if (dock <= 0 || dock > saved_size || fixed >= current_size / 2)
        return (double)current_size / saved_size;
    return (double)(current_size - fixed) / dock;
}

static void apply_snapshot(struct desk *d, GKeyFile *key, gboolean preset)
{
    int width, height;
    window_size(d, &width, &height);
    int saved_width = g_key_file_get_integer(key, "ui", "window-width", NULL);
    int saved_height = g_key_file_get_integer(key, "ui", "window-height", NULL);
    int dock_width = g_key_file_get_integer(key, "ui", "dock-width", NULL);
    int dock_height = g_key_file_get_integer(key, "ui", "dock-height", NULL);
    double horizontal = dock_scale(width, saved_width, dock_width);
    double vertical = dock_scale(height, saved_height, dock_height);
    remember_extent(d->panes[2], horizontal * dock_width, vertical * dock_height);
    GtkWidget *tree = d->tree_scroll;
    place_explorer(d, g_key_file_get_boolean(key, "ui", "explorer-right", NULL));
    gtk_widget_set_visible(tree, !g_key_file_get_boolean(key, "ui", "tree-hidden", NULL));
    reverse_groups(d, g_key_file_get_boolean(key, "ui", "reversed", NULL));
    int n_groups =
        CLAMP(g_key_file_get_integer(key, "ui", "groups", NULL), base_groups, max_groups);
    struct split_step steps[max_groups] = {0};
    for (int i = base_groups; i < n_groups; ++i) {
        g_autofree char *group = g_strdup_printf("group%d", i);
        int anchor = g_key_file_get_integer(key, group, "anchor", NULL);
        int edge = g_key_file_get_integer(key, group, "edge", NULL);
        steps[i].anchor = anchor >= 0 && anchor < i ? anchor : main_group;
        steps[i].edge = edge >= split_left && edge <= split_below ? edge : split_right;
    }
    restore_tree(d, n_groups, steps);
    restore_appearance(d, key);
    if (!preset) {
        restore_searches(d, key);
        g_autofree char *target = layout_string(key, "ui", "target");
        /* A remembered path only prefills an entry. Every write still
         * requires fresh preflight and an explicit command. */
        if (g_path_is_absolute(target) && g_utf8_validate(target, -1, NULL)) {
            replace(&d->target, target);
        }
    }
    g_autofree char *dest = g_key_file_get_string(key, "ui", "dest", NULL);
    if (!preset)
        replace(&d->dest, dest);
    cc_update_destination(d);
    if (!preset || !d->selected_id || !*d->selected_id) {
        g_autofree char *id = g_key_file_get_string(key, "ui", "selected-id", NULL);
        g_autofree char *selected = layout_string(key, "ui", "selected");
        replace(&d->selected_id, id);
        replace(&d->selected, selected);
    }
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        if (g_key_file_get_boolean(key, "expanded", s[uuid], NULL))
            g_hash_table_add(d->expanded, g_strdup(s[uuid]));
    }
    guint units = g_key_file_get_integer(key, "ui", "source-units", NULL);
    g_object_set_data(G_OBJECT(d->tree), "source-units", GUINT_TO_POINTER(units < 3 ? units : 0));
    explorer(d);
    for (int i = 0; i < d->n_groups; i++) {
        g_autofree char *group = g_strdup_printf("group%d", i);
        int n = g_key_file_get_integer(key, group, "tabs", NULL);
        int pos = g_key_file_get_integer(key, group, "pos", NULL);
        if (pos > 0) {
            GtkWidget *pane = d->panes[i];
            GtkOrientation axis = gtk_orientable_get_orientation(GTK_ORIENTABLE(pane));
            double scale = axis == GTK_ORIENTATION_HORIZONTAL ? horizontal : vertical;
            if (i == 0 && !d->explorer_right && pos < width / 2)
                scale = 1.0;
            int adjusted = (int)CLAMP(pos * scale + 0.5, 1.0, (double)G_MAXINT);
            gtk_paned_set_position(GTK_PANED(pane), adjusted);
        }
        for (int j = 0; j < MIN(n, 64); j++) {
            g_autofree char *section = g_strdup_printf("tab%d.%d", i, j);
            int type = g_key_file_get_integer(key, section, "view", NULL);
            if (type < 0 || type >= view_count || type == add_source || utility_tab(type))
                continue;
            g_autofree char *id = g_key_file_get_string(key, section, "id", NULL);
            if ((type == scan || type == source_details || ((type == usage || type == statistics) && id && *id) ||
                 type == files) &&
                !lookup(d, id))
                continue;
            struct page *p = new_tab(d, type, id, i);
            int order = g_key_file_get_integer(key, section, "sort", NULL);
            if (type == jobs) {
                p->activity_level = g_key_file_get_integer(key, section, "log-level", NULL);
                p->activity_paused = g_key_file_get_boolean(key, section, "log-paused", NULL);
            }
            if (type == files) {
                p->advance = g_key_file_get_boolean(key, section, "advance", NULL);
                gboolean eligible = g_key_file_get_boolean(key, section, "eligible-only", NULL);
                g_object_set_data(G_OBJECT(p->box), "pending-only", GINT_TO_POINTER(eligible));
            }
            if (type == output)
                p->output_details = g_key_file_get_boolean(key, section, "output-details", NULL);
            if (type == usage || type == statistics) {
                p->usage_mode = g_key_file_get_integer(key, section, "usage-mode", NULL);
                p->usage_depth = g_key_file_get_integer(key, section, "usage-depth", NULL);
                p->usage_scope = g_key_file_get_integer(key, section, "usage-scope", NULL);
                p->usage_measure = g_key_file_get_integer(key, section, "measure", NULL);
                p->usage_query = g_key_file_get_string(key, section, "usage-query", NULL);
                p->usage_columns = g_key_file_get_integer(key, section, "usage-columns", NULL) & 127;
                p->usage_layout = (guint)g_key_file_get_integer(key, section, "usage-layout", NULL) % 4;
                p->usage_treemap = g_key_file_get_boolean(key, section, "treemap", NULL);
            }
            int columns = (type == files || type == search) ? file_column_count : 6;
            if (type == usage ? order >= 0 && order < 32 : order >= -columns && order <= columns)
                p->sort_key = order;
            if (type == files || type == usage || type == statistics || type == search) {
                p->folder_filter = g_key_file_get_string(key, section, "filter", NULL);
                p->show_created = g_key_file_get_boolean(key, section, "created", NULL);
                if (!preset)
                    restore_marks(key, section, p);
            }
            gsize width_count = 0;
            g_autofree int *widths =
                g_key_file_get_integer_list(key, section, "widths", &width_count, NULL);
            for (gsize c = 0; c < MIN(width_count, G_N_ELEMENTS(p->widths)); c++)
                p->widths[c] = CLAMP(widths[c], 0, 800);
            p->offset = g_key_file_get_uint64(key, section, "offset", NULL);
            g_free(p->path);
            p->path = layout_string(key, section, "path");
            p->selection = layout_string(key, section, "selection");
            p->selection_id = g_key_file_get_string(key, section, "selection-id", NULL);
            p->pinned = g_key_file_get_boolean(key, section, "pinned", NULL);
            if (g_key_file_get_boolean(key, section, "tab-pin", NULL)) {
                set_tab_pin(p, TRUE);
            }
            schedule_scroll(p, g_key_file_get_double(key, section, "scroll-x", NULL),
                            g_key_file_get_double(key, section, "scroll-y", NULL));
            for (guint k = 0; k < d->sources->len; k++) {
                char **s = g_ptr_array_index(d->sources, k);
                if (g_key_file_get_boolean(key, section, s[uuid], NULL))
                    g_hash_table_add(p->omit, g_strdup(s[uuid]));
            }
            if (type == compare)
                restore_comparison(key, section, &p->comparison);
            if (type == preview || type == file_details) {
                p->media_position =
                    MAX(0, g_key_file_get_integer(key, section, "media-position", NULL));
                p->hex_view = g_key_file_get_boolean(key, section, "hex-view", NULL);
                p->byte_offset = g_key_file_get_uint64(key, section, "byte-offset", NULL);
                if (!p->pinned && !*d->selected_id) {
                    replace(&d->selected_id, p->path);
                    replace(&d->selected, p->selection);
                }
            }
            /* Restoring ten charts must not schedule ten full catalog walks.
             * Their saved scopes are ready to inspect, even before first use. */
            if (type == usage || type == statistics || type == compare || type == overview || type == files) {
                g_object_set_data(G_OBJECT(p->box), "deferred-view", GINT_TO_POINTER(1));
            } else {
                render(p);
            }
        }
        gtk_notebook_set_current_page(GTK_NOTEBOOK(d->books[i]),
                                      g_key_file_get_integer(key, group, "active", NULL));
        struct page *visible = current(d, i);
        if (visible && g_object_get_data(G_OBJECT(visible->box), "deferred-view")) {
            render(visible);
        }
        d->monitor_restore[i] = 0;
        if (i && gtk_notebook_get_n_pages(GTK_NOTEBOOK(d->books[i])) &&
            g_key_file_get_boolean(key, group, "floating", NULL)) {
            d->float_width[i] = g_key_file_get_integer(key, group, "width", NULL);
            d->float_height[i] = g_key_file_get_integer(key, group, "height", NULL);
            int displays = g_key_file_get_integer(key, group, "displays", NULL);
            if (displays > (int)monitor_count(d)) {
                d->monitor_restore[i] = displays;
            } else {
                detach(d, i);
            }
        }
    }
    for (int i = 0; i < d->n_groups; ++i) {
        g_autofree char *group = g_strdup_printf("group%d", i);
        set_group_lock(d, i, g_key_file_get_boolean(key, group, "locked", NULL));
    }
    d->active = CLAMP(g_key_file_get_integer(key, "ui", "active", NULL), 0, d->n_groups - 1);
    int enlarged = g_key_file_get_integer(key, "ui", "maximized", NULL);
    d->maximized = enlarged > 0 && enlarged <= d->n_groups ? enlarged - 1 : -1;
    for (int i = 1; i < d->n_groups; ++i) {
        if (d->monitor_restore[i]) {
            d->maximized = -1;
            message(d, "Missing display. Floating groups docked. Restore them from Layout.");
            break;
        }
    }
    refresh_docks(d);
}

static void restored(struct desk *d, struct page *unused, char **lines, const char *error)
{
    (void)unused;
    g_autoptr(GKeyFile) key = g_key_file_new();
    d->restoring = FALSE;
    gboolean loaded = FALSE;
#ifdef G_OS_UNIX
    (void)lines;
    const struct cc_status *reply = d->status_reply;
    const char *encoded = reply && !strcmp(reply->revision, d->source_revision) ? reply->layout : NULL;
#else
    const char *encoded = lines ? lines[0] : NULL;
#endif
    if (!error && encoded && *encoded) {
        gsize len;
        g_autofree guchar *raw = g_base64_decode(encoded, &len);
        if (len && g_key_file_load_from_data(key, (char *)raw, len, G_KEY_FILE_NONE, NULL)) {
            int count = g_key_file_get_integer(key, "ui", "presets", NULL);
            for (int i = 0; i < count; i++) {
                g_autofree char *section = g_strdup_printf("preset%d", i);
                g_autofree char *name = g_key_file_get_string(key, section, "name", NULL);
                g_autofree char *snapshot = g_key_file_get_string(key, section, "workspace", NULL);
                if (!name || !snapshot)
                    break;
                g_hash_table_replace(d->layouts, g_steal_pointer(&name),
                                     g_steal_pointer(&snapshot));
            }
            apply_snapshot(d, key, FALSE);
            loaded = TRUE;
        }
    }
    if (!loaded) {
        cc_load_default_appearance(d);
        explorer(d);
    }
    if (!current(d, d->active)) {
        for (int i = 0; i < d->n_groups; ++i)
            if (current(d, i)) {
                d->active = i;
                break;
            }
        if (!current(d, d->active))
            show(d, overview, NULL, main_group);
    }
    if (g_object_get_data(G_OBJECT(d->home), "--source")) {
        show(d, add_source, NULL, main_group);
        g_object_set_data(G_OBJECT(d->home), "--source", NULL);
    } else if (g_object_get_data(G_OBJECT(d->home), "--catalog")) {
        if (d->new_id && lookup(d, d->new_id)) {
            show(d, files, d->new_id, main_group);
        }
        g_object_set_data(G_OBJECT(d->home), "--catalog", NULL);
        g_clear_pointer(&d->new_id, g_free);
    }
    gtk_widget_set_visible(d->workspace, TRUE);
    highlight_source(d, current(d, d->active));
    message(d, d->unavailable ? "A catalog is missing. Locate it in the source details."
               : d->approved  ? "Approved    /    No transfer running"
                              : "Draft    /    Ready");
}

void reload_layout(struct desk *d)
{
    request(d, NULL, restored, "layout-load", d->project, NULL);
}

static gboolean closing(GtkWindow *window, gpointer data)
{
    struct desk *d = data;
    (void)window;
    if (d->busy || d->next_project) {
        message(d, "A project change is still running. Wait for it to finish before closing.");
        return TRUE;
    }
    if (!d->project || !*d->project || d->restoring)
        return FALSE;
    if (cc_notes_pending(d)) {
        return TRUE;
    }
    if (!d->closing) {
        d->closing = TRUE;
        save_layout(d);
    }
    return TRUE;
}

static void home_clicked(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    if (d->restoring || d->closing || gtk_widget_get_visible(d->home))
        return;
    struct page *active = current(d, d->active);
    if (button && active && active->type == appearance_view &&
        g_object_get_data(G_OBJECT(active->box), "from-home")) {
        cc_close_settings(active);
        return;
    }
    if (*d->project) {
        struct page *p = cc_file_tab(d);
        cc_file_page(p);
        gtk_widget_grab_focus(g_object_get_data(G_OBJECT(p->box), "file-open"));
        return;
    }
    if (button && active && active->type == appearance_view) {
        cc_close_settings(active);
        return;
    }
    /* A standalone archive has no project workspace to save. */
    if (d->busy)
        message(d, "A project change is still running.");
    else {
        reset_tabs(d);
        d->restoring = FALSE;
        home_screen(d);
    }
}

static struct page *copy_view(struct page *p, int to)
{
    struct page *copy = new_tab(p->desk, p->type, p->id, to);
    replace(&copy->path, p->path);
    replace(&copy->selection, p->selection);
    replace(&copy->selection_id, p->selection_id);
    replace(&copy->folder_filter, p->folder_filter);
    replace(&copy->usage_query, p->usage_query);
    copy->show_created = p->show_created;
    copy->advance = p->advance;
    g_object_set_data(G_OBJECT(copy->box), "pending-only",
                      g_object_get_data(G_OBJECT(p->box), "pending-only"));
    copy->output_details = p->output_details;
    copy->usage_mode = p->usage_mode;
    copy->usage_depth = p->usage_depth;
    copy->usage_scope = p->usage_scope;
    if (p->type == usage || p->type == statistics)
        cc_copy_filter(copy, p);
    copy->media_position = p->media_position;
    copy->hidden_excluded = p->hidden_excluded;
    if ((p->type == usage || p->type == statistics) &&
        (g_hash_table_size(p->marks) || p->hidden_excluded)) {
        replace(&copy->publication, p->publication);
        GHashTableIter marks;
        gpointer path;
        g_hash_table_iter_init(&marks, p->marks);
        while (g_hash_table_iter_next(&marks, &path, NULL)) {
            g_hash_table_add(copy->marks, g_strdup(path));
        }
    }
    copy->comparison = p->comparison;
    copy->usage_measure = p->usage_measure;
    copy->usage_columns = p->usage_columns;
    copy->usage_layout = p->usage_layout;
    copy->usage_treemap = p->usage_treemap;
    copy->sort_key = p->sort_key;
    copy->pinned = p->pinned;
    copy->hex_view = p->hex_view;
    copy->byte_offset = p->byte_offset;
    memcpy(copy->widths, p->widths, sizeof(copy->widths));
    copy->offset = p->offset;
    GHashTableIter iter;
    gpointer id;
    g_hash_table_iter_init(&iter, p->omit);
    while (g_hash_table_iter_next(&iter, &id, NULL))
        g_hash_table_add(copy->omit, g_strdup(id));
    render(copy);
    schedule_scroll(copy, scroll_position(p, TRUE), scroll_position(p, FALSE));
    return copy;
}

/* A second shortcut can arrive before GTK allocates the new dock. Walk
 * up to the nearest allocated split, then follow its existing dividers back
 * down. A zero allocation is not a request for a one-pixel tab group. */
static int dock_span(GtkWidget *dock, GtkOrientation axis)
{
    int span = axis == GTK_ORIENTATION_HORIZONTAL ? gtk_widget_get_width(dock)
                                                  : gtk_widget_get_height(dock);
    GtkWidget *parent = gtk_widget_get_parent(dock);
    if (span > 0 || !GTK_IS_PANED(parent))
        return span;
    span = dock_span(parent, axis);
    if (gtk_orientable_get_orientation(GTK_ORIENTABLE(parent)) != axis)
        return span;
    GtkPaned *pane = GTK_PANED(parent);
    gboolean first = gtk_paned_get_start_child(pane) == dock;
    GtkWidget *other = first ? gtk_paned_get_end_child(pane) : gtk_paned_get_start_child(pane);
    if (!other || !gtk_widget_get_visible(other))
        return span;
    int pos = gtk_paned_get_position(pane);
    if (pos <= 0 || pos >= span)
        return span / 2;
    return first ? pos : span - pos;
}

static gboolean split_at(struct desk *d, int anchor, enum split_edge edge, struct page *moving)
{
    struct page *p = current(d, anchor);
    if (!p || d->floating[anchor]) {
        message(d, "Choose a docked tab before splitting.");
        return FALSE;
    }
    if (!moving && utility_tab(p->type)) {
        message(d, "Use the tab arrow or drag the tab to another group.");
        return FALSE;
    }
    int slot = base_groups;
    while (slot < d->n_groups && current(d, slot))
        ++slot;
    if (slot == max_groups) {
        message(d, "All 64 groups are occupied. Merge two groups before splitting.");
        return FALSE;
    }
    remember_layout(d);
    GtkOrientation axis = edge == split_left || edge == split_right ? GTK_ORIENTATION_HORIZONTAL
                                                                    : GTK_ORIENTATION_VERTICAL;
    int span = dock_span(d->docks[anchor], axis);
    gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    d->maximized = -1;
    gboolean reuse = slot < d->n_groups;
    if (reuse) {
        reattach(d, slot);
        set_group_lock(d, slot, FALSE);
        unlink_group(d, slot);
    } else {
        create_group(d, slot);
        d->n_groups++;
    }
    insert_group(d, slot, anchor, edge, span > 1 ? span / 2 : -1);
    if (reuse)
        g_object_unref(d->docks[slot]);
    index_tree(d);
    refresh_docks(d);
    if (moving) {
        transfer_tab(moving, slot, TRUE);
        message(d, "Tab moved to a new group. Use Undo layout change to restore it.");
    } else {
        copy_view(p, slot);
        message(d, "Independent view opened. Drag a tab here or use its arrow button.");
    }
    finish_layout(d);
    return TRUE;
}

static void split_view(struct desk *d, enum split_edge edge)
{
    split_at(d, d->active, edge, NULL);
}

static void merge_group(struct desk *d)
{
    int from = d->active;
    if (from < base_groups || !current(d, from)) {
        message(d, "Select a nested group to merge its tabs into the adjacent group.");
        return;
    }
    remember_layout(d);
    int to = d->branches[from].anchor;
    reattach(d, from);
    d->maximized = -1;
    GtkNotebook *book = GTK_NOTEBOOK(d->books[from]);
    struct page *focus = current(d, from);
    while (gtk_notebook_get_n_pages(book)) {
        GtkWidget *w = gtk_notebook_get_nth_page(book, 0);
        place_tab(g_object_get_data(G_OBJECT(w), "page"), to);
    }
    GtkNotebook *next = GTK_NOTEBOOK(d->books[to]);
    gtk_notebook_set_current_page(next, gtk_notebook_page_num(next, focus->box));
    refresh_docks(d);
    message(d, "Group merged. All open tabs and selections were kept.");
}

static void maximize_group(struct desk *d)
{
    int active = d->active;
    if (d->floating[active] || !current(d, active)) {
        message(d, "Select a docked group or use the floating window's maximize button.");
        return;
    }
    remember_layout(d);
    d->maximized = d->maximized < 0 ? active : -1;
    refresh_docks(d);
    d->active = active;
    message(d, d->maximized >= 0 ? "Group maximized. Choose Restore in Layout to show the other groups."
                                 : "Workspace restored.");
}

static void focus_next(struct desk *d, int step)
{
    for (int i = 1; i < d->n_groups; ++i) {
        int to = (d->active + i * step + d->n_groups) % d->n_groups;
        if (!current(d, to))
            continue;
        show_group(d, to);
        if (!d->floating[to])
            gtk_window_present(GTK_WINDOW(d->window));
        gtk_widget_grab_focus(d->books[to]);
        d->active = to;
        return;
    }
}

static void group_action(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    int mode = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "group-action"));
    GtkPopover *menu = GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER));
    gtk_popover_popdown(menu);
    if (mode == 4)
        maximize_group(d);
    else if (mode == 5)
        merge_group(d);
    else if (mode == 6)
        toggle_group(d, d->active);
    else if (mode == 7)
        toggle_lock(d, d->active);
    else if (mode == 8)
        focus_next(d, 1);
    else
        split_view(d, mode);
}

static void split_controls(struct desk *d, GtkWidget *box)
{
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(box, "small", "GROUP %d    /    SPLIT", d->active + 1);
    GtkWidget *edges = row(box, 4);
    GtkWidget *actions = row(box, 4);
    const char *names[] = {"←   Left",
                           "Right   →",
                           "↑   Above",
                           "Below   ↓",
                           d->maximized < 0 ? "Maximize" : "Restore",
                           "Merge",
                           d->floating[d->active] ? "Dock" : "Float",
                           d->locked[d->active] ? "Unlock" : "Lock",
                           "Next group"};
    const char *tips[] = {"Split left",
                          "Split right",
                          "Split above",
                          "Split below",
                          "Maximize or restore the active group",
                          "Merge nested tabs into their parent group",
                          "Float or dock the active group",
                          "Lock or unlock the active group",
                          "Focus the next group"};
    const char *keys[] = {"Ctrl+Alt+Left", "Ctrl+Alt+Right", "Ctrl+Alt+Up", "Ctrl+Alt+Down",
                          "Ctrl+Alt+Space", "Ctrl+Alt+Return", "Ctrl+Shift+M", "Ctrl+Alt+G",
                          "Ctrl+Alt+PgDn"};
    for (int i = 0; i < (int)G_N_ELEMENTS(names); ++i) {
        GtkWidget *b = stretch(
            action(i < 4 ? edges : actions, names[i], "border", G_CALLBACK(group_action), d));
        g_object_set_data(G_OBJECT(b), "group-action", GINT_TO_POINTER(i));
        cc_shortcut_hint(d, b, tips[i], keys[i], CC_HINT_TOOLTIP);
        if (i <= 4)
            gtk_widget_set_sensitive(b, !d->floating[d->active] && current(d, d->active));
        if (i == 5)
            gtk_widget_set_sensitive(b, d->active >= base_groups);
        if (i == 6)
            gtk_widget_set_sensitive(b, d->active != main_group);
    }
}

void cc_toggle_explorer(struct desk *d)
{
    remember_layout(d);
    gboolean visible = !gtk_widget_get_visible(d->tree_scroll);
    gtk_widget_set_visible(d->tree_scroll, visible);
    finish_layout(d);
    message(d, visible ? "Explorer visible. Select a source to open Files."
                       : "Explorer hidden. Choose Toggle Explorer in Layout to show it again.");
}

static void explorer_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_toggle_explorer(data);
}

static void focus_explorer(struct desk *d)
{
    if (!gtk_widget_get_visible(d->tree_scroll)) {
        cc_toggle_explorer(d);
    }
    struct page *p = current(d, d->active);
    for (GtkWidget *w = gtk_widget_get_first_child(d->tree); p && p->id && w;
         w = gtk_widget_get_next_sibling(w)) {
        const char *id = g_object_get_data(G_OBJECT(w), "source-id");
        if (id && !strcmp(id, p->id) && gtk_widget_grab_focus(gtk_widget_get_first_child(w))) {
            return;
        }
    }
    gtk_widget_child_focus(d->tree, GTK_DIR_TAB_FORWARD);
}

static void workspace_layout(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    int mode = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "mode"));
    GtkPopover *popover = GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER));
    gtk_popover_popdown(popover);
    if (mode == 8) {
        move_explorer(d);
    } else if (mode == 4 || mode == 5) {
        toggle_group(d, mode == 4 ? side_group : lower_group);
    } else if (mode == 6) {
        undo_layout(d);
    } else if (mode == 7) {
        reset_arrangement(d);
    } else if (mode == 2) {
        struct page *p = current(d, d->active);
        if (!p)
            return;
        if (utility_tab(p->type)) {
            message(d, "Use the tab arrow or drag the tab to another group.");
            return;
        }
        remember_layout(d);
        copy_view(p, d->active == side_group ? main_group : side_group);
        finish_layout(d);
    } else if (mode == 3) {
        cc_toggle_explorer(d);
    } else {
        remember_layout(d);
        reverse_groups(d, mode == 1);
        struct page *result = show(d, output, NULL, side_group);
        place_tab(result, side_group);
        gtk_paned_set_position(GTK_PANED(d->panes[1]), mode == 1 ? 420 : 680);
        finish_layout(d);
    }
}

static void save_clicked(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    (void)button;
    if (!d->busy && !d->restoring && *d->project)
        save_layout(d);
}

static gboolean layout_ready(struct desk *d)
{
    if (!d->busy && !d->loading && !d->restoring && *d->project)
        return TRUE;
    message(d, "Wait for pending project changes before editing layouts.");
    return FALSE;
}

static void hide_layout_menu(GtkWidget *widget)
{
    GtkWidget *menu = gtk_widget_get_ancestor(widget, GTK_TYPE_POPOVER);
    if (menu)
        gtk_popover_popdown(GTK_POPOVER(menu));
}

static void save_as(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "entry");
    if (!layout_ready(d))
        return;
    g_autofree char *name = g_strdup(gtk_editable_get_text(entry));
    g_strstrip(name);
    if (!*name) {
        gtk_widget_grab_focus(GTK_WIDGET(entry));
        message(d, "Enter a name to save this layout.");
        return;
    }
    const char *confirmation = g_object_get_data(G_OBJECT(button), "replace");
    if (g_hash_table_contains(d->layouts, name) && g_strcmp0(name, confirmation)) {
        g_object_set_data_full(G_OBJECT(button), "replace", g_strdup(name), g_free);
        gtk_button_set_label(GTK_BUTTON(button), "Confirm replace");
        return;
    }
    g_autoptr(GKeyFile) key = capture_layout(d, FALSE);
    g_key_file_remove_key(key, "ui", "dest", NULL);
    d->pending_name = g_strdup(name);
    d->pending_layout = g_key_file_to_data(key, NULL, NULL);
    hide_layout_menu(button);
    save_layout(d);
}

static void remove_preset(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    if (!layout_ready(d))
        return;
    if (!g_object_get_data(G_OBJECT(button), "confirm")) {
        gtk_button_set_label(GTK_BUTTON(button), "Confirm delete");
        g_object_set_data(G_OBJECT(button), "confirm", GINT_TO_POINTER(1));
        return;
    }
    d->pending_name = g_strdup(g_object_get_data(G_OBJECT(button), "name"));
    hide_layout_menu(button);
    save_layout(d);
}

/* A preset describes arrangement. Pending forms, marked batches and pins
 * belong to live tabs. Reuse those widgets so every choice survives, even
 * when a group in the old workspace has no counterpart in the preset. */
static void carry_work(struct desk *d)
{
    struct layout_change *edit = d->layout_undo;
    int active = d->active;
    int maximized = d->maximized;
    for (guint i = 0; i < edit->slots->len; ++i) {
        struct layout_slot slot = g_array_index(edit->slots, struct layout_slot, i);
        struct page *live = g_object_get_data(G_OBJECT(slot.view), "page");
        if (live->type != add_source && !live->tab_pinned && !live->pinned &&
            !g_hash_table_size(live->marks)) {
            continue;
        }
        int base = slot.group < d->n_groups ? slot.group : main_group;
        GtkNotebook *to = GTK_NOTEBOOK(d->books[base]);
        int index = -1;
        for (int step = 0; step < d->n_groups && index < 0; ++step) {
            GtkNotebook *book = GTK_NOTEBOOK(d->books[(base + step) % d->n_groups]);
            for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
                GtkWidget *view = gtk_notebook_get_nth_page(book, j);
                struct page *p = g_object_get_data(G_OBJECT(view), "page");
                if (p->layout_serial <= edit->before || p->type != live->type ||
                    g_strcmp0(p->id, live->id) || g_strcmp0(p->path, live->path) ||
                    g_strcmp0(p->folder_filter, live->folder_filter) || p->pinned != live->pinned ||
                    (p->pinned && g_strcmp0(p->selection, live->selection))) {
                    continue;
                }
                to = book;
                index = j;
                break;
            }
        }
        int current_page = gtk_notebook_get_current_page(to);
        if (index >= 0) {
            gtk_notebook_remove_page(to, index);
        }
        gtk_notebook_insert_page(to, slot.view, slot.title, index);
        gtk_notebook_set_tab_reorderable(to, slot.view, TRUE);
        gtk_notebook_set_tab_detachable(to, slot.view, TRUE);
        if (current_page >= 0) {
            gtk_notebook_set_current_page(to, current_page);
        }
        sync_job(live);
        if (live->activity_text) {
            display_log(live);
        }
    }
    d->active = active;
    d->maximized = maximized;
    refresh_docks(d);
    highlight_source(d, current(d, active));
}

static void apply_preset(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    if (!layout_ready(d))
        return;
    const char *name = g_object_get_data(G_OBJECT(button), "name");
    const char *snapshot = g_hash_table_lookup(d->layouts, name);
    g_autoptr(GKeyFile) key = g_key_file_new();
    if (!snapshot || !g_key_file_load_from_data(key, snapshot, -1, G_KEY_FILE_NONE, NULL) ||
        !g_key_file_has_group(key, "ui")) {
        message(d, "This layout cannot be read. The current workspace has been kept.");
        return;
    }
    hide_layout_menu(button);
    remember_layout(d);
    d->layout_undo->appearance = g_key_file_new();
    save_appearance(d, d->layout_undo->appearance);
    d->layout_undo->expanded = d->expanded;
    d->expanded = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    close_views(d);
    apply_snapshot(d, key, TRUE);
    carry_work(d);
    if (!current(d, d->active)) {
        for (int i = 0; i < d->n_groups; ++i)
            if (current(d, i)) {
                d->active = i;
                break;
            }
        if (!current(d, d->active))
            show(d, overview, NULL, main_group);
    }
    finish_layout(d);
    message(d, "Layout applied. Marks, pinned tabs, source forms and the output folder were kept.");
}

static void pin_clicked(GtkWidget *button, gpointer data);

static void submit_layout_name(GtkEntry *entry, gpointer data)
{
    (void)entry;
    g_signal_emit_by_name(data, "clicked");
}

static int split_span(GtkWidget *pane)
{
    return gtk_orientable_get_orientation(GTK_ORIENTABLE(pane)) == GTK_ORIENTATION_HORIZONTAL
               ? gtk_widget_get_width(pane) : gtk_widget_get_height(pane);
}

static void reset_proportions(struct desk *d)
{
    remember_layout(d);
    for (int i = 0; i < d->n_groups; i++) {
        int span = split_span(d->panes[i]);
        int pos = i == 0 ? (d->explorer_right ? MAX(span - default_explorer_width, 1)
                                              : default_explorer_width)
                         : (span > 0 ? span / 2 : -1);
        gtk_paned_set_position(GTK_PANED(d->panes[i]), pos);
    }
    finish_layout(d);
    message(d, "Pane proportions reset. Use Undo layout change to restore the previous sizes.");
}

static void size_clicked(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    GtkPopover *menu = GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER));
    GtkWidget *list = g_object_get_data(G_OBJECT(button), "list");
    if (list) {
        remember_layout(d);
        for (GtkWidget *row_box = gtk_widget_get_first_child(list); row_box;
             row_box = gtk_widget_get_next_sibling(row_box)) {
            GtkSpinButton *spin = g_object_get_data(G_OBJECT(row_box), "percent");
            int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row_box), "split"));
            if (spin && i >= 0 && i < d->n_groups) {
                int span = split_span(d->panes[i]);
                gtk_spin_button_update(spin);
                double ratio = gtk_spin_button_get_value(spin) / 100.;
                if (span > 0) {
                    gtk_paned_set_position(GTK_PANED(d->panes[i]), (int)(span * ratio + .5));
                }
            }
        }
        finish_layout(d);
    } else {
        reset_proportions(d);
    }
    gtk_popover_popdown(menu);
}

static GtkWidget *layout_action(GtkWidget *box, const char *title, const char *shortcut,
                                const char *style, GCallback fn, struct desk *d)
{
    return cc_shortcut_hint(d, action(box, title, style, fn, d), title, shortcut, CC_HINT_SUFFIX);
}

static void pane_controls(GtkWidget *box, struct desk *d)
{
    g_autofree char *hint = g_strconcat("Pane proportions    ", cc_shortcut_label(d, "Ctrl+Alt+L"), NULL);
    GtkWidget *details = put(box, gtk_expander_new(hint), NULL);
    GtkWidget *list = column(NULL, 4);
    gtk_expander_set_child(GTK_EXPANDER(details), list);
    caption(list, "sub", "Percentage assigned to the left or top pane of each visible split.");
    for (int i = 0; i < d->n_groups; ++i) {
        GtkPaned *pane = GTK_PANED(d->panes[i]);
        int span = split_span(d->panes[i]);
        if (span < 1 || !gtk_widget_get_mapped(GTK_WIDGET(pane)) ||
            !gtk_widget_get_visible(gtk_paned_get_start_child(pane)) ||
            !gtk_widget_get_visible(gtk_paned_get_end_child(pane))) {
            continue;
        }
        GtkWidget *line = row(list, 8);
        const char *split_names[] = {"Explorer split", "Main and side groups", "Lower group"};
        if (i < base_groups) {
            stretch(caption(line, "strong", "%s", split_names[i]));
        } else {
            stretch(caption(line, "strong", "Group %d with group %d", i + 1,
                            d->branches[i].anchor + 1));
        }
        caption(line, "sub", "%s", gtk_orientable_get_orientation(GTK_ORIENTABLE(pane)) ==
            GTK_ORIENTATION_HORIZONTAL ? "Left" : "Top");
        GtkWidget *percent = put(line, gtk_spin_button_new_with_range(5, 95, 1), NULL);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(percent), 100. * gtk_paned_get_position(pane) / span);
        g_object_set_data(G_OBJECT(line), "percent", percent);
        g_object_set_data(G_OBJECT(line), "split", GINT_TO_POINTER(i));
    }
    GtkWidget *buttons = row(list, 6);
    GtkWidget *apply = action(buttons, "Apply sizes", "primary", G_CALLBACK(size_clicked), d);
    g_object_set_data(G_OBJECT(apply), "list", list);
    layout_action(buttons, "Reset sizes", "Ctrl+Alt+0", "border", G_CALLBACK(size_clicked), d);
    g_object_set_data(G_OBJECT(box), "sizes", details);
}

static gboolean has_closed_tab(struct desk *d)
{
    if (d->layout_undo) {
        GArray *slots = d->layout_undo->slots;
        for (guint i = 0; i < slots->len; i++) {
            struct layout_slot *slot = &g_array_index(slots, struct layout_slot, i);
            if (!gtk_widget_get_ancestor(slot->view, GTK_TYPE_NOTEBOOK)) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

static void reopen_tab(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    if (button) {
        hide_layout_menu(button);
    }
    if (has_closed_tab(d)) {
        undo_layout(d);
    } else {
        message(d, "No closed tab in the last layout change.");
    }
}

static void layout_menu(GtkWidget *popover, gpointer data)
{
    struct desk *d = data;
    GtkWidget *options = column(NULL, 4);
    GtkWidget *buttons = row(options, 4);
    const char *names[] = {"Output right", "Output left", "Split active view", "Toggle Explorer"};
    for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
        GtkWidget *b = action(buttons, names[i], NULL, G_CALLBACK(workspace_layout), d);
        g_object_set_data(G_OBJECT(b), "mode", GUINT_TO_POINTER(i));
    }
    GtkWidget *group_controls = row(options, 4);
    layout_action(group_controls, "Save workspace", "Ctrl+Alt+S", NULL, G_CALLBACK(save_clicked), d);
    for (int i = 1; i < base_groups; i++) {
        g_autofree char *title = g_strdup_printf("%s %s", d->floating[i] ? "Dock" : "Float",
                                                 i == side_group ? "side group" : "lower group");
        GtkWidget *button = action(group_controls, title, NULL, G_CALLBACK(workspace_layout), d);
        gtk_widget_set_sensitive(button, gtk_notebook_get_n_pages(GTK_NOTEBOOK(d->books[i])) > 0);
        g_object_set_data(G_OBJECT(button), "mode", GINT_TO_POINTER(i + 3));
    }
    put(options, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(options, "small", "NAMED LAYOUTS    /    %s", d->name);
    GtkWidget *line = row(options, 6);
    GtkWidget *entry = input(line, "New layout name", NULL);
    GtkWidget *save = action(line, "Save as", "primary", G_CALLBACK(save_as), d);
    g_object_set_data(G_OBJECT(save), "entry", entry);
    g_object_set_data(G_OBJECT(popover), "layout-name", entry);
    cc_shortcut_hint(d, entry, "Save a named layout", "Ctrl+Alt+N", CC_HINT_TOOLTIP);
    g_signal_connect_object(entry, "activate", G_CALLBACK(submit_layout_name), save, 0);
    g_autoptr(GList) names_sorted =
        g_list_sort(g_hash_table_get_keys(d->layouts), (GCompareFunc)g_strcmp0);
    if (names_sorted) {
        GtkWidget *rows = column(NULL, 2);
        GtkWidget *scroller = scroll(options, rows);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), 165);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
        for (GList *node = names_sorted; node; node = node->next) {
            GtkWidget *item = row(rows, 6);
            stretch(caption(item, "strong", "%s", (char *)node->data));
            GtkWidget *apply = action(item, "Apply", "link", G_CALLBACK(apply_preset), d);
            GtkWidget *remove = action(item, "Delete", "border", G_CALLBACK(remove_preset), d);
            g_object_set_data_full(G_OBJECT(apply), "name", g_strdup(node->data), g_free);
            g_object_set_data_full(G_OBJECT(remove), "name", g_strdup(node->data), g_free);
        }
    }
    caption(options, "sub",
            "Presets restore tabs and pane sizes. Saving the workspace keeps presets intact.");
    put(options, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(options, "small", "LOCK GROUPS");
    GtkWidget *locks = row(options, 4);
    const char *group_names[] = {"main", "side", "lower"};
    for (int i = 0; i < base_groups; ++i) {
        g_autofree char *name =
            g_strdup_printf("%s %s", d->locked[i] ? "Unlock" : "Lock", group_names[i]);
        GtkWidget *lock = stretch(action(locks, name, "border", G_CALLBACK(lock_clicked), d));
        g_object_set_data(G_OBJECT(lock), "lock-group", GINT_TO_POINTER(i));
        gtk_widget_set_tooltip_text(lock,
                                    "Keep new tabs out. Explicit moves and splits still work.");
    }
    GtkWidget *arrangement = row(options, 4);
    GtkWidget *undo = stretch(layout_action(arrangement, "Undo layout change", "Ctrl+Alt+Z",
                                            "border", G_CALLBACK(workspace_layout), d));
    gtk_widget_set_sensitive(undo, d->layout_undo != NULL);
    g_object_set_data(G_OBJECT(undo), "mode", GINT_TO_POINTER(6));
    GtkWidget *reset =
        action(arrangement, "Reset panes", "border", G_CALLBACK(workspace_layout), d);
    g_object_set_data(G_OBJECT(reset), "mode", GINT_TO_POINTER(7));
    split_controls(d, options);
    GtkWidget *tabs = row(options, 4);
    struct page *p = current(d, d->active);
    layout_action(tabs, p && p->tab_pinned ? "Unpin tab" : "Pin tab", "Ctrl+Alt+P", "border",
                  G_CALLBACK(pin_clicked), d);
    GtkWidget *move = layout_action(tabs, d->explorer_right ? "Explorer left" : "Explorer right",
                                     "Ctrl+Alt+E", "border", G_CALLBACK(workspace_layout), d);
    g_object_set_data(G_OBJECT(move), "mode", GINT_TO_POINTER(8));
    pane_controls(options, d);
    if (has_closed_tab(d)) {
        layout_action(options, "Reopen closed tab", "Ctrl+Shift+T", "border",
                      G_CALLBACK(reopen_tab), d);
    }
    for (int i = 1; i < d->n_groups; i++) {
        if (d->monitor_restore[i]) {
            action(options, "Restore floating groups", "border", G_CALLBACK(restore_windows), d);
            break;
        }
    }
    gtk_widget_set_size_request(options, 510, -1);
    cc_menu_content(popover, options);
}

/* Resolve the current notebook and index on demand. A saved index may
 * already identify a different tab after a drag, merge or close. */
static gboolean focus_recent(struct desk *d, gboolean source_only)
{
    struct page *active = current(d, d->active);
    int target = -1;
    int tab = -1;
    guint64 order = 0;
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (p == active || p->visit_order < order) {
                continue;
            }
            if (source_only && p->type != files && p->type != search && p->type != compare &&
                p->type != folder_compare) {
                continue;
            }
            order = p->visit_order;
            tab = j;
            target = i;
        }
    }
    if (target < 0) {
        return FALSE;
    }
    show_group(d, target);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(d->books[target]), tab);
    gtk_widget_grab_focus(d->books[target]);
    d->active = target;
    current(d, target)->visit_order = ++d->last_visit;
    return TRUE;
}

static void apply_order(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    struct page *p = current(d, d->active);
    guint64 *serial = g_object_get_data(G_OBJECT(button), "serial");
    int key = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "order"));
    GtkPopover *menu = GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER));
    gtk_popover_popdown(menu);
    if (!p || p->type != files || *serial != p->layout_serial) {
        message(d, "Choose Sort in the current folder.");
        return;
    }
    p->sort_key = key;
    cc_reorder_page(p);
}

static void sort_menu(GtkWidget *popover, gpointer data)
{
    struct desk *d = data;
    struct page *p = current(d, d->active);
    GtkWidget *box = column(NULL, 4);
    cc_menu_content(popover, box);
    if (!p || p->type != files) {
        caption(box, "sub", "Select a Files tab to sort a folder.");
        return;
    }
    caption(box, "strong", "Sort this folder    %s", cc_shortcut_label(d, "Ctrl+S"));
    const char *reverse = cc_shortcut_label(d, "Ctrl+Shift+S");
    if (*reverse)
        caption(box, "sub", "%s reverses the current order.", reverse);
    const char *names[] = {"Name",    p->show_created ? "Created" : "Modified",
                           "Size",    "Paths",
                           "Sources", "Plan",
                           "Status",  "Mode"};
    for (int i = 0; i < file_column_count; ++i) {
        GtkWidget *line = row(box, 4);
        stretch(caption(line, "mono", "%s", names[i]));
        for (int sign = 1; sign >= -1; sign -= 2) {
            int order = (i + 1) * sign;
            const char *name = sign == 1 ? "Ascending" : "Descending";
            GtkWidget *b = action(line, name, p->sort_key == order ? "link" : "border",
                                  G_CALLBACK(apply_order), d);
            guint64 *serial = g_new(guint64, 1);
            *serial = p->layout_serial;
            g_object_set_data_full(G_OBJECT(b), "serial", serial, g_free);
            g_object_set_data(G_OBJECT(b), "order", GINT_TO_POINTER(order));
        }
    }
}

static void shortcut_help(const struct desk *d, GtkWidget *box, const char *style, const char *text)
{
    GString *line = g_string_new(NULL);
    const char *start, *end;
    while ((start = strchr(text, '{')) && (end = strchr(start, '}'))) {
        g_autofree char *standard = g_strndup(start + 1, end - start - 1);
        const char *shortcut = cc_shortcut_label(d, standard);
        g_string_append_len(line, text, start - text);
        g_string_append(line, *shortcut ? shortcut : "Unassigned");
        text = end + 1;
    }
    g_string_append(line, text);
    caption(box, style, "%s", line->str);
    g_string_free(line, TRUE);
}

static GtkWidget *context_help(struct desk *d)
{
    struct page *p = current(d, d->active);
    GtkWidget *box = column(NULL, 8);
    caption(box, "sub", "Change bindings in Appearance  →  Shortcuts.");
    if (gtk_widget_get_visible(d->home)) {
        caption(box, "strong", "Home    /    Keyboard help");
        shortcut_help(d, box, "sub", "{Ctrl+N}    New project   ·   {Ctrl+O}    Open project");
        shortcut_help(d, box, "sub",
                "{Ctrl+1}    Index source   ·   {Ctrl+2}    Open catalog   ·   {Ctrl+3}    Open archive");
        shortcut_help(d, box, "sub",
                "Enter    Next field or submit   ·   Esc    Dismiss form   ·   {F10}    Exit");
        caption(box, "sub", "Only a new project needs a name and a save location.");
        return box;
    }
    caption(box, "strong", "%s    /    Keyboard help", p ? titles[p->type] : "Workspace");
    if (!*d->project) {
        shortcut_help(d, box, "sub", "Esc    Stop an active task   ·   {Ctrl+W}    Home   ·   {F10}    Exit");
        caption(box, "sub",
                "Audit verifies recorded archive files. Open a project to compare plans.");
        return box;
    }
    if (p && (p->type == files || p->type == search)) {
        shortcut_help(d, box, "sub", "{Tab}    Switch to output   ·   {Ctrl+G}    Jump to a folder");
        shortcut_help(d, box, "sub",
                "{F3}    Preview   ·   {Ctrl+D}    Details   ·   {Ctrl+Enter}    Open live file");
        shortcut_help(d, box, "sub", "{F5}    Add to plan   ·   {Ctrl+P}    Mark reviewed   ·   {F8}    Reject");
        shortcut_help(d, box, "sub",
                "{Ctrl+S}    Sort   ·   {Ctrl+Shift+S}    Reverse   ·   {Ctrl+Alt+X}    Reset columns");
    } else if (p && p->type == usage) {
        shortcut_help(d, box, "sub", "R / T    Rings or treemap   ·   [ / ]    Depth   ·   {Ctrl+F}    Eligible");
        shortcut_help(d, box, "sub", "Backspace    Parent   ·   {Ctrl+Home}    Root   ·   {F3}    Reveal");
        shortcut_help(d, box, "sub", "Space / Right    Expand   ·   Left    Collapse   ·   {Alt+Left}    Back");
        shortcut_help(d, box, "sub", "{Ctrl+D}    Details   ·   {Tab}    Tree or details   ·   {Ctrl+Enter}    Reveal");
        shortcut_help(d, box, "sub", "{Ctrl+S}    Sort   ·   {Ctrl+Shift+S}    Reverse   ·   {Ctrl+PgUp} / {Ctrl+PgDn}    Scroll one screen");
        shortcut_help(d, box, "sub", "{Ctrl+Alt+C}    Columns   ·   {Ctrl+Alt+W}    Fit   ·   {Ctrl+Alt+L}    Layout");
    } else if (p && p->type == output) {
        shortcut_help(d, box, "sub",
                "{Tab}    Return to source   ·   {F6}    Rename or move   ·   {F7}    New folder");
        caption(box, "sub", "Plan changes take effect on disk only after approval and Start copy.");
    } else if (p && (p->type == preview || p->type == file_details)) {
        shortcut_help(d, box, "sub", "{Ctrl+X}    Live bytes   ·   {Ctrl+D}    Details   ·   {F3}    Preview");
        caption(box, "sub", "Pin the original to keep the view on this file while browsing.");
    } else if (p && (p->type == jobs || p->type == scan || p->type == archive)) {
        caption(box, "sub", "Esc    Request a safe stop for the current operation");
        caption(box, "sub",
                "Verify migration checks the plan. Audit checks recorded archive files.");
    } else {
        shortcut_help(d, box, "sub",
                "{Ctrl+B}    Overview   ·   {Ctrl+K}    Find files   ·   {Ctrl+L}    Activity");
    }
    if (p && p->type == files) {
        caption(box, "sub", "Selection    /    Advance after adding a single item to the plan");
    }
    if (p && (p->type == files || p->type == scan)) {
        shortcut_help(d, box, "sub",
                "{Ctrl+R}    Incremental source scan   ·   {Ctrl+Shift+R}    Rehash source");
    }
    shortcut_help(d, box, "sub", "{Alt+S}    Choose source folder    ·    {Alt+D}    Archive or copy target");
    shortcut_help(d, box, "small", "WORKSPACE    /    {Ctrl+Alt+N}   Save a named layout");
    shortcut_help(d, box, "sub", "{Ctrl+Tab}    Recent tab   ·   {Ctrl+Alt+P}    Pin tab   ·   {Ctrl+W}    Close");
    shortcut_help(d, box, "sub", "{Ctrl+Shift+T}    Reopen a closed tab   ·   {F9}    Type a command");
    shortcut_help(d, box, "sub", "{Alt+Left} / {Alt+Right}    Pan files   ·   {Alt+Shift+Left} / {Alt+Shift+Right}    History");
    shortcut_help(d, box, "sub", "{Ctrl+Alt+I}    Show project and catalog sizes");
    shortcut_help(d, box, "sub", "{Ctrl+Alt+H}    Show or hide Explorer   ·   {Ctrl+Alt+J}    Focus Explorer");
    shortcut_help(d, box, "sub", "{Ctrl+Alt+Left} / {Ctrl+Alt+Right}    Split left or right   ·   {Ctrl+Alt+Z}    Undo layout change");
    shortcut_help(d, box, "sub",
            "{Ctrl+Alt+S}    Save workspace   ·   {F10}    Save and exit   ·   {F2}    Actions");
    shortcut_help(d, box, "small", "ACTIVITY    /    {Ctrl+L}");
    shortcut_help(d, box, "sub", "{Ctrl+Shift+L}    Level   ·   {Ctrl+Shift+D}    Focus   ·   {Ctrl+Shift+End}    Follow");
    shortcut_help(d, box, "sub", "{Ctrl+,}    Appearance    ·    {Ctrl+Alt+L}    Group sizes");
    shortcut_help(d, box, "small", "STATUS    /    {F2}    Search actions   ·   {F9}    Type a command");
    if (p && (p->type == files || p->type == search)) {
        cc_file_legend(box);
    } else {
        caption(box, "sub", "Verified    Stable read recorded   ·   Unverified    Retry in Scan");
        caption(box, "sub", "Repeated    Same verified bytes   ·   Empty    Separate marker");
        caption(box, "sub", "Rejected    Omit this path   ·   Reviewed    Decision only");
        caption(box, "sub", "≥    Partial counts   ·   *    Incomplete metadata");
        caption(box, "sub", "Planned    Included in the virtual output. Verify the copy separately.");
    }
    caption(box, "sub", "Add to plan edits the virtual output. Only Start copy writes planned files.");
    caption(box, "sub", "Physical removal requires a live original and explicit confirmation.");
    caption(box, "sub", "Offline    Browse the saved catalog   ·   Missing    Locate the catalog");
    return box;
}

/* Help uses the window allocation without depending on a popup anchor. */
static void help_closed(GtkWidget *button, gpointer data)
{
    (void)button;
    struct desk *d = data;
    GtkStack *stack = GTK_STACK(gtk_widget_get_parent(d->body));
    GtkWidget *page = gtk_stack_get_child_by_name(stack, "help");
    if (page) {
        gtk_stack_set_visible_child(stack, d->body);
        gtk_stack_remove(stack, page);
        gtk_window_set_title(GTK_WINDOW(d->window), "CCurate");
    }
}

static void show_help(GtkWidget *button, gpointer data)
{
    (void)button;
    struct desk *d = data;
    GtkStack *stack = GTK_STACK(gtk_widget_get_parent(d->body));
    if (gtk_stack_get_child_by_name(stack, "help"))
        return;
    GtkWidget *page = column(NULL, 8);
    gtk_widget_add_css_class(page, "card");
    GtkWidget *close = action(page, "Back to workspace    Esc", "border", G_CALLBACK(help_closed), d);
    GtkWidget *box = context_help(d);
    for (GtkWidget *line = gtk_widget_get_first_child(box); line;
         line = gtk_widget_get_next_sibling(line)) {
        if (GTK_IS_LABEL(line)) {
            gtk_label_set_ellipsize(GTK_LABEL(line), PANGO_ELLIPSIZE_NONE);
            gtk_label_set_single_line_mode(GTK_LABEL(line), FALSE);
            gtk_label_set_wrap(GTK_LABEL(line), TRUE);
            gtk_label_set_wrap_mode(GTK_LABEL(line), PANGO_WRAP_WORD_CHAR);
        }
    }
    GtkWidget *frame = scroll(page, box);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(frame), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(frame, TRUE);
    g_object_set_data(G_OBJECT(page), "help-scroll", frame);
    gtk_stack_add_named(stack, page, "help");
    gtk_stack_set_visible_child(stack, page);
    gtk_window_set_title(GTK_WINDOW(d->window), "CCurate — Keyboard help");
    gtk_window_present(GTK_WINDOW(d->window));
    gtk_widget_grab_focus(close);
}

static gboolean pan_content(GtkWidget *frame, guint key)
{
    if (!frame || !GTK_IS_SCROLLED_WINDOW(frame))
        return FALSE;
    GtkScrolledWindow *scroll = GTK_SCROLLED_WINDOW(frame);
    gboolean horizontal = key == GDK_KEY_Left || key == GDK_KEY_Right;
    GtkAdjustment *pos = horizontal ? gtk_scrolled_window_get_hadjustment(scroll)
                                    : gtk_scrolled_window_get_vadjustment(scroll);
    double value = gtk_adjustment_get_value(pos);
    double step = MAX(gtk_adjustment_get_step_increment(pos), 24.);
    double page = gtk_adjustment_get_page_size(pos);
    switch (key) {
    case GDK_KEY_Left:
    case GDK_KEY_Up:
        value -= step;
        break;
    case GDK_KEY_Right:
    case GDK_KEY_Down:
        value += step;
        break;
    case GDK_KEY_Page_Up:
        value -= page;
        break;
    case GDK_KEY_Page_Down:
        value += page;
        break;
    case GDK_KEY_Home:
        value = gtk_adjustment_get_lower(pos);
        break;
    case GDK_KEY_End:
        value = gtk_adjustment_get_upper(pos) - page;
        break;
    default:
        return FALSE;
    }
    gtk_adjustment_set_value(pos, value);
    return TRUE;
}

static gboolean home_key(struct desk *d, guint key, GdkModifierType state)
{
    if (!gtk_widget_get_visible(d->home) || !gtk_widget_is_sensitive(d->home)) {
        return FALSE;
    }
    guint lower = gdk_keyval_to_lower(key);
    if ((state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK)) == GDK_ALT_MASK &&
        (lower == GDK_KEY_s || lower == GDK_KEY_d)) {
        GObject *home = G_OBJECT(d->home);
        const char *mode = lower == GDK_KEY_s ? "--source" : "--archive";
        if (g_strcmp0(g_object_get_data(home, "home-mode"), mode)) {
            const char *id = lower == GDK_KEY_s ? "home-1" : "home-3";
            g_signal_emit_by_name(g_object_get_data(home, id), "clicked");
        }
        cc_browse_folder(g_object_get_data(home, "home-location"));
        return TRUE;
    }
    if (key == GDK_KEY_Escape && g_object_get_data(G_OBJECT(d->home), "form-status")) {
        home_screen(d);
        return TRUE;
    }
    if ((state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK)) != GDK_CONTROL_MASK) {
        return FALSE;
    }
    const char *action_id;
    switch (gdk_keyval_to_lower(key)) {
    case GDK_KEY_n:
        action_id = "home-new";
        break;
    case GDK_KEY_o:
        action_id = "home-open";
        break;
    case GDK_KEY_1:
        action_id = "home-1";
        break;
    case GDK_KEY_2:
        action_id = "home-2";
        break;
    case GDK_KEY_3:
        action_id = "home-3";
        break;
    default:
        return FALSE;
    }
    GtkWidget *button = g_object_get_data(G_OBJECT(d->home), action_id);
    g_signal_emit_by_name(button, "clicked");
    return TRUE;
}

static void pin_clicked(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    struct page *p = current(d, d->active);
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    if (p) {
        set_tab_pin(p, !p->tab_pinned);
    }
}

static gboolean key_pressed(GtkEventControllerKey *keys, guint key, guint code,
                            GdkModifierType state, gpointer data)
{
    struct desk *d = data;
    (void)code;
    GtkWidget *receiver = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    for (int i = 1; i < d->n_groups; i++)
        if (d->floating[i] == receiver)
            d->active = i;
    GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(receiver));
    if (d->restoring || (focus && gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER))) {
        return FALSE;
    }
    gboolean editing = GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus);
    const char *command;
    if (!cc_shortcut_resolve(d, &key, &state, editing, &command))
        return FALSE;
    if (key == GDK_KEY_F10 && !(state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK))) {
        gtk_window_close(GTK_WINDOW(d->window));
        return TRUE;
    }
    GtkWidget *help = gtk_stack_get_child_by_name(GTK_STACK(gtk_widget_get_parent(d->body)), "help");
    if (help) {
        if (key == GDK_KEY_Escape || key == GDK_KEY_F1) {
            help_closed(NULL, d);
            return TRUE;
        }
        return pan_content(g_object_get_data(G_OBJECT(help), "help-scroll"), key);
    }
    if (key == GDK_KEY_F1) {
        show_help(NULL, d);
        return TRUE;
    }
    struct page *settings = current(d, d->active);
    if (command) {
        if (focus && d->tree_scroll && gtk_widget_is_ancestor(focus, d->tree_scroll))
            return FALSE;
        return cc_shortcut_command(d, settings, command);
    }
    if (settings && settings->type == appearance_view) {
        if (key == GDK_KEY_Escape)
            return cc_appearance_escape(d);
        if (key == GDK_KEY_w && (state & GDK_CONTROL_MASK) && !(state & GDK_ALT_MASK)) {
            cc_close_settings(settings);
            return TRUE;
        }
    }
    if ((state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) == GDK_CONTROL_MASK) {
        switch (key) {
        case GDK_KEY_comma:
            cc_open_appearance(d, "scale");
            return TRUE;
        case GDK_KEY_0:
        case GDK_KEY_KP_0:
            zoom(d, 0);
            return TRUE;
        case GDK_KEY_plus:
        case GDK_KEY_equal:
        case GDK_KEY_KP_Add:
            zoom(d, 12.5);
            return TRUE;
        case GDK_KEY_minus:
        case GDK_KEY_KP_Subtract:
            zoom(d, -12.5);
            return TRUE;
        default:
            break;
        }
    }
    if (!gtk_widget_get_visible(d->workspace)) {
        return home_key(d, key, state);
    }
    if (*d->project && (state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK)) ==
                           (GDK_CONTROL_MASK | GDK_ALT_MASK)) {
        struct page *chart = current(d, d->active);
        if (chart && chart->type == usage && cc_usage_key(chart, key, state)) {
            return TRUE;
        }
        switch (gdk_keyval_to_lower(key)) {
        case GDK_KEY_f:
        case GDK_KEY_t:
            cc_open_appearance(d, gdk_keyval_to_lower(key) == GDK_KEY_f ? "font" : "palette");
            return TRUE;
        case GDK_KEY_0:
        case GDK_KEY_KP_0:
            reset_proportions(d);
            return TRUE;
        case GDK_KEY_l: {
            GtkMenuButton *menu = g_object_get_data(G_OBJECT(d->window), "layout-button");
            cc_toolbar_popup(menu);
            GtkWidget *body = cc_menu_get_content(GTK_WIDGET(gtk_menu_button_get_popover(menu)));
            GtkExpander *sizes = g_object_get_data(G_OBJECT(body), "sizes");
            gtk_expander_set_expanded(sizes, TRUE);
            gtk_widget_grab_focus(GTK_WIDGET(sizes));
            return TRUE;
        }
        case GDK_KEY_c:
        case GDK_KEY_w: {
            struct page *active = current(d, d->active);
            if (active && (active->type == files || active->type == search)) {
                cc_columns(active, gdk_keyval_to_lower(key) == GDK_KEY_w);
                return TRUE;
            }
            return FALSE;
        }
        case GDK_KEY_b: {
            struct page *active = current(d, d->active);
            if (active) {
                cc_statistics_open(active);
            }
            return TRUE;
        }
        case GDK_KEY_n: {
            GtkMenuButton *menu = g_object_get_data(G_OBJECT(d->window), "layout-button");
            cc_toolbar_popup(menu);
            GtkPopover *popup = gtk_menu_button_get_popover(menu);
            GtkWidget *entry = g_object_get_data(G_OBJECT(popup), "layout-name");
            if (entry) {
                gtk_widget_grab_focus(entry);
            }
            return TRUE;
        }
        case GDK_KEY_h:
            cc_toggle_explorer(d);
            return TRUE;
        case GDK_KEY_i:
            gtk_menu_button_popup(g_object_get_data(G_OBJECT(d->window), "storage"));
            return TRUE;
        case GDK_KEY_j:
            focus_explorer(d);
            return TRUE;
        case GDK_KEY_e:
            move_explorer(d);
            return TRUE;
        case GDK_KEY_s:
            save_clicked(NULL, d);
            return TRUE;
        case GDK_KEY_p: {
            struct page *active = current(d, d->active);
            if (active) {
                set_tab_pin(active, !active->tab_pinned);
            }
            return TRUE;
        }
        case GDK_KEY_x: {
            struct page *active = current(d, d->active);
            if (active && (active->type == files || active->type == search)) {
                cc_reset_columns(active);
            }
            return TRUE;
        }
        case GDK_KEY_Left:
            split_view(d, split_left);
            return TRUE;
        case GDK_KEY_Right:
            split_view(d, split_right);
            return TRUE;
        case GDK_KEY_Up:
            split_view(d, split_above);
            return TRUE;
        case GDK_KEY_Down:
            split_view(d, split_below);
            return TRUE;
        case GDK_KEY_space:
            maximize_group(d);
            return TRUE;
        case GDK_KEY_Return:
            merge_group(d);
            return TRUE;
        case GDK_KEY_Page_Down:
        case GDK_KEY_Page_Up:
            if (current(d, d->active) && (current(d, d->active)->type == preview ||
                current(d, d->active)->type == file_details)) {
                return browser_key(current(d, d->active), key, state);
            }
            focus_next(d, key == GDK_KEY_Page_Down ? 1 : -1);
            return TRUE;
        case GDK_KEY_g:
            toggle_lock(d, d->active);
            return TRUE;
        case GDK_KEY_z:
            undo_layout(d);
            return TRUE;
        case GDK_KEY_r:
            reset_arrangement(d);
            return TRUE;
        default:
            return FALSE;
        }
    }
    /* Explorer owns navigation. File actions must never modify or launch
     * an earlier selection while the user is moving through Explorer. */
    if (focus && gtk_widget_is_ancestor(focus, d->tree_scroll)) {
        if (!(state & (GDK_CONTROL_MASK | GDK_ALT_MASK))) {
            if (key == GDK_KEY_Escape) {
                gtk_widget_grab_focus(d->books[d->active]);
                return TRUE;
            }
            if (key >= GDK_KEY_F3 && key <= GDK_KEY_F8)
                return TRUE;
            if (key == GDK_KEY_F2 || key == GDK_KEY_F9) {
                const char *id = NULL;
                for (GtkWidget *w = focus; w && w != d->tree_scroll && !id;
                     w = gtk_widget_get_parent(w)) {
                    id = g_object_get_data(G_OBJECT(w), "source-id");
                    if (!id)
                        id = g_object_get_data(G_OBJECT(w), "explorer-source");
                }
                palette_for(d, key == GDK_KEY_F9, id ? id : "");
                return TRUE;
            }
            return FALSE;
        }
        if ((state & GDK_CONTROL_MASK) && !(state & GDK_ALT_MASK) &&
            (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_Delete ||
             key == GDK_KEY_F5 || key == GDK_KEY_F8 || gdk_keyval_to_lower(key) == GDK_KEY_r ||
             gdk_keyval_to_lower(key) == GDK_KEY_p || gdk_keyval_to_lower(key) == GDK_KEY_x))
            return FALSE;
    }
    struct page *p = current(d, d->active);
    guint lower = gdk_keyval_to_lower(key);
    GdkModifierType modifiers = state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK);
    if (p && p->type == file_menu_view) {
        if (modifiers == GDK_CONTROL_MASK && (lower == GDK_KEY_n || lower == GDK_KEY_o)) {
            const char *id = lower == GDK_KEY_n ? "file-new" : "file-open";
            g_signal_emit_by_name(g_object_get_data(G_OBJECT(p->box), id), "clicked");
            return TRUE;
        }
        if (key == GDK_KEY_Escape && !modifiers) {
            GtkWidget *form = g_object_get_data(G_OBJECT(p->box), "file-form");
            if (gtk_widget_get_first_child(form)) {
                gtk_widget_grab_focus(g_object_get_data(G_OBJECT(form), "opener"));
                clear_box(form);
                gtk_widget_set_visible(form, FALSE);
            } else {
                close_tab(NULL, p);
            }
            return TRUE;
        }
    }
    if (modifiers == GDK_ALT_MASK && lower == GDK_KEY_s && *d->project) {
        if (!p || (p->type != scan && p->type != add_source))
            p = show(d, add_source, NULL, main_group);
        GtkWidget *folder = g_object_get_data(G_OBJECT(p->box), "mounted-folder");
        if (folder)
            cc_browse_folder(folder);
        else
            message(d, "Locate the source catalog before selecting its mounted folder.");
        return TRUE;
    }
    if (modifiers == GDK_ALT_MASK && lower == GDK_KEY_d) {
        if (!p || (p->type != archive && p->type != integrity &&
                   (p->type != jobs || !p->entry)))
            p = show(d, d->approved ? jobs : archive, NULL, main_group);
        GtkWidget *entry = p->entry;
        if (p->type == integrity)
            entry = g_object_get_data(G_OBJECT(p->box), "schedule-root");
        if (p->type == archive) {
            GtkWidget *to = g_object_get_data(G_OBJECT(p->box), "to");
            if (to && focus && (focus == to || gtk_widget_is_ancestor(focus, to)))
                entry = to;
        }
        cc_browse_folder(entry);
        return TRUE;
    }
    if (*d->project && modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) && lower == GDK_KEY_t) {
        reopen_tab(NULL, d);
        return TRUE;
    }
    if (*d->project && modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) &&
        (lower == GDK_KEY_l || lower == GDK_KEY_d || key == GDK_KEY_End)) {
        struct page *log = show(d, jobs, NULL, lower_group);
        cc_activity_focus(log, lower);
        return TRUE;
    }
    if (p && p->type == jobs && !editing && key == GDK_KEY_End && !modifiers) {
        cc_activity_focus(p, key);
        return TRUE;
    }
    if (p && !editing && !modifiers && (p->type == preview || p->type == file_details)) {
        if (key == GDK_KEY_Escape || (key == GDK_KEY_F3 && p->type == preview)) {
            return cc_subject(p, TRUE) || focus_recent(d, TRUE);
        }
        if (pan_content(p->scroller, key))
            return TRUE;
    }
    if (p && p->type == jobs && focus && focus == p->activity_text && !modifiers &&
        pan_content(gtk_widget_get_ancestor(focus, GTK_TYPE_SCROLLED_WINDOW), key)) {
        return TRUE;
    }
    if (p && p->type == commands && key == GDK_KEY_Escape) {
        if (!cc_subject(p, TRUE)) {
            focus_recent(d, FALSE);
        }
        return TRUE;
    }
    if (p && !editing && (p->type == files || p->type == scan) && *p->id &&
        gdk_keyval_to_lower(key) == GDK_KEY_r && (state & GDK_CONTROL_MASK) &&
        !(state & GDK_ALT_MASK)) {
        char **s = lookup(d, p->id);
        if (cc_refresh_blocked(d) || !s || !*s[root] || binding_conflict(s)) {
            render(p);
            message(d, "Source unavailable or busy. Reloaded the catalog view.");
        } else {
            struct page *tab = show(d, scan, p->id, main_group);
            request(d, NULL, changed, state & GDK_SHIFT_MASK ? "refresh" : "incremental",
                    d->project, tab->id, NULL);
        }
        return TRUE;
    }
    if (p && !editing && p->type == usage && cc_usage_key(p, key, state)) {
        return TRUE;
    }
    if (key == GDK_KEY_Escape && p && !editing) {
        if (p->directory_request) {
            stop_directory(p);
            message(d, "Cancellation requested for this view.");
            return TRUE;
        }
        if (p->stop && gtk_widget_is_sensitive(p->stop)) {
            g_signal_emit_by_name(p->stop, "clicked");
            return TRUE;
        }
    }
    if (!editing && p && key == GDK_KEY_h && (state & GDK_CONTROL_MASK) &&
        !(state & (GDK_SHIFT_MASK | GDK_ALT_MASK))) {
        cc_archive_history(p);
        return TRUE;
    }
    if (p && p->type == archive) {
        gboolean physical = (key == GDK_KEY_F6 || key == GDK_KEY_F7) &&
                            !(state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK));
        if ((!editing || physical) && cc_archive_key(p, key, state)) {
            return TRUE;
        }
        if (physical) {
            message(d, "Open Manage files in the bound archive to review physical changes.");
            return TRUE;
        }
    }
    if (!editing && p && key == GDK_KEY_Tab &&
        !(state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK))) {
        if (p->type == files || p->type == search || p->type == compare ||
            p->type == folder_compare) {
            p->visit_order = ++d->last_visit;
            show(d, output, NULL, side_group);
            gtk_widget_grab_focus(d->books[d->active]);
            return TRUE;
        }
        if (p->type == output) {
            return focus_recent(d, TRUE);
        }
    }
    if (!*d->project) {
        if (key == GDK_KEY_w && (state & GDK_CONTROL_MASK)) {
            home_clicked(NULL, d);
            return TRUE;
        }
        return FALSE;
    }
    if (p &&
        (state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK)) ==
            (GDK_CONTROL_MASK | GDK_SHIFT_MASK) &&
        gdk_keyval_to_lower(key) == GDK_KEY_b &&
        (p->type == files || p->type == search || p->type == compare || p->type == output ||
         p->type == overview)) {
        cc_inspect_usage(p);
        return TRUE;
    }
    if ((key == GDK_KEY_F6 || key == GDK_KEY_F7) &&
        !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK))) {
        return output_edit_key(d, key);
    }
    if (p &&
        (p->type == files || p->type == search || p->type == preview || p->type == file_details)) {
        if (browser_key(p, key, state)) {
            return TRUE;
        }
        if ((key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) && state & GDK_CONTROL_MASK) {
            open_selected(p);
            return TRUE;
        }
        if (gdk_keyval_to_lower(key) == GDK_KEY_p && (state & GDK_CONTROL_MASK)) {
            review_action(p, "review", "toggle");
            return TRUE;
        }
        if (key == GDK_KEY_F8) {
            review_action(p, "reject", state & GDK_SHIFT_MASK ? "off" : "on");
            return TRUE;
        }
        if (key == GDK_KEY_F3) {
            preview_selected(p);
            return TRUE;
        }
    }
    if (p && (p->type == files || p->type == search) && lower == GDK_KEY_s &&
        modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        cc_reverse_sort(p);
        return TRUE;
    }
    if (p && p->type == files) {
        GtkWidget *focused = gtk_root_get_focus(gtk_widget_get_root(p->box));
        if (key == GDK_KEY_slash && !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) &&
            !GTK_IS_EDITABLE(focused)) {
            focus_folder_filter(p);
            return TRUE;
        }
        if (key == GDK_KEY_g && (state & GDK_CONTROL_MASK)) {
            GtkMenuButton *location = g_object_get_data(G_OBJECT(p->header), "location");
            if (location && lookup(d, p->id))
                gtk_menu_button_popup(location);
            return TRUE;
        }
        if (key == GDK_KEY_t && (state & GDK_CONTROL_MASK) && !(state & GDK_ALT_MASK)) {
            toggle_file_date(p);
            return TRUE;
        }
    }
    if (!editing && p && (p->type == files || p->type == search) &&
        (key == GDK_KEY_Left || key == GDK_KEY_Right)) {
        if (modifiers == GDK_ALT_MASK)
            return pan_content(p->scroller, key);
        if (p->type == files && modifiers == (GDK_ALT_MASK | GDK_SHIFT_MASK)) {
            history(p, key == GDK_KEY_Right);
            return TRUE;
        }
    }
    if (state & GDK_CONTROL_MASK) {
        switch (key) {
        case GDK_KEY_Tab:
            if (!(state & GDK_SHIFT_MASK)) {
                return focus_recent(d, FALSE);
            }
            G_GNUC_FALLTHROUGH;
        case GDK_KEY_ISO_Left_Tab: {
            GtkNotebook *book = GTK_NOTEBOOK(d->books[d->active]);
            int n = gtk_notebook_get_n_pages(book);
            int next = gtk_notebook_get_current_page(book) + ((state & GDK_SHIFT_MASK) ? -1 : 1);
            if (n)
                gtk_notebook_set_current_page(book, (next + n) % n);
            break;
        }
        case GDK_KEY_o:
            cc_toolbar_popup(g_object_get_data(G_OBJECT(d->window), "tool-project"));
            break;
        case GDK_KEY_k:
            show(d, search, NULL, main_group);
            break;
        case GDK_KEY_b:
            show(d, overview, NULL, main_group);
            break;
        case GDK_KEY_l:
            if (p && p->type == jobs && !p->tab_pinned && !d->busy) {
                close_tab(NULL, p);
                focus_recent(d, TRUE);
            } else {
                cc_activity_focus(show(d, jobs, NULL, lower_group), GDK_KEY_d);
            }
            break;
        case GDK_KEY_r:
            if (!editing && p && p->type != add_source)
                render(p);
            break;
        case GDK_KEY_s:
            if (p && p->type == files) {
                GtkMenuButton *sort = g_object_get_data(G_OBJECT(d->window), "folder-sort");
                cc_toolbar_popup(sort);
            } else {
                save_clicked(NULL, d);
            }
            break;
        case GDK_KEY_w:
            if (p)
                close_tab(NULL, p);
            break;
        case GDK_KEY_M:
        case GDK_KEY_m:
            if (p && (state & GDK_SHIFT_MASK)) {
                if (d->active == main_group) {
                    move_tab(NULL, p);
                    if (!d->floating[side_group])
                        detach(d, side_group);
                    else
                        show_group(d, side_group);
                } else
                    toggle_group(d, d->active);
            } else if (p)
                move_tab(NULL, p);
            break;
        default:
            return FALSE;
        }
    } else if (key == GDK_KEY_F5) {
        if (p && (p->type == files || p->type == search))
            add_selected(p);
        else
            message(d, "Select a file or folder first");
    } else if (key == GDK_KEY_F1 || key == GDK_KEY_F2 || key == GDK_KEY_F9)
        cc_palette(d, key == GDK_KEY_F9);
    else
        return FALSE;
    return TRUE;
}

static gboolean smoke_done(gpointer data)
{
    gtk_window_destroy(GTK_WINDOW(data));
    return G_SOURCE_REMOVE;
}

/* Mount notifications can arrive in bursts. Refresh only source indicators
 * when a binding changed. Leave pending edits, analysis and copy controls
 * untouched. The engine rejects older reviews against the new snapshot. */
static void mounts_observed(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    (void)lines;
    const struct cc_status *state = d->status_reply;
    if (error || !state || d->busy || d->loading || d->closing || d->restoring ||
        strcmp(d->source_revision, state->revision) || state->count != d->sources->len ||
        !strcmp(state->snapshot, d->snapshot))
        return;
    gboolean changed_mount = FALSE;
    for (size_t i = 0; i < state->count; ++i) {
        const struct cc_source_status *src = &state->sources[i];
        char **s = g_ptr_array_index(d->sources, i);
        if (g_strcmp0(s[uuid], src->uuid))
            return;
        if (src->missing && !g_strcmp0(s[field_count], "missing"))
            continue;
        if (src->missing || g_strv_length(s) <= publication_token ||
            g_strcmp0(s[publication_token], src->token))
            return;
        changed_mount |= g_strcmp0(s[root], src->live) ||
                         g_strcmp0(s[observed_volume], src->observed.volume);
#ifdef G_OS_UNIX
        changed_mount |= g_strcmp0(s[binding_state], cc_connection_name(src->connection));
#endif
    }
    if (!changed_mount)
        return;
    /* Do not replace the reviewed snapshot from an external project writer. */
    if (strcmp(d->name, state->name) || d->placements != state->placements ||
        d->approved != state->approved || d->planned != state->planned)
        return;
    g_strlcpy(d->snapshot, state->snapshot, sizeof(d->snapshot));
    apply_sources(d, state);
    source_attention(d);
    explorer(d);
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *tab = g_object_get_data(G_OBJECT(w), "page");
            g_object_set_data(G_OBJECT(w), "checked-target", NULL);
            if (tab && tab->type == source_details)
                render(tab);
            if (tab && tab->type == scan && lookup(d, tab->id))
                cc_source_mount_changed(tab);
        }
    }
    message(d, "Source connection changed. Review the current roots before continuing.");
}

static gboolean observe_mounts(gpointer data)
{
    struct desk *d = data;
    if (d->stopped || d->closing || !d->project || !*d->project) {
        d->mount_timer = 0;
        return G_SOURCE_REMOVE;
    }
    if (d->loading || d->busy || d->restoring)
        return G_SOURCE_CONTINUE;
    d->mount_timer = 0;
    request(d, NULL, mounts_observed, "status", d->project, NULL);
    return G_SOURCE_REMOVE;
}

static void mount_changed(GVolumeMonitor *monitor, GMount *mount, gpointer data)
{
    (void)monitor;
    (void)mount;
    struct desk *d = g_object_get_data(G_OBJECT(data), "mount-desk");
    if (d && !d->stopped && d->project && *d->project && !d->mount_timer)
        d->mount_timer = g_timeout_add(400, observe_mounts, d);
}

static GtkWidget *rail_item(GtkWidget *rail, struct desk *d, enum view type, const char *icon)
{
    GtkWidget *button = link_view(rail, d, type, NULL, titles[type], NULL);
    cc_control_name(button, titles[type]);
    gtk_button_set_child(GTK_BUTTON(button), cc_icon(icon));
    return button;
}

static void activate(GtkApplication *app, gpointer data)
{
    struct desk *d = data;
    GtkWidget *win = d->window = gtk_application_window_new(app);
    GVolumeMonitor *mounts = g_volume_monitor_get();
    g_object_set_data_full(G_OBJECT(win), "source-mounts", mounts, g_object_unref);
    g_object_set_data(G_OBJECT(win), "mount-desk", d);
    g_signal_connect_object(mounts, "mount-added", G_CALLBACK(mount_changed), win, 0);
    g_signal_connect_object(mounts, "mount-removed", G_CALLBACK(mount_changed), win, 0);
    GListModel *monitors = gdk_display_get_monitors(gtk_widget_get_display(win));
    g_signal_connect(monitors, "items-changed", G_CALLBACK(monitors_changed), d);
    gtk_window_set_title(GTK_WINDOW(win), "CCurate");
    gtk_window_set_default_size(GTK_WINDOW(win), 1520, 900);
    gtk_widget_add_css_class(win, "cc");
    d->grip = 12;
    d->style = gtk_css_provider_new();
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(win),
                                               GTK_STYLE_PROVIDER(d->style),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    cc_load_default_appearance(d);
    d->body = column(NULL, 0);
    GtkWidget *stack = gtk_stack_new();
    gtk_stack_set_hhomogeneous(GTK_STACK(stack), FALSE);
    gtk_stack_set_vhomogeneous(GTK_STACK(stack), FALSE);
    gtk_stack_add_named(GTK_STACK(stack), d->body, "workspace");
    gtk_window_set_child(GTK_WINDOW(win), stack);
#ifdef G_OS_WIN32
    d->home = column(d->body, 0);
    gtk_widget_set_vexpand(d->home, TRUE);
    win_catalog_home(d);
    if (!strcmp(d->project, "--smoke"))
        g_timeout_add(350, smoke_done, win);
    gtk_window_present(GTK_WINDOW(win));
    return;
#endif
    GtkWidget *top = command_strip(d->body, 3);
    GtkWidget *strip = gtk_widget_get_last_child(d->body);
    gtk_widget_add_css_class(top, "cc-toolbar");
    GtkWidget *brand = action(top, "CCurate", "app-name", G_CALLBACK(home_clicked), d);
    cc_button_icon(brand, "drive-harddisk-symbolic");
    cc_control_name(brand, "CCurate    File and projects");
    g_object_set_data(G_OBJECT(win), "brand-button", brand);
    put(top, gtk_separator_new(GTK_ORIENTATION_VERTICAL), NULL);
    GtkWidget *file_button = action(top, "File", NULL, G_CALLBACK(home_clicked), d);
    cc_button_icon(file_button, "folder-symbolic");
    g_object_set_data(G_OBJECT(win), "file-button", file_button);
    appearance_button(top, d);
    cc_button_icon(g_object_get_data(G_OBJECT(win), "appearance"),
                   "preferences-desktop-appearance-symbolic");
    GtkWidget *tools = stretch(row(top, 3));
    g_object_set_data(G_OBJECT(win), "tools", tools);
    GtkWidget *actions = link_view(tools, d, commands, NULL, "Actions   F2", NULL);
    g_object_set_data(G_OBJECT(win), "tool-actions", actions);
    g_object_set_data(G_OBJECT(win), "actions-button", actions);
    GtkWidget *layout = put(tools, gtk_menu_button_new(), NULL);
    g_object_set_data(G_OBJECT(win), "layout-button", layout);
    g_object_set_data(G_OBJECT(win), "tool-layout", layout);
    GtkWidget *popover = gtk_popover_new();
    g_signal_connect(popover, "show", G_CALLBACK(layout_menu), d);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(layout), popover);
    GtkWidget *find = stretch(link_view(tools, d, search, NULL, "Find files    Ctrl+K", "border"));
    g_object_set_data(G_OBJECT(win), "tool-find", find);
    g_object_set_data(G_OBJECT(win), "find-button", find);
    cc_project_menu(tools, d);
    g_object_set_data(G_OBJECT(win), "tool-project", gtk_widget_get_last_child(tools));
    GtkWidget *sort = put(tools, gtk_menu_button_new(), NULL);
    GtkWidget *choices = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(sort), choices);
    g_signal_connect(choices, "show", G_CALLBACK(sort_menu), d);
    g_object_set_data(G_OBJECT(win), "folder-sort", sort);
    g_object_set_data(G_OBJECT(win), "tool-sort", sort);
    d->activity = put(top, gtk_spinner_new(), NULL);

    d->home = column(d->body, 0);
    gtk_widget_set_vexpand(d->home, TRUE);
    d->workspace = row(d->body, 0);
    gtk_widget_set_vexpand(d->workspace, TRUE);
    GtkWidget *rail = column(NULL, 6);
    GtkWidget *icons = put(d->workspace, cc_scrolled_window_new(), NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(icons), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(icons), rail);
    g_object_bind_property(rail, "visible", icons, "visible", G_BINDING_SYNC_CREATE);
    g_object_set_data(G_OBJECT(win), "rail", rail);
    gtk_widget_add_css_class(rail, "side");
    gtk_widget_add_css_class(rail, "rail");
    rail_item(rail, d, overview, "view-grid-symbolic");
    GtkWidget *rail_find = rail_item(rail, d, search, "system-search-symbolic");
    g_object_set_data(G_OBJECT(rail), "find", rail_find);
    rail_item(rail, d, compare, "cc-compare");
    rail_item(rail, d, jobs, "document-open-recent-symbolic");
    rail_item(rail, d, output, "folder-symbolic");
    GtkWidget *tree_toggle = action(rail, "", NULL, G_CALLBACK(explorer_clicked), d);
    gtk_button_set_child(GTK_BUTTON(tree_toggle), cc_icon("sidebar-show-symbolic"));
    g_object_set_data(G_OBJECT(rail), "toggle", tree_toggle);
    gtk_widget_set_tooltip_text(tree_toggle, "Show or hide Explorer    Ctrl+Alt+H");
    gtk_accessible_update_property(GTK_ACCESSIBLE(tree_toggle), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Show or hide Explorer", -1);
    d->tree = column(NULL, 6);
    gtk_widget_add_css_class(d->tree, "side");
    g_object_add_weak_pointer(G_OBJECT(d->tree), (gpointer *)&d->tree);
    /* Allow long names to ellipsize without scrolling the source actions
     * out of the Explorer viewport. */
    GtkWidget *tree = d->tree_scroll = scroll(NULL, d->tree);
    d->n_groups = base_groups;
    d->maximized = -1;
    for (int i = 0; i < d->n_groups; ++i)
        create_group(d, i);
    d->panes[1] = split(d->docks[0], d->docks[1], GTK_ORIENTATION_HORIZONTAL, 680);
    d->panes[2] = split(d->panes[1], d->docks[2], GTK_ORIENTATION_VERTICAL, 490);
    d->panes[0] = split(tree, d->panes[2], GTK_ORIENTATION_HORIZONTAL, default_explorer_width);
    for (int i = 0; i < d->n_groups; ++i) {
        watch_layout(d, d->panes[i]);
    }
    gtk_paned_set_resize_start_child(GTK_PANED(d->panes[0]), FALSE);
    stretch(put(d->workspace, d->panes[0], NULL));
    /* A status message must never widen the window or create a scrollbar. */
    GtkWidget *bar = stretch(row(d->body, 8));
    gtk_widget_add_css_class(bar, "status");
    d->project_title = caption(bar, "brandbar", "CCURATE");
    gtk_label_set_max_width_chars(GTK_LABEL(d->project_title), 24);
    GtkWidget *owner = caption(bar, "mono", "%s", "");
    gtk_label_set_max_width_chars(GTK_LABEL(owner), 21);
    g_object_set_data(G_OBJECT(win), "view-owner", owner);
    gtk_widget_set_visible(owner, FALSE);
    d->status = stretch(caption(bar, "mono", "Welcome    /    No project open"));
    GtkWidget *attention = put(bar, gtk_menu_button_new(), "gold");
    g_object_set_data(G_OBJECT(win), "attention", attention);
    gtk_widget_set_visible(attention, FALSE);
    d->destination_hint = caption(bar, "gold", "F5   →   /");
    gtk_label_set_max_width_chars(GTK_LABEL(d->destination_hint), 36);
    GtkWidget *labels[] = {d->project_title, owner, d->status, d->destination_hint};
    for (guint i = 0; i < G_N_ELEMENTS(labels); ++i) {
        gtk_label_set_single_line_mode(GTK_LABEL(labels[i]), TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(labels[i]), PANGO_ELLIPSIZE_END);
    }
    d->help_button = action(bar, "F1   Help", "small", G_CALLBACK(show_help), d);
    GtkWidget *storage = put(bar, gtk_menu_button_new(), "small");
    g_object_set_data(G_OBJECT(win), "storage", storage);
    gtk_widget_set_tooltip_text(storage, "Project and catalog sizes    Ctrl+Alt+I");
    GtkWidget *sizes = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(storage), sizes);
    g_signal_connect(sizes, "show", G_CALLBACK(storage_menu), d);
    g_object_bind_property(d->destination_hint, "visible", storage, "visible", G_BINDING_SYNC_CREATE);
    cc_toolbar_attach(d, strip);
    cc_shortcuts_refresh(d);
    d->rescale = rescale_workspace;
    install_keys(d, win);
    g_signal_connect(win, "close-request", G_CALLBACK(closing), d);
    home_screen(d);
    g_autofree char *last = NULL;
    if (!strcmp(d->project, "--smoke"))
        g_timeout_add(350, smoke_done, win);
    else if (*d->project)
        load_project(d, d->project);
    else if (g_file_get_contents(d->recent, &last, NULL, NULL) && *last)
        load_project(d, last);
    gtk_window_present(GTK_WINDOW(win));
}

#ifdef __linux__
#include <fontconfig/fontconfig.h>
#endif

static void register_font(const char *folder)
{
    const char *name = "RobotoMono-Regular-subset.ttf";
    g_autofree char *file = g_build_filename(folder, name, NULL);
    if (!g_file_test(file, G_FILE_TEST_IS_REGULAR)) {
        g_free(file);
#ifdef __APPLE__
        file = g_build_filename(folder, "..", "Resources", "share", "ccurate", name, NULL);
#else
        file = g_build_filename(folder, "..", "share", "ccurate", name, NULL);
#endif
        if (!g_file_test(file, G_FILE_TEST_IS_REGULAR))
            return;
    }
#ifdef __linux__
    FcConfigAppFontAddFile(NULL, (const FcChar8 *)file);
#elif PANGO_VERSION_CHECK(1, 56, 0)
    pango_font_map_add_font_file(pango_cairo_font_map_get_default(), file, NULL);
#endif
}

#ifdef __APPLE__
#include "../macos/bundle.h"
#endif

int main(int argc, char **argv)
{
#ifdef __APPLE__
    cc_macos_resources();
#endif
#ifdef G_OS_WIN32
    /* Some VM display adapters expose a graphics API without a usable
     * presentation surface. Honor a renderer chosen by the operator. */
    g_setenv("GSK_RENDERER", "cairo", FALSE);
#endif
    struct desk desk = {0};
    g_autoptr(GtkApplication) app =
        gtk_application_new("org.ccurate.desktop", G_APPLICATION_NON_UNIQUE);
    g_autofree char *path = NULL;
#ifdef __linux__
    path = g_file_read_link("/proc/self/exe", NULL);
#endif
    if (!path)
        path = g_find_program_in_path(argv[0]);
    g_autofree char *folder = g_path_get_dirname(path ? path : argv[0]);
    register_font(folder);
    g_autofree char *settings = g_build_filename(g_get_user_config_dir(), "ccurate", NULL);
    g_mkdir_with_parents(settings, 0700);
    desk.recent = g_build_filename(settings, "last-project", NULL);
#ifdef G_OS_WIN32
    desk.cli = g_build_filename(folder, "ccurate.exe", NULL);
#else
    desk.cli = g_build_filename(folder, "ccurate", NULL);
#endif
    desk.log = g_string_new("");
    desk.searches = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    desk.layouts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    desk.stats = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    desk.expanded = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    desk.sources = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    desk.project = argc > 1 && !strcmp(argv[1], "--smoke") ? g_strdup("--smoke")
                   : argc > 1                              ? g_canonicalize_filename(argv[1], NULL)
                                                           : g_strdup("");
    g_signal_connect(app, "activate", G_CALLBACK(activate), &desk);
    g_signal_connect(app, "window-removed", G_CALLBACK(cc_window_removed), &desk);
    int status = g_application_run(G_APPLICATION(app), 1, argv);
    forget_layout(&desk);
    release_project_cache();
    g_free(desk.log_path);
    g_ptr_array_unref(desk.sources);
    g_string_free(desk.log, TRUE);
    g_hash_table_unref(desk.stats);
    g_hash_table_unref(desk.searches);
    g_hash_table_unref(desk.layouts);
    g_free(desk.pending_name);
    g_free(desk.pending_layout);
    g_hash_table_unref(desk.expanded);
    g_free(desk.new_id);
    g_free(desk.name);
    g_free(desk.custom_font);
    g_free(desk.next_project);
    g_free(desk.recent);
    g_free(desk.cli);
    g_free(desk.dest);
    g_free(desk.target);
    g_free(desk.project);
    g_free(desk.selected);
    g_free(desk.selected_id);
    g_clear_object(&desk.style);
    return status;
}
