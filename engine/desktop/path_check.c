#include "path_check.h"
#include "ccurate/project.h"
#include "ui.h"
#include <errno.h>
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#endif

/* A dialog can outlive a tab. Keep only strings on the read side of the
 * request, and only act if the original form is still accepting this check. */
struct input {
    GWeakRef entry;
    char *value;
    enum cc_path_kind kind;
    const char *problem;
};

struct probe {
    struct desk *desk;
    GWeakRef button, status;
    guint generation, count;
    cc_path_action ready;
    gpointer data;
    char **roots;
    struct input fields[];
};

char **cc_source_paths(const struct desk *d)
{
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
    const guint indices[] = {root, original_root, bound_path};
    for (guint i = 0; d->sources && i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        guint count = g_strv_length(s);
        for (guint j = 0; j < G_N_ELEMENTS(indices); ++j) {
            guint k = indices[j];
            if (k < count && *s[k] && g_hash_table_add(seen, s[k]))
                g_ptr_array_add(paths, g_strdup(s[k]));
        }
    }
    g_ptr_array_add(paths, NULL);
    return (char **)g_ptr_array_free(paths, FALSE);
}

/* An archive can also be opened separately from the project. Test the
 * historical roots, active bindings and any aliases that resolve today. */
gboolean cc_separate_destination(char **roots, const char *path, gboolean tree)
{
#ifdef G_OS_UNIX
    if (!path || !g_path_is_absolute(path))
        return FALSE;
    g_autofree char *selected = cc_canonical(path);
    if (!selected)
        return FALSE;
    for (guint i = 0; roots[i]; ++i) {
        g_autofree char *resolved = cc_canonical(roots[i]);
        if (cc_under(roots[i], selected) || cc_under(resolved, selected) ||
            (tree && (cc_under(selected, roots[i]) || cc_under(selected, resolved))))
            return FALSE;
    }
    return TRUE;
#else
    (void)roots;
    (void)path;
    (void)tree;
    return FALSE;
#endif
}

#ifdef G_OS_UNIX
/* Publish only complete, private snapshots. If columns is nonzero strip
 * fields beyond the public schema without decoding any path. */
gboolean cc_export_tsv(FILE *stream, char **roots, const char *destination, const char *header,
                       guint columns)
{
    g_autofree char *path = cc_canonical(destination);
    if (!path || !cc_separate_destination(roots, path, FALSE))
        return FALSE;
    g_autofree char *dir = g_path_get_dirname(path);
    g_autofree char *tmp = g_build_filename(dir, ".ccurate-report-XXXXXX", NULL);
    int fd = g_mkstemp_full(tmp, O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0)
        return FALSE;
    FILE *out = fdopen(fd, "wb");
    gboolean ok = out && !fseeko(stream, 0, SEEK_SET);
    if (ok && header)
        ok = fputs(header, out) >= 0;
    g_autofree char *line = NULL;
    size_t cap = 0;
    while (ok && getline(&line, &cap, stream) >= 0) {
        char *end = columns ? line : NULL;
        for (guint i = 0; i < columns && end; ++i)
            end = strchr(end + 1, '\t');
        if (end) {
            *end++ = '\n';
            *end = 0;
        }
        ok = fputs(line, out) >= 0;
    }
    ok = ok && feof(stream) && !ferror(stream) && !fflush(out) && !fsync(fd);
    if (out ? fclose(out) : close(fd))
        ok = FALSE;
    ok = ok && !link(tmp, path);
    unlink(tmp);
    return ok;
}
#endif

static void free_probe(gpointer data)
{
    struct probe *q = data;
    for (guint i = 0; i < q->count; i++) {
        g_weak_ref_clear(&q->fields[i].entry);
        g_free(q->fields[i].value);
    }
    g_weak_ref_clear(&q->button);
    g_weak_ref_clear(&q->status);
    g_strfreev(q->roots);
    g_free(q);
}

static gboolean valid(const struct input *field, char **roots)
{
    GStatBuf st;
    const char *path = field->value;
    switch (field->kind) {
    case CC_EXISTING_FOLDER:
        return g_file_test(path, G_FILE_TEST_IS_DIR);
    case CC_EXISTING_FILE:
        return g_file_test(path, G_FILE_TEST_IS_REGULAR);
    case CC_NEW_FILE:
    case CC_NEW_CATALOG:
        return g_lstat(path, &st) < 0 && errno == ENOENT &&
               (field->kind == CC_NEW_FILE || cc_separate_destination(roots, path, FALSE));
    case CC_FORM_TEXT:
        return *path != 0;
    }
    return FALSE;
}

