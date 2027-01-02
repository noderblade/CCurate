#include "ui.h"
#include "attempts.h"
#include "icons.h"
#include "links.h"

static void source_context(GtkGestureClick *gesture, int count, double x, double y, gpointer data)
{
    (void)x;
    (void)y;
    if (count == 1) {
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        gtk_menu_button_popup(GTK_MENU_BUTTON(data));
    }
}

static gboolean source_menu_key(GtkEventControllerKey *keys, guint key, guint code,
                                GdkModifierType state, gpointer data)
{
    (void)code;
    (void)keys;
    if (key == GDK_KEY_Menu || (key == GDK_KEY_F10 && (state & GDK_SHIFT_MASK))) {
        gtk_menu_button_popup(GTK_MENU_BUTTON(data));
        return TRUE;
    }
    return FALSE;
}

/* GtkMenuButton normally returns focus to its own button on Escape.
 * For a source context menu, return to the source instead. */
static gboolean source_menu_escape(GtkEventControllerKey *keys, guint key, guint code,
                                   GdkModifierType state, gpointer data)
{
    (void)code;
    (void)state;
    if (key != GDK_KEY_Escape)
        return FALSE;
    GtkWidget *menu = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    gtk_popover_popdown(GTK_POPOVER(menu));
    gtk_widget_grab_focus(GTK_WIDGET(data));
    return TRUE;
}

static void open_source(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    const char *id = g_object_get_data(G_OBJECT(button), "id");
    int type = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "view"));
    gboolean beside = g_object_get_data(G_OBJECT(button), "beside") != NULL;
    GtkWidget *menu = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    if (menu)
        gtk_popover_popdown(GTK_POPOVER(menu));
    if (g_object_get_data(G_OBJECT(button), "remove")) {
        cc_review_removal(show(d, source_details, id, main_group));
    } else if (beside) {
        cc_open_beside(d, type, id);
    } else if (type == files) {
        cc_open_source_root(d, id);
    } else {
        show(d, type, id, main_group);
    }
}

static void source_actions(struct desk *d, GtkWidget *name, char **source)
{
    GtkWidget *menu = put(name, gtk_menu_button_new(), "branch");
    gtk_menu_button_set_child(GTK_MENU_BUTTON(menu), cc_icon("view-more-symbolic"));

    g_autofree char *hint = g_strdup_printf("Source actions    /    %s    (Shift+F10)", source[label]);
    cc_control_name(menu, hint);
    GtkWidget *popover = gtk_popover_new();
    GtkWidget *options = column(NULL, 5);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
    cc_menu_content(popover, options);
    caption(options, "strong", "%s", source[label]);
    caption(options, "mono", "%s", source[uuid]);
    gboolean missing = !g_strcmp0(source[field_count], "missing");
    const char *titles[] = {"Files", "Disk Usage", missing ? "Locate catalog" : "Scan", "Details"};
    const enum view types[] = {files, usage, scan, source_details};
    for (guint i = 0; i < G_N_ELEMENTS(titles); ++i) {
        if (missing && (types[i] == files || types[i] == usage)) {
            continue;
        }
        GtkWidget *line = row(options, 4);
        for (int j = 0; j < 2; ++j) {
            GtkWidget *b = action(line, j ? "Open to the side" : titles[i], j ? "border" : "link",
                                  G_CALLBACK(open_source), d);
            if (!j) {
                stretch(b);
            }
            g_object_set_data(G_OBJECT(b), "view", GINT_TO_POINTER(types[i]));
            g_object_set_data(G_OBJECT(b), "beside", GINT_TO_POINTER(j));
            g_object_set_data_full(G_OBJECT(b), "id", g_strdup(source[uuid]), g_free);
        }
    }
    put(options, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    GtkWidget *remove = action(options, "Remove from project…", "border", G_CALLBACK(open_source), d);
    cc_button_icon(remove, "list-remove-symbolic");
    gtk_widget_set_tooltip_text(remove, "Review dependencies. Keep the catalog and original files.");
    g_object_set_data(G_OBJECT(remove), "remove", GINT_TO_POINTER(1));
    g_object_set_data_full(G_OBJECT(remove), "id", g_strdup(source[uuid]), g_free);
    GtkGesture *right = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right), GDK_BUTTON_SECONDARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(right), GTK_PHASE_CAPTURE);
    g_signal_connect_object(right, "pressed", G_CALLBACK(source_context), menu, 0);
    gtk_widget_add_controller(name, GTK_EVENT_CONTROLLER(right));
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect_object(keys, "key-pressed", G_CALLBACK(source_menu_key), menu, 0);
    gtk_widget_add_controller(name, keys);
    GtkEventController *escape = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(escape, GTK_PHASE_CAPTURE);
    g_signal_connect_object(escape, "key-pressed", G_CALLBACK(source_menu_escape),
                            gtk_widget_get_first_child(name), 0);
    gtk_widget_add_controller(popover, escape);
}

