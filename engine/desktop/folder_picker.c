/* The picker can only populate a field. It owns neither a project operation
 * nor a confirmation. Loading a folder never opens a child or follows links. */
#include "folder_picker.h"

#include "icons.h"

/* Store only sorted raw names. GtkListView asks for objects as rows enter
 * the viewport. Weak pointers preserve identity while a row is in use. */
struct picker_name {
    GFileInfo *item;
    gboolean folder;
    char name[];
};

static void release_name(gpointer data)
{
    struct picker_name *entry = data;
    if (entry->item)
        g_object_remove_weak_pointer(G_OBJECT(entry->item), (gpointer *)&entry->item);
    g_free(entry);
}

typedef struct {
    GObject parent;
    GPtrArray *names;
} PickerModel;

typedef GObjectClass PickerModelClass;

static GType item_type(GListModel *model)
{
    (void)model;
    return G_TYPE_FILE_INFO;
}

static guint item_count(GListModel *model)
{
    return ((PickerModel *)model)->names->len;
}

static gpointer get_item(GListModel *model, guint index)
{
    if (index >= item_count(model))
        return NULL;
    struct picker_name *entry = g_ptr_array_index(((PickerModel *)model)->names, index);
    if (entry->item)
        return g_object_ref(entry->item);
    entry->item = g_file_info_new();
    g_file_info_set_name(entry->item, entry->name);
    g_file_info_set_file_type(entry->item, entry->folder ? G_FILE_TYPE_DIRECTORY :
                                                        G_FILE_TYPE_REGULAR);
    g_object_add_weak_pointer(G_OBJECT(entry->item), (gpointer *)&entry->item);
    return entry->item;
}

static void model_iface(GListModelInterface *iface)
{
    iface->get_item_type = item_type;
    iface->get_n_items = item_count;
    iface->get_item = get_item;
}

static GType picker_model_get_type(void);
G_DEFINE_TYPE_WITH_CODE(PickerModel, picker_model, G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(G_TYPE_LIST_MODEL, model_iface))

static void finalize_model(GObject *object)
{
    g_clear_pointer(&((PickerModel *)object)->names, g_ptr_array_unref);
    G_OBJECT_CLASS(picker_model_parent_class)->finalize(object);
}

static void picker_model_class_init(PickerModelClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = finalize_model;
}

static void picker_model_init(PickerModel *model)
{
    (void)model;
}

struct picker {
    GtkWidget *window, *path, *list, *status;
    GWeakRef destination;
    GCancellable *reading;
    gboolean files;
};

