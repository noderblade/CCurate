#include "ui.h"

/* Expansion reads a catalog page on the worker pool. A branch owns a private
 * request token so expanding B never supersedes a pending A view or preview. */
static void free_branch(gpointer data)
{
    struct page *p = data;
    g_free(p->id);
    g_free(p->path);
    g_free(p->publication);
    g_free(p);
}

static void open_folder(GtkWidget *button, gpointer data)
{
    struct page *branch = data;
    const char *path = g_object_get_data(G_OBJECT(button), "folder-path");
    struct page *p = show(branch->desk, files, branch->id, main_group);
    if (!g_strcmp0(p->path, path)) {
        return;
    }
    replace(&p->path, path);
    g_clear_pointer(&p->folder_filter, g_free);
    g_clear_pointer(&p->selection, g_free);
    p->offset = 0;
    render(p);
}

static void list_branch(GtkWidget *button, gpointer data);
static GtkWidget *add_branch(struct desk *d, GtkWidget *parent, const char *id, const char *path,
                             const char *token);

/* Keep the exact path on the matching branch while its child query runs.
 * A late result cannot paint an old folder from a different source. */
void cc_focus_folders(GtkWidget *children, const char *path)
{
    for (GtkWidget *w = gtk_widget_get_first_child(children); w;
         w = gtk_widget_get_next_sibling(w)) {
        struct page *branch = g_object_get_data(G_OBJECT(w), "folder-branch");
        if (!branch) {
            continue;
        }
        size_t len = strlen(branch->path);
        gboolean parent =
            path &&
            (!len || (g_str_has_prefix(path, branch->path) && (!path[len] || path[len] == '/')));
        if (!parent && !g_object_get_data(G_OBJECT(branch->content), "focused-folder")) {
            continue;
        }
        GtkWidget *name = gtk_expander_get_label_widget(GTK_EXPANDER(w));
        if (parent && !path[len]) {
            gtk_widget_add_css_class(name, "selected");
        } else {
            gtk_widget_remove_css_class(name, "selected");
        }
        g_object_set_data_full(G_OBJECT(branch->content), "focused-folder",
                               parent ? g_strdup(path) : NULL, g_free);
        cc_focus_folders(branch->content, parent ? path : NULL);
    }
}

/* Catalog reads stay bounded. The marker requests the next batch as it
 * approaches the viewport. A collapsed or detached branch owns no callbacks. */
static gboolean near_branch_end(GtkWidget *marker, GdkFrameClock *clock, gpointer data)
{
    (void)clock;
    (void)data;
    g_object_set_data(G_OBJECT(marker), "checking", NULL);
    GtkWidget *view = gtk_widget_get_ancestor(marker, GTK_TYPE_SCROLLED_WINDOW);
    GtkWidget *owner = gtk_widget_get_ancestor(marker, GTK_TYPE_EXPANDER);
    struct page *p = owner ? g_object_get_data(G_OBJECT(owner), "folder-branch") : NULL;
    graphene_rect_t area;
    if (!p || !view || !gtk_widget_get_mapped(marker))
        return G_SOURCE_REMOVE;
    if (!gtk_widget_get_height(marker)) {
        g_object_set_data(G_OBJECT(marker), "checking", GINT_TO_POINTER(1));
        return G_SOURCE_CONTINUE;
    }
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(view));
    double start = gtk_adjustment_get_value(vertical);
    if (gtk_widget_compute_bounds(marker, p->desk->tree, &area) &&
        area.origin.y < start + gtk_adjustment_get_page_size(vertical) + 160 &&
        area.origin.y > start - 160)
        list_branch(NULL, p);
    return G_SOURCE_REMOVE;
}

static void check_end(GtkWidget *marker)
{
    if (!g_object_get_data(G_OBJECT(marker), "checking")) {
        g_object_set_data(G_OBJECT(marker), "checking", GINT_TO_POINTER(1));
        gtk_widget_add_tick_callback(marker, near_branch_end, NULL, NULL);
    }
}

