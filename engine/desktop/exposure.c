#include "ui.h"

#ifdef G_OS_UNIX
#include "path_check.h"

/* One worker verifies the target. Subsequent pages are strictly local and
 * the anonymous result stream closes with its owning report. */
struct loss_report {
    struct page *page;
    FILE *stream;
    GtkWidget *box, *panel, *status, *destination;
    char *header, *path;
    GStrv roots;
    GArray *pages;
    char *snapshot;
    guint64 count;
};

static void free_report(gpointer data)
{
    struct loss_report *r = data;
    fclose(r->stream);
    g_array_unref(r->pages);
    g_strfreev(r->roots);
    g_free(r->header);
    g_free(r->path);
    g_free(r->snapshot);
    g_free(r);
}

static void save(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    struct loss_report *r = data;
    (void)source;
    (void)cancel;
    g_task_return_boolean(task, cc_export_tsv(r->stream, r->roots, r->path, r->header, 0));
}

static void saved(GObject *source, GAsyncResult *result, gpointer data)
{
    struct loss_report *r = data;
    (void)source;
    gboolean ok = g_task_propagate_boolean(G_TASK(result), NULL);
    gtk_label_set_text(GTK_LABEL(r->status),
                       ok ? "Full simulation exported."
                          : "Cannot save. Choose a new file outside source and archive trees.");
    g_clear_pointer(&r->path, g_free);
    gtk_widget_set_sensitive(r->panel, TRUE);
}

static void export_loss(GtkWidget *button, gpointer data)
{
    struct loss_report *r = data;
    (void)button;
    if (r->path)
        return;
    if (g_strcmp0(r->snapshot, r->page->desk->snapshot)) {
        gtk_label_set_text(GTK_LABEL(r->status), "The project changed. Run the simulation again.");
        return;
    }
    const char *path = gtk_editable_get_text(GTK_EDITABLE(r->destination));
    if (!g_path_is_absolute(path)) {
        gtk_label_set_text(GTK_LABEL(r->status), "Enter an absolute path for a new file.");
        return;
    }
    r->path = g_strdup(path);
    gtk_widget_set_sensitive(r->panel, FALSE);
    gtk_label_set_text(GTK_LABEL(r->status), "Exporting all affected groups…");
    g_autoptr(GTask) task = g_task_new(r->panel, NULL, saved, r);
    g_task_set_task_data(task, r, NULL);
    cc_background(task, save);
}

static void inspect_group(GtkWidget *button, gpointer data)
{
    struct loss_report *r = data;
    struct page *p = r->page;
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    if (p->desk->loading || !lookup(p->desk, id) || g_strcmp0(r->snapshot, p->desk->snapshot)) {
        message(p->desk, "The project changed. Run the simulation again.");
        return;
    }
    replace(&p->selection, g_object_get_data(G_OBJECT(button), "path"));
    replace(&p->selection_id, id);
    preview_selected(p);
}

static void show_groups(GtkWidget *button, gpointer data)
{
    struct loss_report *r = data;
    guint page = button ? GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "page")) : 0;
    g_autofree char *line = NULL;
    size_t size = 0;
    if (r->path || page >= r->pages->len) {
        return;
    }
    clear_box(r->box);
    if (fseeko(r->stream, g_array_index(r->pages, off_t, page), SEEK_SET)) {
        goto fail;
    }
    GtkWidget *bar = row(r->box, 8);
    stretch(caption(bar, "small",
                    "AFFECTED GROUPS    /    PAGE %u    /    %" G_GUINT64_FORMAT " TOTAL", page + 1,
                    r->count));
    if (page) {
        GtkWidget *back = action(bar, "Previous", "border", G_CALLBACK(show_groups), r);
        g_object_set_data(G_OBJECT(back), "page", GUINT_TO_POINTER(page - 1));
    }
    for (guint i = 0; i < 100 && (guint64)page * 100 + i < r->count; ++i) {
        if (getline(&line, &size, r->stream) < 0) {
            goto fail;
        }
        g_auto(GStrv) entry = fields(g_strchomp(line), 8);
        if (!entry || strcmp(entry[0], "affected")) {
            goto fail;
        }
        char **s = lookup(r->page->desk, entry[4]);
        GtkWidget *item = row(r->box, 8);
        g_autofree char *path = cc_display_path(entry[5]);
        GtkWidget *open = stretch(action(item, path, "link", G_CALLBACK(inspect_group), r));
        g_object_set_data_full(G_OBJECT(open), "uuid", g_strdup(entry[4]), g_free);
        g_object_set_data_full(G_OBJECT(open), "path", g_strdup(entry[5]), g_free);
        g_autofree char *tooltip =
            g_strdup_printf("Inspect all known locations    /    %s", entry[2]);
        gtk_widget_set_tooltip_text(open, tooltip);
        g_autofree char *bytes = size_text(entry[3]);
        caption(item, "mono", "%s", bytes);
        caption(item, "sub", "%s", s ? s[label] : entry[4]);
        const char *risk = !strcmp(entry[1], "lost") ? "No source left" : "Fewer sources";
        const char *plan = !strcmp(entry[6], "planned") ? "In plan" : "Outside plan";
        const char *archive_state = !strcmp(entry[7], "verified")    ? "Archive verified at check"
                                    : !strcmp(entry[7], "uncovered") ? "No verified archive copy"
                                                                     : "Archive unknown";
        caption(r->box, "sub", "%s    /    %s    /    %s", risk, plan, archive_state);
    }
    if (((guint64)page + 1) * 100 < r->count) {
        off_t next = ftello(r->stream);
        if (next < 0) {
            goto fail;
        }
        if (page + 1 == r->pages->len) {
            g_array_append_val(r->pages, next);
        }
        GtkWidget *more = action(bar, "Next", "border", G_CALLBACK(show_groups), r);
        g_object_set_data(G_OBJECT(more), "page", GUINT_TO_POINTER(page + 1));
    }
    return;
