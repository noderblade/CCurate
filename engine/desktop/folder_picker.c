/* The picker can only populate a field. It owns neither a project operation
 * nor a confirmation. Loading a folder never opens a child or follows links. */
#include "folder_picker.h"

enum { picker_page = 100 };

struct picker {
    GtkWidget *window, *path, *list, *status;
    GWeakRef destination;
    GCancellable *reading;
    GPtrArray *dirs;
    guint offset;
};

struct listing {
    GWeakRef window;
    char *path;
    gboolean accept;
};

static void stop(struct picker *p)
{
    if (p->reading)
        g_cancellable_cancel(p->reading);
    g_clear_object(&p->reading);
}

static void dispose_picker(gpointer data)
{
    struct picker *p = data;
    stop(p);
    g_weak_ref_clear(&p->destination);
    g_clear_pointer(&p->dirs, g_ptr_array_unref);
    g_free(p);
}

static void release_listing(gpointer data)
{
    struct listing *request_data = data;
    g_weak_ref_clear(&request_data->window);
    g_free(request_data->path);
    g_free(request_data);
}

static gint by_name(gconstpointer a, gconstpointer b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void read_folder(GTask *task, gpointer source_object, gpointer data,
                        GCancellable *cancel)
{
    (void)source_object;
    const struct listing *request_data = data;
    g_autoptr(GFile) folder = g_file_new_for_path(request_data->path);
    g_autoptr(GError) error = NULL;
    g_autoptr(GFileInfo) info = g_file_query_info(folder, "standard::type,standard::is-symlink",
                                     G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, &error);
    if (!info)
        goto failed;
    if (g_file_info_get_is_symlink(info) || g_file_info_get_file_type(info) != G_FILE_TYPE_DIRECTORY) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_DIRECTORY,
                                "Select a real folder instead of a file or link.");
        return;
    }
    GFileEnumerator *items = g_file_enumerate_children(folder, "standard::type,standard::name",
                                      G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, &error);
    if (!items)
        goto failed;
    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
    while (!request_data->accept && !g_cancellable_is_cancelled(cancel)) {
        GFileInfo *child = g_file_enumerator_next_file(items, cancel, &error);
        if (!child)
            break;
        if (g_file_info_get_file_type(child) == G_FILE_TYPE_DIRECTORY)
            g_ptr_array_add(names, g_strdup(g_file_info_get_name(child)));
        g_object_unref(child);
    }
    g_object_unref(items);
    if (error) {
        g_ptr_array_unref(names);
        goto failed;
    }
    if (!g_cancellable_is_cancelled(cancel))
        g_ptr_array_sort(names, by_name);
    g_task_return_pointer(task, names, (GDestroyNotify)g_ptr_array_unref);
    return;
failed:
    g_task_return_error(task, g_steal_pointer(&error));
}

static void inspect(struct picker *p, gboolean accept);
static void show_folders(struct picker *p);

static void change_folder(GtkWidget *button, gpointer data)
{
    struct picker *p = data;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->path));
    const char *name = g_object_get_data(G_OBJECT(button), "folder-name");
    g_autofree char *new_path = name ? g_build_filename(path, name, NULL) :
                                      g_path_get_dirname(path);
    gtk_editable_set_text(GTK_EDITABLE(p->path), new_path);
    inspect(p, FALSE);
}

static void paginate(GtkWidget *button, gpointer data)
{
    struct picker *p = data;
    p->offset = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "offset"));
    show_folders(p);
}

