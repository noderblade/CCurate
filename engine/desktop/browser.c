#include "ui.h"

#define visible_count 100

static char *project_path(const char *folder, const char *path)
{
    g_autofree char *name = g_path_get_basename(path);
    return g_strconcat(folder, *folder ? "/" : "", name, NULL);
}

static void clear_marks(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    g_hash_table_remove_all(p->marks);
    g_clear_pointer(&p->batch_dest, g_free);
    render(p);
}

static void mark_state(struct page *p)
{
    guint n = g_hash_table_size(p->marks);
    if (p->impact_pending)
        p->serial++;
    p->impact_pending = p->impact_valid = FALSE;
    gtk_widget_set_visible(p->review, n != 0);
    gtk_button_set_label(GTK_BUTTON(p->apply), n ? "F5    Review marked" : "F5    Add to plan");
    if (n) {
        g_autofree char *msg = g_strdup_printf("%u marked    /    Enter an output folder below", n);
        gtk_label_set_text(GTK_LABEL(p->summary), msg);
        gtk_widget_set_tooltip_text(p->summary, msg);
    }
}

static void batch_destination(GtkEditable *entry, gpointer data)
{
    struct page *p = data;
    if (g_hash_table_size(p->marks)) {
        replace(&p->batch_dest, gtk_editable_get_text(entry));
        mark_state(p);
    }
}

static void mark_toggled(GtkCheckButton *button, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    if (gtk_check_button_get_active(button)) {
        if (!g_hash_table_size(p->marks)) {
            replace(&p->batch_dest, p->desk->dest);
            gtk_editable_set_text(GTK_EDITABLE(p->entry), p->batch_dest);
            gtk_entry_set_placeholder_text(GTK_ENTRY(p->entry), "Destination folder   /   Root");
        }
        g_hash_table_add(p->marks, g_strdup(path));
    } else {
        g_hash_table_remove(p->marks, path);
        if (!g_hash_table_size(p->marks)) {
            g_clear_pointer(&p->batch_dest, g_free);
            gtk_entry_set_placeholder_text(GTK_ENTRY(p->entry), "Relative output path");
            gtk_editable_set_text(GTK_EDITABLE(p->entry), "");
            if (p->selection && *p->selection) {
                g_autofree char *dest = project_path(p->desk->dest, p->selection);
                if (g_utf8_validate(dest, -1, NULL))
                    gtk_editable_set_text(GTK_EDITABLE(p->entry), dest);
            }
        }
    }
    mark_state(p);
}

/* Review and apply use precisely the same byte-wise order of original paths.
 * A change in the selection, destination or catalog invalidates the review. */
static GList *ordered_paths(struct page *p)
{
    return g_list_sort(g_hash_table_get_keys(p->marks), (GCompareFunc)g_strcmp0);
}

static void inspect_marks(GtkWidget *popover, gpointer data)
{
    struct page *p = data;
    GtkWidget *paths = column(NULL, 6);
    char **s = lookup(p->desk, p->id);
    caption(paths, "strong", "%s    /    %u marked", s ? s[label] : "",
            g_hash_table_size(p->marks));
    g_autoptr(GList) ordered = ordered_paths(p);
    for (GList *node = ordered; node; node = node->next) {
        g_autofree char *dest = project_path(p->batch_dest, node->data);
        caption(paths, "mono", "%s    →    %s", (char *)node->data, dest);
    }
    GtkWidget *scroller = scroll(NULL, paths);
    gtk_widget_set_size_request(scroller, 450, 230);
    gtk_popover_set_child(GTK_POPOVER(popover), scroller);
}

static void impact_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    p->impact_pending = FALSE;
    g_auto(GStrv) result = !error && lines[0] ? fields(lines[0], 5) : NULL;
    g_autofree char *msg = NULL;
    if (!result || strcmp(result[0], "impact")) {
        msg = g_utf8_make_valid(error ? error : "No selection estimate returned", -1);
    } else {
        g_autofree char *added = size_text(result[2]);
        g_autofree char *total = size_text(result[4]);
        msg =
            g_strdup_printf("+%s items    /    +%s    /    %s duplicates skipped    /    Total %s",
                            result[1], added, result[3], total);
        p->impact_valid = TRUE;
        gtk_button_set_label(GTK_BUTTON(p->apply), "F5    Confirm additions");
    }
    gtk_label_set_text(GTK_LABEL(p->summary), msg);
    gtk_widget_set_tooltip_text(p->summary, msg);
}

