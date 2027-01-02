#include "links.h"
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* The local index contains project paths only. Neither project contents
 * nor plan counts are cached here. A missing hint cannot establish that
 * a catalog is private. All directory and project I/O stays off GTK. */
static char *links_dir(const char *id, const char *path)
{
    g_autofree char *digest = g_compute_checksum_for_string(G_CHECKSUM_SHA256, path, -1);
    g_autofree char *key = g_strconcat(id, "-", digest, NULL);
    return g_build_filename(g_get_user_state_dir(), "ccurate", "catalog-links", key, NULL);
}

static gboolean safe_dir(const char *name)
{
    struct stat st;
    return !g_lstat(name, &st) && S_ISDIR(st.st_mode) && st.st_uid == geteuid() &&
           !(st.st_mode & 0077);
}

static void remember(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    (void)cancel;
    char **paths = data;
    g_autofree char *key = g_compute_checksum_for_string(G_CHECKSUM_SHA256, paths[0], -1);
    for (guint i = 1; paths[i]; ++i) {
        if (g_mkdir_with_parents(paths[i], 0700) || !safe_dir(paths[i]))
            continue;
        g_autofree char *file = g_build_filename(paths[i], key, NULL);
        g_file_set_contents_full(file, paths[0], -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
    }
    g_task_return_boolean(task, TRUE);
}

static char *candidate(const char *directory, const char *name)
{
    if (strlen(name) != 64)
        return NULL;
    g_autofree char *file = g_build_filename(directory, name, NULL);
    int fd = g_open(file, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW, 0);
    if (fd < 0)
        return NULL;
    struct stat st;
    char path[8192];
    gboolean ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                  !(st.st_mode & 0077) && st.st_nlink == 1 && st.st_size > 0 &&
                  st.st_size < (off_t)sizeof(path) && read(fd, path, st.st_size) == st.st_size;
    close(fd);
    if (!ok || *path != '/' || memchr(path, 0, st.st_size))
        return NULL;
    path[st.st_size] = 0;
    g_autofree char *key = g_compute_checksum_for_string(G_CHECKSUM_SHA256, path, -1);
    return !strcmp(key, name) ? g_strdup(path) : NULL;
}

static GPtrArray *candidates(const char *project, const char *id, const char *catalog_file,
                             atomic_int *cancel)
{
    g_autofree char *dir = links_dir(id, catalog_file);
    g_autoptr(GDir) listing = safe_dir(dir) ? g_dir_open(dir, 0, NULL) : NULL;
    GPtrArray *hints = g_ptr_array_new_with_free_func(g_free);
    const char *name;
    while (listing && (!cancel || !atomic_load(cancel)) && (name = g_dir_read_name(listing))) {
        g_autofree char *file = candidate(dir, name);
        if (file && strcmp(project, file))
            g_ptr_array_add(hints, g_steal_pointer(&file));
    }
    return hints;
}

/* Attach hints on the worker. Checking this project and all linked projects
 * now belongs to one cancellable read with one owner on the Scan form. */
char **cc_exclusion_arguments(char **args, const char *catalog_file, atomic_int *cancel)
{
    g_autoptr(GPtrArray) hints = candidates(args[2], args[3], catalog_file, cancel);
    if (!hints->len)
        return NULL;
    GPtrArray *all = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; args[i]; ++i)
        g_ptr_array_add(all, g_strdup(args[i]));
    g_ptr_array_add(all, g_strdup("--projects"));
    g_ptr_array_extend_and_steal(all, g_steal_pointer(&hints));
    g_ptr_array_add(all, NULL);
    return (char **)g_ptr_array_free(all, FALSE);
}

struct link_review {
    GWeakRef box, confirm;
    char *project, *id, *file;
};

static void release(gpointer data)
{
    struct link_review *review = data;
    g_weak_ref_clear(&review->box);
    g_weak_ref_clear(&review->confirm);
    g_free(review->project);
    g_free(review->id);
    g_free(review->file);
    g_free(review);
}

#endif

static char *project_line(const char *file, const struct cc_link_effect *effect)
{
    g_autofree char *path = cc_display_path(file);
    if (!effect->project)
        return g_strdup_printf("Unavailable    /    %s    /    Impact unknown", path);
    g_autofree char *project = cc_display_path(effect->project);
    return g_strdup_printf("%s    /    %" G_GUINT64_FORMAT " affected placement%s    /    %s",
                           project, (guint64)effect->placements,
                           effect->placements == 1 ? "" : "s", path);
}