static void show_folders(struct picker *p)
{
    clear_box(p->list);
    guint n = p->dirs->len;
    guint end = p->offset + MIN(n - p->offset, (guint)picker_page);
    GtkWidget *bar = row(p->list, 6);
    if (p->offset) {
        GtkWidget *back = action(bar, "Previous", "link", G_CALLBACK(paginate), p);
        g_object_set_data(G_OBJECT(back), "offset", GUINT_TO_POINTER(p->offset - picker_page));
    }
    if (n)
        caption(bar, "sub", "%u–%u of %u folders", p->offset + 1, end, n);
    else
        caption(bar, "sub", "No subfolders.");
    if (end < n) {
        GtkWidget *next = action(bar, "Next", "link", G_CALLBACK(paginate), p);
        g_object_set_data(G_OBJECT(next), "offset", GUINT_TO_POINTER(end));
    }
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->path));
    for (guint i = p->offset; i < end; ++i) {
        const char *name = g_ptr_array_index(p->dirs, i);
        g_autofree char *shown = cc_display_path(name);
        GtkWidget *child = action(p->list, shown, "link", G_CALLBACK(change_folder), p);
        if (!g_utf8_validate(name, -1, NULL) || strpbrk(name, "\r\n")) {
            gtk_widget_set_sensitive(child, FALSE);
            gtk_widget_set_tooltip_text(child, "Use the CLI to select this byte-exact path.");
        } else {
            g_autofree char *full = g_build_filename(path, name, NULL);
            gtk_widget_set_tooltip_text(child, full);
            g_object_set_data(G_OBJECT(child), "folder-name", (gpointer)name);
        }
    }
}

static void loaded(GObject *source_object, GAsyncResult *result, gpointer data)
{
    (void)source_object;
    (void)data;
    GTask *task = G_TASK(result);
    struct listing *request_data = g_task_get_task_data(task);
    g_autoptr(GObject) dialog = g_weak_ref_get(&request_data->window);
    struct picker *p = dialog ? g_object_get_data(dialog, "picker") : NULL;
    if (!p || g_task_get_cancellable(task) != p->reading ||
        !gtk_widget_get_visible(p->window))
        return;
    g_clear_object(&p->reading);
    g_autoptr(GError) error = NULL;
    g_autoptr(GPtrArray) dirs = g_task_propagate_pointer(task, &error);
    if (error) {
        gtk_label_set_text(GTK_LABEL(p->status), error->message);
        gtk_widget_set_tooltip_text(p->status, error->message);
        gtk_widget_grab_focus(p->path);
        return;
    }
    if (request_data->accept) {
        g_autoptr(GObject) destination = g_weak_ref_get(&p->destination);
        if (destination && gtk_widget_get_root(GTK_WIDGET(destination))) {
            gtk_editable_set_text(GTK_EDITABLE(destination), request_data->path);
            gtk_widget_set_tooltip_text(GTK_WIDGET(destination), request_data->path);
            gtk_widget_grab_focus(GTK_WIDGET(destination));
        }
        gtk_window_destroy(GTK_WINDOW(p->window));
        return;
    }
    p->dirs = g_steal_pointer(&dirs);
    p->offset = 0;
    gtk_label_set_text(GTK_LABEL(p->status), "Hidden folders included. Links are omitted.");
    gtk_widget_set_tooltip_text(p->status, request_data->path);
    show_folders(p);
}

static void clear_listing(struct picker *p)
{
    stop(p);
    clear_box(p->list);
    g_clear_pointer(&p->dirs, g_ptr_array_unref);
}

static void inspect(struct picker *p, gboolean accept)
{
    clear_listing(p);
    gtk_widget_set_tooltip_text(p->status, NULL);
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->path));
    if (!g_path_is_absolute(path) || strpbrk(path, "\r\n")) {
        gtk_label_set_text(GTK_LABEL(p->status), "Enter an absolute path to a mounted folder.");
        gtk_widget_grab_focus(p->path);
        return;
    }
    gtk_label_set_text(GTK_LABEL(p->status), "Reading folder…");
    p->reading = g_cancellable_new();
    struct listing *request_data = g_new0(struct listing, 1);
    request_data->accept = accept;
    request_data->path = g_strdup(path);
    g_weak_ref_init(&request_data->window, G_OBJECT(p->window));
    g_autoptr(GTask) task = g_task_new(NULL, p->reading, loaded, NULL);
    g_task_set_task_data(task, request_data, release_listing);
    g_task_run_in_thread(task, read_folder);
}