static void submit_marks(struct page *p)
{
    struct desk *d = p->desk;
    if (p->impact_pending || d->busy || d->loading || !p->table) {
        message(d, "Please wait for the pending operation");
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup(d->cli));
    g_ptr_array_add(args, g_strdup(p->impact_valid ? "add" : "impact"));
    g_ptr_array_add(args, g_strdup(d->project));
    g_ptr_array_add(args, g_strdup(p->id));
    g_autoptr(GList) ordered = ordered_paths(p);
    for (GList *node = ordered; node; node = node->next) {
        g_ptr_array_add(args, g_strdup(node->data));
        g_ptr_array_add(args, project_path(p->batch_dest, node->data));
    }
    g_ptr_array_add(args, NULL);
    if (p->impact_valid) {
        submit(d, NULL, changed, (const char **)args->pdata);
        mark_state(p);
    } else {
        p->impact_pending = TRUE;
        gtk_label_set_text(GTK_LABEL(p->summary), "Calculating net additions…");
        submit(d, p, impact_ready, (const char **)args->pdata);
    }
}

static void picked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    replace(&p->selection, path);
    replace(&p->selection_id, id);
    replace(&d->selected, path);
    replace(&d->selected_id, id);
    if (p->entry && !g_hash_table_size(p->marks)) {
        g_autofree char *name = g_path_get_basename(path);
        g_autofree char *dest = g_strconcat(d->dest, *d->dest ? "/" : "", name, NULL);
        if (g_utf8_validate(dest, -1, NULL))
            gtk_editable_set_text(GTK_EDITABLE(p->entry), dest);
        else
            gtk_editable_set_text(GTK_EDITABLE(p->entry), "");
    }
    GtkWidget *list = p->table;
    for (GtkWidget *w = gtk_widget_get_first_child(list); w; w = gtk_widget_get_next_sibling(w))
        gtk_widget_remove_css_class(w, "selected");
    gtk_widget_add_css_class(gtk_widget_get_parent(gtk_widget_get_parent(button)), "selected");
    int active = d->active;
    show(d, preview, NULL, lower_group);
    d->active = active;
}

void history(struct page *p, gboolean forward)
{
    GPtrArray *from = forward ? p->forward : p->back;
    GPtrArray *to = forward ? p->back : p->forward;
    if (!from->len)
        return;
    g_ptr_array_add(to, p->path);
    p->path = g_ptr_array_steal_index(from, from->len - 1);
    p->offset = 0;
    replace(&p->selection, NULL);
    render(p);
}

static void step(GtkWidget *button, gpointer data)
{
    history(data, !!g_object_get_data(G_OBJECT(button), "forward"));
}

static void navigate(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    g_ptr_array_add(p->back, g_strdup(p->path));
    g_ptr_array_set_size(p->forward, 0);
    replace(&p->path, g_object_get_data(G_OBJECT(button), "path"));
    p->offset = 0;
    replace(&p->selection, NULL);
    render(p);
}

static void find(GtkWidget *entry, gpointer data)
{
    struct page *p = data;
    replace(&p->path, gtk_editable_get_text(GTK_EDITABLE(entry)));
    p->offset = 0;
    replace(&p->selection, NULL);
    render(p);
}

void add_selected(struct page *p)
{
    struct desk *d = p->desk;
    if (g_hash_table_size(p->marks)) {
        submit_marks(p);
        return;
    }
    const char *id = p->type == files ? p->id : p->selection_id;
    if (!p->selection || !*p->selection || !p->entry || !lookup(d, id)) {
        message(d, "Select a file or folder first");
        return;
    }
    const char *dest = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!*dest) {
        message(d, "Enter a relative destination path");
        return;
    }
    request(d, NULL, changed, "add", d->project, id, p->selection, dest, NULL);
}

static void add_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    add_selected(data);
}

static void paginate(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (g_object_get_data(G_OBJECT(button), "back"))
        p->offset -= MIN(p->offset, visible_count);
    else
        p->offset += visible_count;
    render(p);
}

struct list_row {
    GtkWidget *cells[6];
    char *path, *source;
    guint64 numbers[6];
};

static void free_row(gpointer data)
{
    struct list_row *item = data;
    g_free(item->path);
    g_free(item->source);
    g_free(item);
}