static void toggle_statistics(GtkToggleButton *button, gpointer data)
{
    struct desk *d = data;
    const char *id = g_object_get_data(G_OBJECT(gtk_widget_get_parent(GTK_WIDGET(button))),
                                       "source-id");
    GtkWidget *details = g_object_get_data(G_OBJECT(button), "statistics");
    gboolean active = gtk_toggle_button_get_active(button);
    if (active)
        g_hash_table_add(d->expanded, g_strdup(id));
    else
        g_hash_table_remove(d->expanded, id);
    gtk_widget_set_visible(details, active);
}

/* The primary control always goes to Files (or Locate for a missing
 * catalog). Statistics and source commands have separate hit targets. */
void cc_source_row(struct desk *d, char **s, guint index)
{
    gboolean missing = !g_strcmp0(s[field_count], "missing");
    gboolean stale = !g_strcmp0(s[field_count], "changed");
    gboolean conflict = binding_conflict(s);
    const char *status = missing    ? "Missing"
                         : conflict ? "Check mount"
                         : stale    ? "Changed"
                                    : connection_label(s);
    GtkWidget *line = row(d->tree, 2);
    g_object_set_data_full(G_OBJECT(line), "source-id", g_strdup(s[uuid]), g_free);
    GtkWidget *open = stretch(put(line, gtk_button_new(), "branch"));
    GtkWidget *name = row(NULL, 6);
    gtk_widget_set_can_target(name, FALSE);
    gtk_button_set_child(GTK_BUTTON(open), name);
    if (index < 26)
        caption(name, "link", "%c", 'A' + index);
    else
        caption(name, "link", "%u", index + 1);
    GtkWidget *identity = stretch(column(name, 0));
    caption(identity, "strong", "%s", s[label]);
    caption(identity, conflict || missing || stale ? "gold" : *s[root] ? "mint" : "sub", "%s", status);
    g_autofree char *hint = g_strdup_printf("%s    /    %s    /    %s",
                                            missing ? "Locate catalog" : "Open Files",
                                            s[label], status);
    cc_control_name(open, hint);
    g_object_set_data(G_OBJECT(open), "view", GINT_TO_POINTER(missing ? scan : files));
    g_object_set_data_full(G_OBJECT(open), "id", g_strdup(s[uuid]), g_free);
    g_signal_connect(open, "clicked", G_CALLBACK(open_source), d);
    cc_attach_refresh(d, s[uuid], line);
    if (!missing) {
        if (g_strv_length(s) > overlapping_root) {
            GtkWidget *warning =
                link_view(d->tree, d, source_details, s[uuid], "Overlapping root", "gold");
            g_object_set_data_full(G_OBJECT(warning), "explorer-source", g_strdup(s[uuid]), g_free);
            gtk_widget_set_tooltip_text(warning, s[overlapping_root]);
            cc_button_icon(warning, "dialog-warning-symbolic");
        }
        GtkWidget *details = column(d->tree, 1);
        g_object_set_data_full(G_OBJECT(details), "explorer-source", g_strdup(s[uuid]), g_free);
        gboolean expanded = g_hash_table_contains(d->expanded, s[uuid]);
        gtk_widget_set_visible(details, expanded);
        GtkWidget *toggle = put(line, gtk_toggle_button_new(), "branch");
        gtk_button_set_child(GTK_BUTTON(toggle), cc_icon("cc-statistics"));
        g_autofree char *title = g_strdup_printf("Show source statistics    /    %s", s[label]);
        cc_control_name(toggle, title);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle), expanded);
        g_object_set_data(G_OBJECT(toggle), "statistics", details);
        g_signal_connect(toggle, "toggled", G_CALLBACK(toggle_statistics), d);
        cc_statistics_source(details, d, s);
        g_autofree char *db = size_text(s[catalog_size]);
        if (g_strv_length(s) > scan_timestamp && !strcmp(s[scan_timestamp], "0"))
            caption(details, "gold", "Scan required");
        if (atoi(s[pending]))
            caption(details, "gold", "%s unverified files", s[pending]);
        caption(details, "sub", "Catalog    %s", db);
    }
    source_actions(d, line, s);
}