static void show_links(GtkWidget *box, GPtrArray *links)
{
    clear_box(box);
    caption(box, "sub", "%s", links->len ? "Other projects known to this desktop"
                                         : "No other local links found. Other projects may share this catalog.");
    for (guint i = 0; i < links->len; ++i) {
        const char *text = g_ptr_array_index(links, i);
        GtkWidget *line = caption(box, "gold", "%s", text);
        gtk_label_set_selectable(GTK_LABEL(line), TRUE);
        gtk_widget_set_tooltip_text(line, text);
    }
}

void cc_exclusion_links(GtkWidget *box, const struct cc_exclusion_review *reply)
{
    g_autoptr(GPtrArray) links = g_ptr_array_new_with_free_func(g_free);
    for (size_t i = 0; i < reply->n_projects; ++i) {
        const struct cc_exclusion_project *item = reply->projects + i;
        if (item->state != CC_UNLINKED)
            g_ptr_array_add(links, project_line(item->file, &item->effect));
    }
    show_links(column(box, 4), links);
}

#ifdef G_OS_UNIX
static void inspect(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    (void)cancel;
    struct link_review *review = data;
    g_autoptr(GPtrArray) hints = candidates(review->project, review->id, review->file, NULL);
    GPtrArray *links = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < hints->len; ++i) {
        const char *file = g_ptr_array_index(hints, i);
        struct cc_link_effect effect = {0};
        struct cc_error err = {0};
        if (cc_link_effect(file, review->id, review->file, NULL, &effect, &err) <= 0)
            g_ptr_array_add(links, project_line(file, &effect));
        free(effect.project);
    }
    g_task_return_pointer(task, links, (GDestroyNotify)g_ptr_array_unref);
}

static void display(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    (void)data;
    GTask *task = G_TASK(result);
    struct link_review *review = g_task_get_task_data(task);
    g_autoptr(GObject) object = g_weak_ref_get(&review->box);
    g_autoptr(GPtrArray) links = g_task_propagate_pointer(task, NULL);
    if (!object || !gtk_widget_get_root(GTK_WIDGET(object)))
        return;
    GtkWidget *box = GTK_WIDGET(object);
    show_links(box, links);
    g_autoptr(GObject) button = g_weak_ref_get(&review->confirm);
    if (button)
        gtk_widget_set_sensitive(GTK_WIDGET(button), TRUE);
}
#endif

void cc_remember_catalog_links(struct desk *d)
{
#ifdef G_OS_UNIX
    if (!d->project || !g_path_is_absolute(d->project) || !d->sources || !d->window)
        return;
    g_autoptr(GPtrArray) paths = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(paths, g_strdup(d->project));
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        if (g_uuid_string_is_valid(s[uuid]) && *s[catalog])
            g_ptr_array_add(paths, links_dir(s[uuid], s[catalog]));
    }
    g_ptr_array_add(paths, NULL);
    char **old = g_object_get_data(G_OBJECT(d->window), "saved-links");
    if (old && g_strv_equal((const char *const *)old, (const char *const *)paths->pdata))
        return;
    g_object_set_data_full(G_OBJECT(d->window), "saved-links", g_strdupv((char **)paths->pdata),
                           (GDestroyNotify)g_strfreev);
    g_autoptr(GTask) task = g_task_new(NULL, NULL, NULL, NULL);
    g_task_set_task_data(task, g_ptr_array_free(g_steal_pointer(&paths), FALSE),
                         (GDestroyNotify)g_strfreev);
    cc_background(task, remember);
#else
    (void)d;
#endif
}

void cc_link_review(struct page *p, GtkWidget *box, GtkWidget *confirm)
{
#ifdef G_OS_UNIX
    char **s = lookup(p->desk, p->id);
    if (!s)
        return;
    GtkWidget *list = column(box, 4);
    caption(list, "sub", "Checking other known project files…");
    struct link_review *review = g_new0(struct link_review, 1);
    g_weak_ref_init(&review->box, list);
    g_weak_ref_init(&review->confirm, confirm);
    review->id = g_strdup(p->id);
    review->file = g_strdup(s[catalog]);
    review->project = g_strdup(p->desk->project);
    g_autoptr(GTask) task = g_task_new(NULL, NULL, display, NULL);
    g_task_set_task_data(task, review, release);
    cc_background(task, inspect);
#else
    (void)p;
    (void)box;
    (void)confirm;
#endif
}