static gint order_row(gconstpointer a, gconstpointer b, gpointer data)
{
    struct page *p = data;
    const struct list_row *x = g_object_get_data(G_OBJECT(a), "row");
    const struct list_row *y = g_object_get_data(G_OBJECT(b), "row");
    int key = ABS(p->sort_key) - 1;
    int result = 0;
    if (key == 1)
        result = strcmp(x->source, y->source);
    else if (key > 1)
        result = (x->numbers[key] > y->numbers[key]) - (x->numbers[key] < y->numbers[key]);
    if (!result)
        result = strcmp(x->path, y->path);
    return p->sort_key < 0 ? -result : result;
}

static void sort_page(struct page *p)
{
    if (!p->sort_key)
        return;
    GList *rows = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(p->table); w; w = gtk_widget_get_next_sibling(w))
        if (g_object_get_data(G_OBJECT(w), "row"))
            rows = g_list_prepend(rows, w);
    rows = g_list_sort_with_data(rows, order_row, p);
    GtkWidget *previous = NULL;
    for (GList *node = rows; node; node = node->next) {
        gtk_box_reorder_child_after(GTK_BOX(p->table), node->data, previous);
        previous = node->data;
    }
    g_list_free(rows);
}

static void reordered(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    int key = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "column"));
    p->sort_key = p->sort_key == key ? -key : key;
    sort_page(p);
    for (GtkWidget *w = gtk_widget_get_first_child(p->headings); w;
         w = gtk_widget_get_next_sibling(w)) {
        GtkButton *btn = g_object_get_data(G_OBJECT(w), "header");
        int id = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "column"));
        const char *title = g_object_get_data(G_OBJECT(btn), "title");
        g_autofree char *name = g_strconcat(title,
                                            p->sort_key == id    ? " ↑"
                                            : p->sort_key == -id ? " ↓"
                                                                 : "",
                                            NULL);
        gtk_button_set_label(btn, name);
    }
    message(p->desk, "Sorted the visible page. Click the same heading to reverse.");
}

static void resize_begin(GtkGestureDrag *drag, double x, double y, gpointer data)
{
    (void)data;
    (void)x;
    (void)y;
    GtkWidget *header =
        gtk_widget_get_parent(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(drag)));
    g_object_set_data(G_OBJECT(drag), "start", GINT_TO_POINTER(gtk_widget_get_width(header)));
}

static void resize_column(GtkGestureDrag *drag, double x, double y, gpointer data)
{
    struct page *p = data;
    (void)y;
    int start = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(drag), "start"));
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(drag), "key"));
    GtkWidget *header =
        gtk_widget_get_parent(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(drag)));
    p->widths[i] = CLAMP(start + (int)x, 52, 800);
    gtk_widget_set_size_request(header, p->widths[i], -1);
    for (GtkWidget *w = gtk_widget_get_first_child(p->table); w;
         w = gtk_widget_get_next_sibling(w)) {
        struct list_row *item = g_object_get_data(G_OBJECT(w), "row");
        if (item && item->cells[i])
            gtk_widget_set_size_request(item->cells[i], p->widths[i], -1);
    }
}

static void heading(struct page *p, int i, const char *title, int width)
{
    if (!p->widths[i])
        p->widths[i] = width;
    GtkWidget *cell = row(p->headings, 2);
    gtk_widget_set_hexpand(cell, i == 0);
    gtk_widget_set_hexpand_set(cell, TRUE);
    g_autofree char *name = g_strconcat(title,
                                        p->sort_key == i + 1      ? " ↑"
                                        : p->sort_key == -(i + 1) ? " ↓"
                                                                  : "",
                                        NULL);
    GtkWidget *btn = stretch(action(cell, name, "small", G_CALLBACK(reordered), p));
    gtk_widget_set_tooltip_text(btn, "Sort this page. Drag the divider to adjust column width.");
    g_object_set_data(G_OBJECT(cell), "header", btn);
    g_object_set_data(G_OBJECT(btn), "title", (gpointer)title);
    g_object_set_data(G_OBJECT(btn), "column", GINT_TO_POINTER(i + 1));
    gtk_widget_set_size_request(cell, p->widths[i], -1);
    GtkWidget *handle = put(cell, gtk_separator_new(GTK_ORIENTATION_VERTICAL), NULL);
    gtk_widget_set_size_request(handle, 4, 16);
    gtk_widget_set_cursor_from_name(handle, "col-resize");
    GtkGesture *drag = gtk_gesture_drag_new();
    g_object_set_data(G_OBJECT(drag), "key", GINT_TO_POINTER(i));
    g_signal_connect(drag, "drag-begin", G_CALLBACK(resize_begin), p);
    g_signal_connect(drag, "drag-update", G_CALLBACK(resize_column), p);
    gtk_widget_add_controller(handle, GTK_EVENT_CONTROLLER(drag));
}