static void path_changed(GtkEditable *entry, gpointer data)
{
    struct picker *p = data;
    clear_listing(p);
    gtk_widget_set_tooltip_text(p->status, NULL);
    gtk_label_set_text(GTK_LABEL(p->status), "Press Enter to list this location.");
    gtk_widget_set_tooltip_text(p->path, gtk_editable_get_text(entry));
}

static void enter(GtkWidget *button, gpointer data)
{
    (void)button;
    inspect(data, FALSE);
}

static void accept_folder(GtkWidget *button, gpointer data)
{
    (void)button;
    inspect(data, TRUE);
}

static void cancel_folder(GtkWidget *button, gpointer data)
{
    (void)button;
    struct picker *p = data;
    stop(p);
    gtk_window_destroy(GTK_WINDOW(p->window));
}

static gboolean folder_key(GtkEventControllerKey *keys, guint key, guint code,
                           GdkModifierType modifiers, gpointer data)
{
    (void)keys;
    (void)code;
    if (key == GDK_KEY_Escape)
        cancel_folder(NULL, data);
    else if ((key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) &&
             (modifiers & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK)) == GDK_CONTROL_MASK)
        accept_folder(NULL, data);
    else
        return FALSE;
    return TRUE;
}

void cc_show_picker(GtkWidget *entry, GCallback system_picker)
{
    if (!entry || !gtk_widget_get_root(entry))
        return;
    struct picker *p = g_new0(struct picker, 1);
    p->window = gtk_window_new();
    g_weak_ref_init(&p->destination, G_OBJECT(entry));
    g_object_set_data_full(G_OBJECT(p->window), "picker", p, dispose_picker);
    gtk_window_set_title(GTK_WINDOW(p->window), "Choose a mounted folder");
    gtk_window_set_transient_for(GTK_WINDOW(p->window), GTK_WINDOW(gtk_widget_get_root(entry)));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(p->window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(p->window), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(p->window), 620, 480);
    gtk_widget_add_css_class(p->window, "cc");
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_window_set_child(GTK_WINDOW(p->window), box);
    caption(box, "strong", "Choose a folder    /    No files will be written");
    GtkWidget *bar = row(box, 6);
    action(bar, "Up", "border", G_CALLBACK(change_folder), p);
    const char *current_path = gtk_editable_get_text(GTK_EDITABLE(entry));
    p->path = input(bar, "Absolute folder path", *current_path ? current_path : g_get_home_dir());
    action(bar, "Go", "border", G_CALLBACK(enter), p);
    GtkWidget *system = action(bar, "System picker…", "border", system_picker, p->path);
    g_object_set_data(G_OBJECT(system), "mode", GINT_TO_POINTER(GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER));
    p->status = caption(box, "sub", "Reading folder…");
    gtk_label_set_wrap(GTK_LABEL(p->status), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(p->status), 64);
    gtk_label_set_ellipsize(GTK_LABEL(p->status), PANGO_ELLIPSIZE_NONE);
    p->list = column(NULL, 3);
    scroll(box, p->list);
    g_signal_connect(p->path, "activate", G_CALLBACK(enter), p);
    g_signal_connect(p->path, "changed", G_CALLBACK(path_changed), p);
    GtkWidget *footer = row(box, 8);
    action(footer, "Cancel", "border", G_CALLBACK(cancel_folder), p);
    action(footer, "Use this folder    Ctrl+Enter", "primary", G_CALLBACK(accept_folder), p);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(folder_key), p);
    gtk_widget_add_controller(p->window, keys);
    g_object_set_data(G_OBJECT(p->window), "folder-path", p->path);
    g_object_set_data(G_OBJECT(p->window), "folder-keys", keys);
    gtk_window_present(GTK_WINDOW(p->window));
    gtk_widget_grab_focus(p->path);
    gtk_widget_set_tooltip_text(p->path, gtk_editable_get_text(GTK_EDITABLE(p->path)));
    inspect(p, FALSE);
}