static void loaded(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *last = gtk_widget_get_last_child(p->content);
    if (last && !g_object_get_data(G_OBJECT(last), "folder-branch"))
        gtk_box_remove(GTK_BOX(p->content), last);
    if (error) {
        caption(p->content, "gold", "%s", error);
        action(p->content, "Retry", "link", G_CALLBACK(list_branch), p);
        return;
    }
    gboolean more = FALSE;
    for (char **line = lines; *line; ++line) {
        g_auto(GStrv) entry = fields(*line, 2);
        if (!entry) {
            continue;
        }
        if (!strcmp(entry[0], "next")) {
            p->offset = g_ascii_strtoull(entry[1], NULL, 10);
            more = TRUE;
            break;
        }
        if (strcmp(entry[0], "folder")) {
            continue;
        }
        GtkWidget *child = add_branch(d, p->content, p->id, entry[1], p->publication);
        GtkWidget *item = row(NULL, 1);
        gtk_expander_set_label_widget(GTK_EXPANDER(child), item);
        g_autofree char *name = g_path_get_basename(entry[1]);
        GtkWidget *open = stretch(action(item, name, "link", G_CALLBACK(open_folder), p));
        gtk_widget_add_css_class(open, "branch");
        g_autofree char *display = g_utf8_make_valid(entry[1], -1);
        gtk_widget_set_tooltip_text(open, display);
        g_object_set_data_full(G_OBJECT(open), "folder-path", g_strdup(entry[1]), g_free);
    }
    cc_focus_folders(p->content, g_object_get_data(G_OBJECT(p->content), "focused-folder"));
    if (!more && !gtk_widget_get_first_child(p->content))
        caption(p->content, "sub", "No subfolders");
    if (more) {
        GtkWidget *marker = caption(p->content, "sub", "More folders…");
        GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(
            GTK_SCROLLED_WINDOW(d->tree_scroll));
        g_signal_connect_object(vertical, "value-changed", G_CALLBACK(check_end), marker,
                                G_CONNECT_SWAPPED);
        g_signal_connect_object(vertical, "changed", G_CALLBACK(check_end), marker,
                                G_CONNECT_SWAPPED);
        g_signal_connect(marker, "map", G_CALLBACK(check_end), NULL);
    }
}

static void list_branch(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    GtkWidget *last = gtk_widget_get_last_child(p->content);
    if (last && !g_object_get_data(G_OBJECT(last), "folder-branch"))
        gtk_box_remove(GTK_BOX(p->content), last);
    caption(p->content, "sub", "Reading catalog…");
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    request(p->desk, p, loaded, "folder-nodes", p->desk->project, p->id, p->path, start,
            p->publication, NULL);
}

static void expand_folder(GtkExpander *expander, GParamSpec *spec, gpointer data)
{
    (void)spec;
    struct page *p = data;
    g_autofree char *key = g_strconcat(p->id, ":", p->path, NULL);
    if (gtk_expander_get_expanded(expander)) {
        g_hash_table_add(p->desk->expanded, g_strdup(key));
        if (!gtk_widget_get_first_child(p->content)) {
            list_branch(NULL, p);
        }
    } else {
        g_hash_table_remove(p->desk->expanded, key);
        ++p->serial;
        p->offset = 0;
        clear_box(p->content);
    }
}