static void listing(struct desk *d, struct page *p, char **lines, const char *error)
{
    clear_box(p->content);
    if (error) {
        caption(p->content, "gold", "%s", error);
        return;
    }
    p->headings = row(p->content, 8);
    heading(p, 0, "NAME", 160);
    gboolean content = p->type == search && !*p->id && !*p->path;
    if (p->type == search)
        heading(p, 1, "SOURCE", 120);
    heading(p, 2, "SIZE", 90);
    if (p->type != search || content) {
        heading(p, 3, "PATHS", 74);
        heading(p, 4, "SOURCES", 90);
        heading(p, 5, "PLAN", 76);
    }
    guint n = 0;
    GtkWidget *list = p->table = column(p->content, 0);
    for (char **line = lines; *line; line++) {
        gboolean is_find = p->type == search;
        g_auto(GStrv) entry = fields(*line, content ? 7 : is_find ? 4 : 10);
        if (!entry || strcmp(entry[0], is_find ? "match" : "row"))
            continue;
        n++;
        const char *path = entry[2];
        const char *id = is_find ? entry[1] : p->id;
        char **s = lookup(d, id);
        if (!s)
            continue;
        gboolean folder = !is_find && !strcmp(entry[1], "dir");
        GtkWidget *line_box = row(list, 8);
        GtkWidget *name_box = stretch(row(line_box, 4));
        g_autofree char *name = is_find ? g_strdup(path) : g_path_get_basename(path);
        g_autofree char *bytes = size_text(entry[3]);
        if (!is_find) {
            GtkWidget *check = put(name_box, gtk_check_button_new(), NULL);
            g_object_set_data_full(G_OBJECT(check), "path", g_strdup(path), g_free);
            gtk_check_button_set_active(GTK_CHECK_BUTTON(check),
                                        g_hash_table_contains(p->marks, path));
            gtk_widget_set_tooltip_text(check, "Mark for batch review");
            g_signal_connect(check, "toggled", G_CALLBACK(mark_toggled), p);
        }
        if (folder) {
            GtkWidget *open = action(name_box, "›", "gold", G_CALLBACK(navigate), p);
            g_object_set_data_full(G_OBJECT(open), "path", g_strdup(path), g_free);
            gtk_widget_set_tooltip_text(open, "Open folder");
        }
        GtkWidget *b =
            stretch(action(name_box, name, folder ? "gold" : "mono", G_CALLBACK(picked), p));
        g_object_set_data_full(G_OBJECT(b), "uuid", g_strdup(id), g_free);
        g_object_set_data_full(G_OBJECT(b), "path", g_strdup(path), g_free);
        struct list_row *item = g_new0(struct list_row, 1);
        g_object_set_data_full(G_OBJECT(line_box), "row", item, free_row);
        item->path = g_strdup(path);
        item->source = g_strdup(s[label]);
        item->numbers[2] = g_ascii_strtoull(entry[3], NULL, 10);
        item->cells[0] = name_box;
        if (is_find)
            item->cells[1] = caption(line_box, "link", "%s", s[label]);
        item->cells[2] = caption(line_box, "mono", "%s", folder ? "Folder" : bytes);
        if (content || !is_find) {
            int idx = content ? 4 : 5;
            gboolean valid = content || atoi(entry[4]);
            for (int j = 0; j < 3; j++)
                item->numbers[3 + j] = g_ascii_strtoull(entry[idx + j], NULL, 10);
            item->cells[3] = caption(line_box, "link", "%s", valid && !folder ? entry[idx] : "—");
            item->cells[4] =
                caption(line_box, "link", "%s", valid && !folder ? entry[idx + 1] : "—");
            gboolean planned = atoi(entry[idx + 2]);
            gboolean partial = !is_find && entry[10] && !strcmp(entry[10], "partial");
            item->cells[5] = caption(line_box,
                                     partial           ? "gold"
                                     : planned         ? "mint"
                                     : valid || folder ? "sub"
                                                       : "gold",
                                     "%s",
                                     partial           ? "Metadata missing"
                                     : planned         ? "Planned"
                                     : valid || folder ? "Outside"
                                                       : "Pending");
        }
        for (int j = 0; j < 6; j++) {
            if (item->cells[j]) {
                gtk_widget_set_size_request(item->cells[j], p->widths[j], -1);
                if (j)
                    gtk_label_set_max_width_chars(GTK_LABEL(item->cells[j]), 1);
            }
        }
        if (!is_find) {
            g_autofree char *details =
                g_strdup_printf("%s\n%s paths on %s sources\n"
                                "Modified (ns)   %s\nSHA-512    %s",
                                name, entry[5], entry[6], entry[8], entry[9]);
            g_autofree char *utf8 = g_utf8_make_valid(details, -1);
            gtk_widget_set_tooltip_text(b, utf8);
        }
        if (!g_strcmp0(p->selection, path) && (!is_find || !g_strcmp0(id, p->selection_id))) {
            gtk_widget_add_css_class(line_box, "selected");
            g_autofree char *basename = g_path_get_basename(path);
            g_autofree char *dest = g_strconcat(d->dest, *d->dest ? "/" : "", basename, NULL);
            if (!g_hash_table_size(p->marks) && g_utf8_validate(dest, -1, NULL))
                gtk_editable_set_text(GTK_EDITABLE(p->entry), dest);
        }
    }
    if (!n)
        caption(list, "sub", "No entries in this range");
    else
        sort_page(p);
    GtkWidget *footer = row(p->content, 8);
    if (p->offset) {
        GtkWidget *back = action(footer, "Previous", "border", G_CALLBACK(paginate), p);
        g_object_set_data(G_OBJECT(back), "back", GINT_TO_POINTER(1));
    }
    caption(footer, "small", "PAGE    %" G_GUINT64_FORMAT, 1 + p->offset / visible_count);
    if (n == visible_count)
        action(footer, "Next", "border", G_CALLBACK(paginate), p);
}