static void probe_paths(GTask *task, gpointer unused, gpointer data, GCancellable *cancel)
{
    (void)unused;
    (void)cancel;
    const struct probe *q = data;
    for (guint i = 0; i < q->count; ++i) {
        if (g_task_return_error_if_cancelled(task))
            return;
        if (!valid(q->fields + i, q->roots)) {
            g_task_return_int(task, i);
            return;
        }
    }
    g_task_return_int(task, -1);
}

static void report(struct desk *d, GtkWidget *status, const char *text)
{
    if (status)
        gtk_label_set_text(GTK_LABEL(status), text);
    else if (*text)
        message(d, text);
}

static void checked(GObject *unused, GAsyncResult *result, gpointer data)
{
    (void)unused;
    (void)data;
    GTask *task = G_TASK(result);
    struct probe *q = g_task_get_task_data(task);
    struct desk *d = q->desk;
    d->path_checks--;
    g_autoptr(GtkWidget) button = g_weak_ref_get(&q->button);
    if (!button ||
        g_object_get_data(G_OBJECT(button), "check-paths") != g_task_get_cancellable(task))
        return;
    g_object_set_data(G_OBJECT(button), "check-paths", NULL);
    if (d->stopped || d->closing || d->generation != q->generation || !gtk_widget_get_root(button))
        return;
    g_autoptr(GtkWidget) status = g_weak_ref_get(&q->status);
    g_autoptr(GError) error = NULL;
    gssize bad = g_task_propagate_int(task, &error);
    if (error || !gtk_widget_is_sensitive(button)) {
        if (status && !strcmp(gtk_label_get_text(GTK_LABEL(status)), "Checking paths…"))
            report(d, status, "");
        return;
    }
    for (guint i = 0; i < q->count; i++) {
        struct input *field = q->fields + i;
        g_autoptr(GtkWidget) entry = g_weak_ref_get(&field->entry);
        if (!entry || !gtk_widget_get_root(entry) ||
            strcmp(gtk_editable_get_text(GTK_EDITABLE(entry)), field->value))
            return;
        if (bad == i) {
            report(d, status, field->problem);
            gtk_widget_grab_focus(entry);
            return;
        }
    }
    if (d->busy || d->loading || d->restoring) {
        report(d, status, "Wait for the current operation to finish, then try again.");
        return;
    }
    report(d, status, "");
    q->ready(button, q->data);
}

void cc_check_paths(struct desk *d, GtkWidget *button, GtkWidget *status,
                    const struct cc_path_input *inputs, guint count, cc_path_action action_ready,
                    gpointer data)
{
    GCancellable *previous = g_object_get_data(G_OBJECT(button), "check-paths");
    if (previous && !g_cancellable_is_cancelled(previous))
        return;
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    struct probe *q = g_malloc0(sizeof(*q) + count * sizeof(*q->fields));
    q->desk = d;
    q->generation = d->generation;
    q->ready = action_ready;
    q->data = data;
    g_weak_ref_init(&q->button, button);
    g_weak_ref_init(&q->status, status);
    g_object_set_data_full(G_OBJECT(button), "check-paths", g_object_ref(cancel), g_object_unref);
    g_signal_connect_object(button, "unmap", G_CALLBACK(g_cancellable_cancel), cancel,
                            G_CONNECT_SWAPPED);
    for (guint i = 0; i < count; i++) {
        if (!inputs[i].entry)
            continue;
        GtkWidget *entry = inputs[i].entry;
        struct input *field = q->fields + q->count++;
        field->value = g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry)));
        field->problem = inputs[i].problem;
        field->kind = inputs[i].kind;
        g_weak_ref_init(&field->entry, entry);
        g_signal_connect_object(entry, "changed", G_CALLBACK(g_cancellable_cancel), cancel,
                                G_CONNECT_SWAPPED);
        if (field->kind == CC_NEW_CATALOG)
            q->roots = cc_source_paths(d);
    }
    report(d, status, "Checking paths…");
    d->path_checks++;
    g_autoptr(GTask) task = g_task_new(NULL, cancel, checked, NULL);
    g_task_set_task_data(task, q, free_probe);
    g_task_set_return_on_cancel(task, TRUE);
    cc_background(task, probe_paths);
}