static GtkWidget *add_branch(struct desk *d, GtkWidget *parent, const char *id, const char *path,
                             const char *token)
{
    struct page *p = g_new0(struct page, 1);
    p->desk = d;
    p->type = files;
    p->id = g_strdup(id);
    p->path = g_strdup(path);
    p->publication = g_strdup(token);
    p->box = put(parent, gtk_expander_new(*path ? NULL : "Folders"), "branch");
    p->content = column(NULL, 1);
    gtk_widget_set_margin_start(p->content, 12);
    gtk_expander_set_child(GTK_EXPANDER(p->box), p->content);
    g_object_set_data_full(G_OBJECT(p->box), "folder-branch", p, free_branch);
    g_signal_connect(p->box, "notify::expanded", G_CALLBACK(expand_folder), p);
    g_autofree char *key = g_strconcat(id, ":", path, NULL);
    if (g_hash_table_contains(d->expanded, key)) {
        gtk_expander_set_expanded(GTK_EXPANDER(p->box), TRUE);
    }
    return p->box;
}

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
    (void)keys;
    (void)code;
    if (key == GDK_KEY_Menu || (key == GDK_KEY_F10 && (state & GDK_SHIFT_MASK))) {
        gtk_menu_button_popup(GTK_MENU_BUTTON(data));
        return TRUE;
    }
    return FALSE;
}

static void open_source(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    const char *id = g_object_get_data(G_OBJECT(button), "id");
    int type = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "view"));
    gboolean beside = g_object_get_data(G_OBJECT(button), "beside") != NULL;
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    if (beside) {
        cc_open_beside(d, type, id);
    } else {
        show(d, type, id, main_group);
    }
}

void cc_source_actions(struct desk *d, GtkWidget *name, GtkWidget *details, char **source)
{
    GtkWidget *menu = put(name, gtk_menu_button_new(), "branch");
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "⋮");

    gtk_widget_set_tooltip_text(menu, "Open a source view here or to the side");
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
    GtkGesture *right = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right), GDK_BUTTON_SECONDARY);
    g_signal_connect(right, "pressed", G_CALLBACK(source_context), menu);
    gtk_widget_add_controller(name, GTK_EVENT_CONTROLLER(right));
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect_object(keys, "key-pressed", G_CALLBACK(source_menu_key), menu, 0);
    gtk_widget_add_controller(gtk_widget_get_ancestor(name, GTK_TYPE_EXPANDER), keys);
    if (!missing && g_strv_length(source) > publication_token) {
        add_branch(d, details, source[uuid], "", source[publication_token]);
    }
}

/* Expanded nodes use their exact path and source UUID. Arbitrary filename
 * bytes never become GKeyFile keys. */
void cc_capture_folders(struct desk *d, GKeyFile *key)
{
    GHashTableIter iter;
    gpointer value;
    guint n = 0;
    g_hash_table_iter_init(&iter, d->expanded);
    while (g_hash_table_iter_next(&iter, &value, NULL)) {
        const char *s = value;
        if (strlen(s) > 36 && s[36] == ':') {
            g_autofree char *name = g_strdup_printf("path%u", n++);
            g_autofree char *raw = g_base64_encode((const guchar *)s, strlen(s));
            g_key_file_set_string(key, "folders", name, raw);
        }
    }
    g_key_file_set_integer(key, "folders", "count", n);
    if (d->tree)
        g_key_file_set_integer(
            key, "ui", "source-units",
            GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(d->tree), "source-units")));
}

void cc_restore_folders(struct desk *d, GKeyFile *key)
{
    guint units = g_key_file_get_integer(key, "ui", "source-units", NULL);
    g_object_set_data(G_OBJECT(d->tree), "source-units", GUINT_TO_POINTER(units < 3 ? units : 0));
    int count = g_key_file_get_integer(key, "folders", "count", NULL);
    for (int i = 0; i < count; ++i) {
        g_autofree char *name = g_strdup_printf("path%d", i);
        g_autofree char *raw = g_key_file_get_string(key, "folders", name, NULL);
        if (!raw) {
            break;
        }
        gsize len = 0;
        g_autofree guchar *data = g_base64_decode(raw, &len);
        if (len >= 37 && data[36] == ':' && !memchr(data, 0, len)) {
            g_autofree char *id = g_strndup((char *)data, 36);
            if (lookup(d, id)) {
                g_hash_table_add(d->expanded, g_strndup((char *)data, len));
            }
        }
    }
}