static void preview_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    GWeakRef *ref = data;
    g_autoptr(GObject) picture = g_weak_ref_get(ref);
    g_weak_ref_clear(ref);
    g_free(ref);
    g_autoptr(GBytes) bytes = NULL;
    if (g_subprocess_communicate_finish(G_SUBPROCESS(source), result, &bytes, NULL, NULL) &&
        picture && g_subprocess_get_successful(G_SUBPROCESS(source))) {
        g_autoptr(GdkTexture) texture = gdk_texture_new_from_bytes(bytes, NULL);
        if (texture) {
            gtk_picture_set_paintable(GTK_PICTURE(picture), GDK_PAINTABLE(texture));
            gtk_widget_set_visible(GTK_WIDGET(picture), TRUE);
        }
    }
}

static void load_preview(struct desk *d, GtkWidget *line, char **s, const char *path)
{
    g_autofree char *folder = g_path_get_dirname(d->cli);
#ifdef G_OS_WIN32
    g_autofree char *media = g_build_filename(folder, "ccurate-media.exe", NULL);
#else
    g_autofree char *media = g_build_filename(folder, "ccurate-media", NULL);
#endif
    g_autofree char *file = g_build_filename(s[root], path, NULL);
    g_autoptr(GSubprocess) child =
        g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL,
                         media, "preview", file, NULL);
    if (!child)
        return;
    GtkWidget *picture = put(line, gtk_picture_new(), NULL);
    gtk_widget_set_size_request(picture, 200, 150);
    gtk_widget_set_visible(picture, FALSE);
    GWeakRef *ref = g_new0(GWeakRef, 1);
    g_weak_ref_init(ref, G_OBJECT(picture));
    g_subprocess_communicate_async(child, NULL, NULL, preview_ready, ref);
}

static void locations(struct desk *d, struct page *p, char **lines, const char *error)
{
    if (error) {
        caption(p->content, "gold", "%s", error);
        return;
    }
    GtkWidget *line = row(p->content, 20);
    char **selected = lookup(d, p->path);
    if (selected && *selected[root])
        load_preview(d, line, selected, p->selection);
    GtkWidget *paths = stretch(column(line, 6));
    caption(paths, "small", "KNOWN LOCATIONS");
    for (char **item = lines; *item; item++) {
        g_auto(GStrv) entry = fields(*item, 4);
        if (!entry || strcmp(entry[0], "match"))
            continue;
        char **s = lookup(d, entry[1]);
        if (!s)
            continue;
        GtkWidget *r = row(paths, 10);
        caption(r, "link", "%s", s[label]);
        stretch(caption(r, "mono", "%s", entry[2]));
        g_autofree char *bytes = size_text(entry[3]);
        caption(r, "sub", "%s", bytes);
        caption(r, *s[root] ? "mint" : "sub", *s[root] ? "Online" : "Offline");
    }
}

