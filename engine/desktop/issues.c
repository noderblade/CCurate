#include "issues.h"
#include "ui.h"

/* A preview or replacement menu can outlive a project refresh. Only the
 * revision that produced these controls may request or confirm an edit. */
gboolean cc_issue_current(struct page *p, GtkWidget *control)
{
    for (GtkWidget *w = control; w && w != p->box; w = gtk_widget_get_parent(w)) {
        const char *revision = g_object_get_data(G_OBJECT(w), "checked-revision");
        if (revision && strcmp(revision, p->desk->snapshot)) {
            message(p->desk, "The plan changed. Run the check again before editing.");
            return FALSE;
        }
    }
    return TRUE;
}

#ifdef G_OS_UNIX
#include "ccurate/project.h"
#include "path_check.h"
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

static void read_issues(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    (void)cancel;
    struct issue_panel *a = data;
    if (a->export_path) {
        /* Only the first four fields are public. Keep source and proposal context private. */
        if (cc_export_tsv(a->stream, a->roots, a->export_path, NULL, 4))
            g_task_return_boolean(task, TRUE);
        else
            g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
                                    "Choose a new file outside source and archive folders.");
        return;
    }
    g_autoptr(GPtrArray) rows = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    gboolean ok = !fseeko(a->stream, g_array_index(a->pages, off_t, a->page), SEEK_SET);
    g_autofree char *line = NULL;
    size_t cap = 0;
    while (ok) {
        off_t at = ftello(a->stream);
        if (getline(&line, &cap, a->stream) < 0) {
            ok = feof(a->stream) && !ferror(a->stream);
            break;
        }
        /* A trailing tab is a real empty proposal field. */
        line[strcspn(line, "\n")] = 0;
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
        g_free(item[0]);
        item[0] = g_steal_pointer(&text);
        g_ptr_array_add(rows, g_steal_pointer(&item));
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
    /* Resolve the owning page only after the asynchronous read. A closed
     * tab has no ancestor page, even if the task still holds the panel. */
    struct page *p = NULL;
    for (GtkWidget *w = GTK_WIDGET(panel); w && !p; w = gtk_widget_get_parent(w))
        p = g_object_get_data(G_OBJECT(w), "page");
    for (guint i = 0; i < rows->len; ++i) {
        char **item = rows->pdata[i];
        GtkWidget *item_label = caption(a->rows, "mono", "%s", item[0]);
        gtk_label_set_selectable(GTK_LABEL(item_label), TRUE);
        gtk_widget_set_tooltip_text(item_label, item[0]);
        if (p && g_strv_length(item) == 8) {
            if (!cc_issue_current(p, a->rows)) {
                caption(a->rows, "gold", "The plan changed. Run the check again.");
                break;
            }
            cc_issue_actions(p, a->rows, item);
        }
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
    g_object_set_data_full(G_OBJECT(panel), "checked-revision",
                           g_object_steal_data(G_OBJECT(p->box), "issue-revision"), g_free);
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
