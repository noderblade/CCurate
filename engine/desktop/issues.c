#include "issues.h"

#ifdef G_OS_UNIX
#include "ccurate/project.h"
#include "path_check.h"
#include "ui.h"
#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <unistd.h>

/* One private stream per completed check, not a fresh inspection on every
 * page. GTK owns the panel, and a task holds it for the duration of a read. */
enum { page_size = 50 };
struct issue_panel {
    GtkWidget *filter, *destination, *status, *rows, *controls, *previous, *next, *save;
    char **roots;
    FILE *stream;
    GArray *pages;
    char *query, *export_path;
    guint page;
    gboolean busy;
};

static void release(gpointer data)
{
    struct issue_panel *a = data;
    fclose(a->stream);
    g_strfreev(a->roots);
    g_array_unref(a->pages);
    g_free(a->query);
    g_free(a->export_path);
    g_free(a);
}

static gboolean export_issues(struct issue_panel *a)
{
    g_autofree char *path = cc_canonical(a->export_path);
    if (!path || !cc_separate_destination(a->roots, path, FALSE))
        return FALSE;
    g_autofree char *dir = g_path_get_dirname(path);
    g_autofree char *tmp = g_build_filename(dir, ".ccurate-issues-XXXXXX", NULL);
    int fd = g_mkstemp_full(tmp, O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0)
        return FALSE;
    FILE *out = fdopen(fd, "wb");
    gboolean ok = out && !fseeko(a->stream, 0, SEEK_SET);
    char bytes[65536];
    while (ok) {
        size_t n = fread(bytes, 1, sizeof(bytes), a->stream);
        if (!n)
            break;
        ok = fwrite(bytes, 1, n, out) == n;
    }
    ok = ok && !ferror(a->stream) && !fflush(out) && !fsync(fd);
    if (out ? fclose(out) : close(fd))
        ok = FALSE;
    ok = ok && !link(tmp, path);
    unlink(tmp);
    return ok;
}

static void read_issues(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    (void)cancel;
    struct issue_panel *a = data;
    if (a->export_path) {
        if (export_issues(a))
            g_task_return_boolean(task, TRUE);
        else
            g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
                                    "Choose a new file outside source and archive folders.");
        return;
    }
    g_autoptr(GPtrArray) rows = g_ptr_array_new_with_free_func(g_free);
    gboolean ok = !fseeko(a->stream, g_array_index(a->pages, off_t, a->page), SEEK_SET);
    g_autofree char *line = NULL;
    size_t cap = 0;
    while (ok) {
        off_t at = ftello(a->stream);
        if (getline(&line, &cap, a->stream) < 0) {
            ok = feof(a->stream) && !ferror(a->stream);
            break;
        }
        g_strchomp(line);
        g_auto(GStrv) item = fields(line, 4);
        if (!item || at < 0) {
            ok = FALSE;
            break;
        }
        g_autofree char *path = cc_display_path(item[2]);
        g_autofree char *why = cc_display_path(item[3]);
        g_autofree char *text = g_strdup_printf("%s    /    %s", path, why);
        if (*a->query) {
            g_autofree char *lower = g_utf8_casefold(text, -1);
            if (!strstr(lower, a->query))
                continue;
        }
        if (rows->len == page_size) {
            if (a->page + 1 == a->pages->len)
                g_array_append_val(a->pages, at);
            break;
        }
        g_ptr_array_add(rows, g_steal_pointer(&text));
    }
    if (ok)
        g_task_return_pointer(task, g_steal_pointer(&rows), (GDestroyNotify)g_ptr_array_unref);
    else
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "Could not read the issue list.");
}

static void finished(GObject *panel, GAsyncResult *result, gpointer data)
{
    struct issue_panel *a = data;
    if (!gtk_widget_get_parent(GTK_WIDGET(panel)))
        return;
    a->busy = FALSE;
    gtk_widget_set_sensitive(a->controls, TRUE);
    g_autoptr(GError) error = NULL;
    if (a->export_path) {
        gboolean ok = g_task_propagate_boolean(G_TASK(result), &error);
        gtk_label_set_text(GTK_LABEL(a->status), ok ? "All issues exported." : error->message);
        g_clear_pointer(&a->export_path, g_free);
        return;
    }
    g_autoptr(GPtrArray) rows = g_task_propagate_pointer(G_TASK(result), &error);
    clear_box(a->rows);
    if (!rows) {
        gtk_label_set_text(GTK_LABEL(a->status), error->message);
        return;
    }
    gtk_widget_set_sensitive(a->previous, a->page > 0);
    gtk_widget_set_sensitive(a->next, a->page + 1 < a->pages->len);
    g_autofree char *count = g_strdup_printf("Page %u    /    %u issues", a->page + 1, rows->len);
    gtk_label_set_text(GTK_LABEL(a->status), rows->len ? count : "No matching issues.");
    for (guint i = 0; i < rows->len; ++i) {
        GtkWidget *item_label = caption(a->rows, "mono", "%s", (char *)rows->pdata[i]);
        gtk_label_set_selectable(GTK_LABEL(item_label), TRUE);
        gtk_widget_set_tooltip_text(item_label, rows->pdata[i]);
    }
}