static void toggle_pin(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    p->pinned = !p->pinned;
    if (!p->pinned)
        render(p);
    else
        gtk_button_set_label(GTK_BUTTON(button), "Pinned    /    Follow selection");
}

void filter_matches(struct desk *d, const char *a, const char *b)
{
    struct page *p = show(d, search, a, main_group);
    replace(&p->path, b);
    p->offset = 0;
    replace(&p->selection, NULL);
    render(p);
}

static void show_usage(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    struct page *tab = show(p->desk, usage, p->id, main_group);
    if (strcmp(tab->path, p->path)) {
        replace(&tab->path, p->path);
        render(tab);
    }
}

void browse(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *bar = p->header;
    if (p->type == preview) {
        if (!p->pinned) {
            replace(&p->path, d->selected_id);
            replace(&p->selection, d->selected);
        }
        char **s = lookup(d, p->path);
        if (!s) {
            caption(bar, "sub", "Select an indexed file to see its locations");
            return;
        }
        stretch(caption(bar, "strong", "%s    /    %s", s[label], p->selection));
        action(bar, p->pinned ? "Pinned    /    Follow selection" : "Pin", "border",
               G_CALLBACK(toggle_pin), p);
        request(d, p, locations, "locations", d->project, p->path, p->selection, NULL);
        return;
    }
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    if (p->type == files) {
        char **s = lookup(d, p->id);
        if (p->back->len)
            action(bar, "←", "border", G_CALLBACK(step), p);
        if (p->forward->len) {
            GtkWidget *forward = action(bar, "→", "border", G_CALLBACK(step), p);
            g_object_set_data(G_OBJECT(forward), "forward", GINT_TO_POINTER(1));
        }
        if (*p->path) {
            g_autofree char *parent = g_path_get_dirname(p->path);
            GtkWidget *up = action(bar, "↑", "border", G_CALLBACK(navigate), p);
            g_object_set_data_full(G_OBJECT(up), "path",
                                   g_strdup(!strcmp(parent, ".") ? "" : parent), g_free);
        }
        stretch(caption(bar, "strong", "%s    /    %s", s[label], p->path));
        action(bar, "Usage", "link", G_CALLBACK(show_usage), p);
        link_view(bar, d, scan, p->id, "Scan", "link");
        request(d, p, listing, "list", d->project, p->id, p->path, offset, "100", NULL);
    } else if (*p->id) {
        char **a = lookup(d, p->id), **b = lookup(d, p->path);
        caption(bar, "strong", "%s    /    %s", a[label],
                b ? b[label] : "One source, outside plan");
        if (b)
            request(d, p, listing, "pair", d->project, p->id, p->path, offset, "100", NULL);
        else if (!*p->path)
            request(d, p, listing, "single", d->project, p->id, offset, "100", NULL);
        else {
            caption(p->content, "gold", "Comparison source unavailable");
            return;
        }
    } else {
        GtkWidget *query = input(bar, "Search all catalogs, then press Enter", p->path);
        g_signal_connect(query, "activate", G_CALLBACK(find), p);
        gtk_widget_grab_focus(query);
        if (*p->path)
            request(d, p, listing, "search", d->project, p->path, offset, "100", NULL);
        else {
            caption(bar, "sub", "Distinct verified files");
            request(d, p, listing, "content", d->project, offset, "100", NULL);
        }
    }
    caption(p->content, "sub", "Loading catalog…");
    p->entry = input(p->actions,
                     g_hash_table_size(p->marks) ? "Destination folder   /   Root"
                                                 : "Relative output path",
                     p->batch_dest);
    p->apply = action(p->actions, "F5    Add to plan", "primary", G_CALLBACK(add_clicked), p);
    if (p->type == files) {
        GtkWidget *menu = put(p->review, gtk_menu_button_new(), NULL);
        gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Marked paths");
        GtkWidget *popover = gtk_popover_new();
        gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
        g_signal_connect(popover, "show", G_CALLBACK(inspect_marks), p);
        p->summary = stretch(caption(p->review, "mint", " "));
        action(p->review, "Clear", "border", G_CALLBACK(clear_marks), p);
        g_signal_connect(p->entry, "changed", G_CALLBACK(batch_destination), p);
        mark_state(p);
    }
}
