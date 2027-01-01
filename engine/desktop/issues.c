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
#include "row_window.h"
#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <unistd.h>

/* Scroll and export share the private result stream from one completed
 * check. GTK owns the panel and a task holds it throughout each read. */
enum { page_size = 50 };
struct issue_panel {
    GtkWidget *filter, *destination, *status, *rows, *controls, *save;
    char **roots;
    FILE *stream;
    GtkWidget *list;
    GArray *offsets;
    GtkSizeGroup *heights;
    guint64 first, total;
    char *query, *export_path;
    gboolean busy, deferred;
};

static void release(gpointer data)
{
    struct issue_panel *a = data;
    fclose(a->stream);
    g_array_unref(a->offsets);
    g_clear_object(&a->heights);
    g_strfreev(a->roots);
    g_free(a->query);
    g_free(a->export_path);
    g_free(a);
}

struct issue_view {
    struct cc_issue_row row;
    char *text;
};

static void free_view(gpointer data)
{
    struct issue_view *v = data;
    cc_issue_clear(&v->row);
    g_free(v->text);
    g_free(v);
}

static void read_issues(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    (void)cancel;
    struct issue_panel *a = data;
    if (a->export_path) {
        /* Only the public diagnostic fields leave the workspace. */
        if (cc_export_tsv(a->stream, a->roots, a->export_path, NULL, TRUE))
            g_task_return_boolean(task, TRUE);
        else
            g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
                                    "Choose a new file outside source and archive folders.");
        return;
    }
    g_autoptr(GPtrArray) rows = g_ptr_array_new_with_free_func(free_view);
    /* Keep one byte offset per batch of matches. A scrollbar jump needs
     * only the selected batch and never replays earlier filter results. */
    gboolean indexing = !a->list;
    off_t start = indexing ? 0 : g_array_index(a->offsets, off_t, a->first / page_size);
    gboolean ok = !fseeko(a->stream, start, SEEK_SET);
    while (ok && (indexing || rows->len < page_size)) {
        off_t at = ftello(a->stream);
        struct cc_issue_row item;
        enum cc_issue_result result = cc_issue_read(a->stream, &item);
        if (result != CC_ISSUE_ROW || at < 0) {
            ok = result == CC_ISSUE_END && at >= 0;
            cc_issue_clear(&item);
            break;
        }
        if (indexing && !*a->query && rows->len == page_size) {
            if (!(a->total++ % page_size)) {
                g_array_append_val(a->offsets, at);
            }
            cc_issue_clear(&item);
            continue;
        }
        g_autofree char *path = cc_display_path(item.path);
        g_autofree char *why = cc_display_path(item.reason);
        g_autofree char *text = g_strdup_printf("%s    /    %s", path, why);
        if (*a->query) {
            g_autofree char *lower = g_utf8_casefold(text, -1);
            if (!strstr(lower, a->query)) {
                cc_issue_clear(&item);
                continue;
            }
        }
        if (indexing && !(a->total++ % page_size)) {
            g_array_append_val(a->offsets, at);
        }
        if (rows->len == page_size) {
            cc_issue_clear(&item);
            continue;
        }
        struct issue_view *view = g_new(struct issue_view, 1);
        *view = (struct issue_view){item, g_steal_pointer(&text)};
        g_ptr_array_add(rows, view);
    }
    if (ok)
        g_task_return_pointer(task, g_steal_pointer(&rows), (GDestroyNotify)g_ptr_array_unref);
    else
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "Could not read the issue list.");
}

static void load(GtkWidget *button, gpointer data);

static void read_more(struct page *p, GtkWidget *list, guint64 first)
{
    (void)p;
    GtkWidget *panel = g_object_get_data(G_OBJECT(list), "issue-panel");
    struct issue_panel *a = g_object_get_data(G_OBJECT(panel), "list");
    a->first = first;
    if (a->busy) {
        a->deferred = TRUE;
    } else {
        load(NULL, panel);
    }
}

static void finished(GObject *panel, GAsyncResult *result, gpointer data)
{
    struct issue_panel *a = data;
    if (!gtk_widget_get_parent(GTK_WIDGET(panel)))
        return;
    a->busy = FALSE;
    gtk_widget_set_sensitive(a->save, TRUE);
    g_autoptr(GError) error = NULL;
    if (a->export_path) {
        gboolean ok = g_task_propagate_boolean(G_TASK(result), &error);
        gtk_label_set_text(GTK_LABEL(a->status), ok ? "All issues exported." : error->message);
        g_clear_pointer(&a->export_path, g_free);
        if (a->deferred) {
            a->deferred = FALSE;
            load(NULL, panel);
        }
        return;
    }
    g_autoptr(GPtrArray) rows = g_task_propagate_pointer(G_TASK(result), &error);
    if (!rows) {
        if (a->list) {
            cc_rows_problem(a->list, error->message);
        }
        gtk_label_set_text(GTK_LABEL(a->status), error->message);
        return;
    }
    /* A task holds its panel, but never a raw page pointer. */
    struct page *p = NULL;
    for (GtkWidget *w = GTK_WIDGET(panel); w && !p; w = gtk_widget_get_parent(w)) {
        p = g_object_get_data(G_OBJECT(w), "page");
    }
    if (!p || !gtk_widget_get_ancestor(a->rows, GTK_TYPE_SCROLLED_WINDOW)) {
        return;
    }
    if (!cc_issue_current(p, a->rows)) {
        gtk_label_set_text(GTK_LABEL(a->status), "The plan changed. Run the check again.");
        return;
    }
    g_autofree char *count = g_strdup_printf("%" G_GUINT64_FORMAT " issue%s loaded", a->total,
                                            a->total == 1 ? "" : "s");
    gtk_label_set_text(GTK_LABEL(a->status), a->total ? count : "No matching issues.");
    GtkWidget *batch = column(NULL, 4);
    for (guint i = 0; i < rows->len; ++i) {
        struct issue_view *view = rows->pdata[i];
        GtkWidget *box = column(batch, 2);
        gtk_size_group_add_widget(a->heights, box);
        GtkWidget *item_label = caption(box, "mono", "%s", view->text);
        gtk_label_set_selectable(GTK_LABEL(item_label), TRUE);
        gtk_widget_set_tooltip_text(item_label, view->text);
        if (view->row.action != CC_ISSUE_INSPECT) {
            cc_issue_actions(p, box, &view->row);
        }
    }
    if (a->list) {
        cc_rows_update(a->list, batch, a->first, rows->len);
    } else {
        a->list = batch;
        g_object_set_data(G_OBJECT(batch), "issue-panel", panel);
        cc_rows_aux(p, a->rows, batch, a->total, 0, rows->len, read_more);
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
    } else if (button || !a->query) {
        clear_box(a->rows);
        g_clear_object(&a->heights);
        a->heights = gtk_size_group_new(GTK_SIZE_GROUP_VERTICAL);
        g_free(a->query);
        a->query = g_utf8_casefold(gtk_editable_get_text(GTK_EDITABLE(a->filter)), -1);
        a->list = NULL;
        a->total = a->first = 0;
        g_array_set_size(a->offsets, 0);
    }
    a->busy = TRUE;
    if (!a->list || a->export_path) {
        gtk_label_set_text(GTK_LABEL(a->status), a->export_path ? "Exporting…" : "Reading…");
    }
    /* Keep focus in the editor during a range read or export. Disabling
     * the whole toolbar lets GTK move focus into a row being recycled. */
    gtk_widget_set_sensitive(a->save, FALSE);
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
    a->offsets = g_array_new(FALSE, FALSE, sizeof(off_t));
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