static void load(GtkWidget *button, gpointer data)
{
    GtkWidget *panel = data;
    struct issue_panel *a = g_object_get_data(G_OBJECT(panel), "list");
    if (a->busy)
        return;
    if (button == a->save) {
        const char *path = gtk_editable_get_text(GTK_EDITABLE(a->destination));
        if (!g_path_is_absolute(path)) {
            gtk_label_set_text(GTK_LABEL(a->status), "Enter an absolute path for a new file.");
            return;
        }
        a->export_path = g_strdup(path);
    } else if (button == a->previous && a->page)
        --a->page;
    else if (button == a->next && a->page + 1 < a->pages->len)
        ++a->page;
    else {
        g_free(a->query);
        a->query = g_utf8_casefold(gtk_editable_get_text(GTK_EDITABLE(a->filter)), -1);
        a->page = 0;
        g_array_set_size(a->pages, 1);
    }
    a->busy = TRUE;
    gtk_label_set_text(GTK_LABEL(a->status), a->export_path ? "Exporting…" : "Reading…");
    gtk_widget_set_sensitive(a->controls, FALSE);
    g_autoptr(GTask) task = g_task_new(panel, NULL, finished, a);
    g_task_set_task_data(task, a, NULL);
    cc_background(task, read_issues);
}

void cc_issue_list(struct page *p, GtkWidget *parent)
{
    FILE *stream = g_object_steal_data(G_OBJECT(p->box), "issues");
    if (!stream)
        return;
    if (ftello(stream) <= 0) {
        fclose(stream);
        return;
    }
    GtkWidget *panel = column(parent, 5);
    struct issue_panel *a = g_new0(struct issue_panel, 1);
    a->stream = stream;
    a->pages = g_array_new(FALSE, TRUE, sizeof(off_t));
    a->roots = cc_source_paths(p->desk);
    const char *roots[] = {p->desk->target, g_object_get_data(G_OBJECT(p->box), "migration-root"),
                           GTK_IS_EDITABLE(p->entry) ? gtk_editable_get_text(GTK_EDITABLE(p->entry))
                                                     : NULL};
    for (guint i = 0; i < G_N_ELEMENTS(roots); ++i) {
        if (!roots[i] || !g_path_is_absolute(roots[i]))
            continue;
        guint n = g_strv_length(a->roots);
        a->roots = g_renew(char *, a->roots, n + 2);
        a->roots[n] = g_strdup(roots[i]);
        a->roots[n + 1] = NULL;
    }
    g_object_set_data_full(G_OBJECT(panel), "list", a, release);
    caption(panel, "strong", "Issues from this check");
    a->controls = column(panel, 4);
    GtkWidget *nav = row(a->controls, 6);
    a->filter = input(nav, "Filter paths or reasons", NULL);
    g_signal_connect(a->filter, "activate", G_CALLBACK(load), panel);
    action(nav, "Filter", "border", G_CALLBACK(load), panel);
    a->previous = action(nav, "Previous", "border", G_CALLBACK(load), panel);
    a->next = action(nav, "Next", "border", G_CALLBACK(load), panel);
    GtkWidget *save = row(a->controls, 6);
    a->destination = input(save, "New issue list path", NULL);
    choose(save, a->destination, GTK_FILE_CHOOSER_ACTION_SAVE);
    a->save = action(save, "Export all issues (TSV)", "border", G_CALLBACK(load), panel);
    a->status = caption(panel, "sub", "Reading…");
    a->rows = column(panel, 2);
    load(NULL, panel);
}

#else
/* The Windows reader owns a separate review interface. Its command
 * process never supplies a POSIX issue stream to this desktop. */
void cc_issue_list(struct page *p, GtkWidget *parent)
{
    (void)p;
    (void)parent;
}
#endif