struct listing {
    GWeakRef window;
    char *path;
    gboolean accept, files;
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
    const struct picker_name *x = *(struct picker_name *const *)a;
    const struct picker_name *y = *(struct picker_name *const *)b;
    return x->folder == y->folder ? strcmp(x->name, y->name) : y->folder - x->folder;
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
    if (request_data->files && request_data->accept && !g_file_info_get_is_symlink(info) &&
        g_file_info_get_file_type(info) == G_FILE_TYPE_REGULAR) {
        g_task_return_pointer(task, g_ptr_array_new(), (GDestroyNotify)g_ptr_array_unref);
        return;
    }
    if (g_file_info_get_is_symlink(info) ||
        g_file_info_get_file_type(info) != G_FILE_TYPE_DIRECTORY) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_DIRECTORY,
                                request_data->files ? "Choose a regular file or folder." :
                                                     "Choose a real folder.");
        return;
    }
    GFileEnumerator *items = g_file_enumerate_children(folder, "standard::type,standard::name,standard::is-symlink",
                                      G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, &error);
    if (!items)
        goto failed;
    GPtrArray *names = g_ptr_array_new_with_free_func(release_name);
    while (!request_data->accept && !g_cancellable_is_cancelled(cancel)) {
        GFileInfo *child = g_file_enumerator_next_file(items, cancel, &error);
        if (!child)
            break;
        GFileType type = g_file_info_get_file_type(child);
        if (!g_file_info_get_is_symlink(child) &&
            (type == G_FILE_TYPE_DIRECTORY || (request_data->files && type == G_FILE_TYPE_REGULAR))) {
            const char *name = g_file_info_get_name(child);
            size_t length = strlen(name) + 1;
            struct picker_name *entry = g_malloc(sizeof(*entry) + length);
            entry->item = NULL;
            entry->folder = type == G_FILE_TYPE_DIRECTORY;
            memcpy(entry->name, name, length);
            g_ptr_array_add(names, entry);
        }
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

static void edited_path(GtkEditable *entry, gpointer data)
{
    (void)data;
    g_object_set_data(G_OBJECT(entry), "picked-path", NULL);
    gtk_widget_set_tooltip_text(GTK_WIDGET(entry), gtk_editable_get_text(entry));
}

const char *cc_picked_path(GtkWidget *entry)
{
    const char *raw = g_object_get_data(G_OBJECT(entry), "picked-path");
    return raw ? raw : gtk_editable_get_text(GTK_EDITABLE(entry));
}

/* The picker can present a name GTK cannot edit losslessly. Keep the
 * selected bytes separately. Any actual edit is a new literal path. */
void cc_set_picked_path(GtkWidget *entry, const char *path)
{
    if (!g_object_get_data(G_OBJECT(entry), "tracks-picked-path")) {
        g_signal_connect(entry, "changed", G_CALLBACK(edited_path), NULL);
        g_object_set_data(G_OBJECT(entry), "tracks-picked-path", GINT_TO_POINTER(1));
    }
    char *raw = g_strdup(path);
#ifdef G_OS_WIN32
    g_autofree char *display = g_strdup(path);
#else
    g_autofree char *display = cc_display_path(path);
#endif
    gtk_editable_set_text(GTK_EDITABLE(entry), display);
    gtk_widget_set_tooltip_text(entry, display);
    g_object_set_data_full(G_OBJECT(entry), "picked-path", raw, g_free);
}

static void set_location(struct picker *p, const char *path)
{
    if (p->files)
        cc_set_picked_path(p->path, path);
    else
        gtk_editable_set_text(GTK_EDITABLE(p->path), path);
}

static void change_folder(GtkWidget *button, gpointer data)
{
    (void)button;
    struct picker *p = data;
    g_autofree char *parent = g_path_get_dirname(cc_picked_path(p->path));
    set_location(p, parent);
    inspect(p, FALSE);
}

static gboolean representable(const char *name)
{
    return g_utf8_validate(name, -1, NULL) && !strpbrk(name, "\r\n");
}

static void make_row(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    (void)data;
    GtkWidget *line = row(NULL, 8);
    put(line, cc_icon("folder-symbolic"), NULL);
    put(line, cc_icon("text-x-generic-symbolic"), NULL);
    stretch(caption(line, NULL, "%s", ""));
    gtk_list_item_set_child(item, line);
}

static void bind_row(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    struct picker *p = data;
    GFileInfo *info = gtk_list_item_get_item(item);
    const char *name = g_file_info_get_name(info);
    gboolean folder = g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY;
    GtkWidget *line = gtk_list_item_get_child(item);
    GtkWidget *icon = gtk_widget_get_first_child(line);
    gtk_widget_set_visible(icon, folder);
    gtk_widget_set_visible(gtk_widget_get_next_sibling(icon), !folder);
    g_autofree char *display = cc_display_path(name);
    gtk_label_set_text(GTK_LABEL(gtk_widget_get_last_child(line)), display);
    gboolean valid = p->files || representable(name);
    gtk_list_item_set_selectable(item, valid);
    gtk_list_item_set_activatable(item, valid);
    gtk_widget_set_sensitive(line, valid);
    g_autofree char *full = g_build_filename(gtk_editable_get_text(GTK_EDITABLE(p->path)),
                                              display, NULL);
    gtk_widget_set_tooltip_text(line, valid ? full : "Use the CLI to select this byte-exact path.");
}

/* Single click selects, double click or Enter descends. Confirming with no
 * selection uses the typed location, including an empty directory. */
static void choose_item(struct picker *p, guint position, gboolean confirm)
{
    GtkSelectionModel *rows = gtk_list_view_get_model(GTK_LIST_VIEW(p->list));
    if (position != GTK_INVALID_LIST_POSITION && rows) {
        g_autoptr(GFileInfo) info = g_list_model_get_item(G_LIST_MODEL(rows), position);
        if (!info || (!p->files && !representable(g_file_info_get_name(info))))
            return;
        g_autofree char *path = g_build_filename(cc_picked_path(p->path),
                                                 g_file_info_get_name(info), NULL);
        confirm |= g_file_info_get_file_type(info) == G_FILE_TYPE_REGULAR;
        set_location(p, path);
    }
    inspect(p, confirm);
}

static void activate_item(GtkListView *list, guint index, gpointer data)
{
    (void)list;
    choose_item(data, index, FALSE);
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
            if (request_data->files)
                cc_set_picked_path(GTK_WIDGET(destination), request_data->path);
            else {
                gtk_editable_set_text(GTK_EDITABLE(destination), request_data->path);
                gtk_widget_set_tooltip_text(GTK_WIDGET(destination), request_data->path);
            }
            gtk_widget_grab_focus(GTK_WIDGET(destination));
        }
        gtk_window_destroy(GTK_WINDOW(p->window));
        return;
    }
    PickerModel *model = g_object_new(picker_model_get_type(), NULL);
    model->names = g_steal_pointer(&dirs);
    guint count = model->names->len;
    g_autoptr(GtkSingleSelection) selection = gtk_single_selection_new(NULL);
    gtk_single_selection_set_autoselect(selection, FALSE);
    gtk_single_selection_set_can_unselect(selection, TRUE);
    gtk_single_selection_set_model(selection, G_LIST_MODEL(model));
    g_object_unref(model);
    gtk_list_view_set_model(GTK_LIST_VIEW(p->list), GTK_SELECTION_MODEL(selection));
    g_autofree char *status = g_strdup_printf(
        "%u %s    /    Hidden names included. Double-click a folder to open it.",
        count, p->files ? "entries" : "folders");
    gtk_label_set_text(GTK_LABEL(p->status), status);
    gtk_widget_set_tooltip_text(p->status, gtk_editable_get_text(GTK_EDITABLE(p->path)));
}