fail:
    caption(r->box, "gold", "The local report is incomplete. Repeat the simulation.");
}
#endif

void cc_loss_groups(struct page *p, GtkWidget *box, char **lines)
{
#ifdef G_OS_UNIX
    FILE *stream = g_object_steal_data(G_OBJECT(p->box), "exposure");
    if (!stream) {
        return;
    }
    guint64 count = 0;
    for (char **line = lines; *line; line++) {
        g_auto(GStrv) entry = fields(*line, 3);
        if (entry && (!strcmp(entry[0], "lost") || !strcmp(entry[0], "reduced"))) {
            count += g_ascii_strtoull(entry[1], NULL, 10);
        }
    }
    struct loss_report *r = g_new0(struct loss_report, 1);
    r->page = p;
    r->panel = column(box, 4);
    g_object_set_data_full(G_OBJECT(r->panel), "loss-report", r, free_report);
    GtkWidget *line = row(r->panel, 6);
    r->destination = input(line, "New simulation report path", NULL);
    choose(line, r->destination, GTK_FILE_CHOOSER_ACTION_SAVE);
    GtkWidget *button =
        action(line, "Export simulation (TSV)", "border", G_CALLBACK(export_loss), r);
    g_object_set_data(G_OBJECT(button), "file", r->destination);
    r->status = caption(r->panel, "sub", "All pages. Report includes paths and content digests.");
    r->roots = cc_source_paths(p->desk);
    const char *targets[] = {p->desk->target, g_object_get_data(G_OBJECT(p->box), "loss-root")};
    for (guint i = 0; i < G_N_ELEMENTS(targets); ++i) {
        if (!targets[i] || !g_path_is_absolute(targets[i]))
            continue;
        guint n = g_strv_length(r->roots);
        r->roots = g_renew(char *, r->roots, n + 2);
        r->roots[n] = g_strdup(targets[i]);
        r->roots[n + 1] = NULL;
    }
    const char *name = g_object_get_data(G_OBJECT(p->box), "loss-population");
    g_autofree char *escaped = g_uri_escape_string(name, "/", TRUE);
    g_autoptr(GString) header = g_string_new("population\t");
    g_string_append_printf(header, "%s\n", escaped);
    GStrv ids = g_object_get_data(G_OBJECT(p->box), "loss-scope");
    for (guint i = 0; ids && ids[i]; ++i)
        g_string_append_printf(header, "removed\t%s\n", ids[i]);
    for (char **it = lines; *it; ++it)
        if (**it)
            g_string_append_printf(header, "%s\n", *it);
    r->header = g_string_free(g_steal_pointer(&header), FALSE);
    r->box = column(r->panel, 4);
    r->stream = stream;
    r->snapshot = g_strdup(p->desk->snapshot);
    r->count = count;
    r->pages = g_array_new(FALSE, FALSE, sizeof(off_t));
    off_t first = 0;
    g_array_append_val(r->pages, first);
    if (count)
        show_groups(NULL, r);
#else
    (void)p;
    (void)box;
    (void)lines;
#endif
}