static void clear_listing(struct picker *p)
{
    stop(p);
    gtk_list_view_set_model(GTK_LIST_VIEW(p->list), NULL);
}

static void inspect(struct picker *p, gboolean accept)
{
    clear_listing(p);
    gtk_widget_set_tooltip_text(p->status, NULL);
    const char *path = cc_picked_path(p->path);
    if (!g_path_is_absolute(path) || (!p->files && strpbrk(path, "\r\n"))) {
        gtk_label_set_text(GTK_LABEL(p->status), "Enter an absolute path to a mounted folder.");
        gtk_widget_grab_focus(p->path);
        return;
    }
    gtk_label_set_text(GTK_LABEL(p->status), "Reading folder…");
    p->reading = g_cancellable_new();
    struct listing *request_data = g_new0(struct listing, 1);
    request_data->accept = accept;
    request_data->files = p->files;
    request_data->path = g_strdup(path);
    g_weak_ref_init(&request_data->window, G_OBJECT(p->window));
    g_autoptr(GTask) task = g_task_new(NULL, p->reading, loaded, NULL);
    g_task_set_task_data(task, request_data, release_listing);
    cc_background(task, read_folder);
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
    struct picker *p = data;
    GtkSelectionModel *rows = gtk_list_view_get_model(GTK_LIST_VIEW(p->list));
    choose_item(p, rows ? gtk_single_selection_get_selected(GTK_SINGLE_SELECTION(rows)) :
                          GTK_INVALID_LIST_POSITION, TRUE);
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
    cc_show_path_picker(entry, system_picker, NULL);
}

void cc_show_path_picker(GtkWidget *entry, GCallback system_picker, const char *initial_folder)
{
    if (!entry || !gtk_widget_get_root(entry))
        return;
    struct picker *p = g_new0(struct picker, 1);
    p->files = initial_folder != NULL;
    p->window = gtk_window_new();
    g_weak_ref_init(&p->destination, G_OBJECT(entry));
    g_object_set_data_full(G_OBJECT(p->window), "picker", p, dispose_picker);
    gtk_window_set_title(GTK_WINDOW(p->window), p->files ? "Choose a file or folder" :
                                                         "Choose a mounted folder");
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
    caption(box, "strong", "%s    /    No files will be written",
            p->files ? "Choose a file or folder" : "Choose a folder");
    GtkWidget *bar = row(box, 6);
    action(bar, "Up", "border", G_CALLBACK(change_folder), p);
    const char *current_path = initial_folder ? initial_folder :
                                              gtk_editable_get_text(GTK_EDITABLE(entry));
    p->path = input(bar, "Absolute folder path", *current_path ? current_path : g_get_home_dir());
    if (p->files)
        g_object_set_data(G_OBJECT(p->path), "exclusion-picker", GINT_TO_POINTER(1));
    action(bar, "Go", "border", G_CALLBACK(enter), p);
    GtkWidget *system = action(bar, "System picker…", "border", system_picker, p->path);
    g_object_set_data(G_OBJECT(system), "mode", GINT_TO_POINTER(GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER));
    p->status = caption(box, "sub", "Reading folder…");
    gtk_label_set_wrap(GTK_LABEL(p->status), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(p->status), 64);
    gtk_label_set_ellipsize(GTK_LABEL(p->status), PANGO_ELLIPSIZE_NONE);
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(make_row), p);
    g_signal_connect(factory, "bind", G_CALLBACK(bind_row), p);
    p->list = gtk_list_view_new(NULL, factory);
    gtk_widget_add_css_class(p->list, "path-list");
    cc_control_name(p->list, p->files ? "Files and folders" : "Folders");
    g_signal_connect(p->list, "activate", G_CALLBACK(activate_item), p);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(cc_file_scroll(scroll(box, p->list))),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    g_object_set_data(G_OBJECT(p->window), "folder-list", p->list);
    g_signal_connect(p->path, "activate", G_CALLBACK(enter), p);
    g_signal_connect(p->path, "changed", G_CALLBACK(path_changed), p);
    GtkWidget *footer = row(box, 8);
    action(footer, "Cancel", "border", G_CALLBACK(cancel_folder), p);
    action(footer, "Use selection    Ctrl+Enter", "primary", G_CALLBACK(accept_folder), p);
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
