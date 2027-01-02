#include "ccurate/maintenance_reply.h"
#include "ccurate/queue.h"
#include "ccurate/plan_check.h"
#include "ccurate/statistics_page.h"
#include "ccurate/inspection.h"
#include "ccurate/pending.h"
#include "ccurate/source_order.h"
#include "links.h"
#include "ccurate/project.h"
#include "ccurate/folders.h"
#include "ccurate/originals.h"
#include "ccurate/review_reply.h"
#include "ccurate/coverage.h"
#include "ccurate/decision_reply.h"
#include "ui.h"
#include "row_window.h"
#include "usage.h"
#include "order_watch.h"
#include "attempts.h"
#include "manual_pause.h"
#include "scan_meter.h"
#include "path_check.h"
#include <fcntl.h>
#include <glib/gstdio.h>
#include <string.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#include <glib-unix.h>
#endif

struct operation {
    struct desk *desk;
    struct cc_attempt *attempt;
    struct operation *next;
    struct cc_scan_batch *batch;
    char *tag, *visible;
    response_fn done;
    GWeakRef page, rows;
    guint serial, generation, token;
    enum view origin;
    int result;
    guint64 project_bytes;
    char **args, *text, *error;
    gboolean mutation, hint, advance;
    double advance_scroll;
    GSubprocess *helper;
#ifdef G_OS_UNIX
    struct aggregate_cache *aggregate;
    struct cc_usage_index *usage_index;
    int manual_fd, review_fd;
    struct cc_manual_progress item;
#endif
    atomic_int cancelled;
    gboolean history_unavailable;
    char *report, *report_root;
    char **roots;
    gboolean available_only, local_owner, all_originals, portable_names;
    FILE *inventory, *exposure, *links, *issues;
    GArray *source_rows;
    GBytes *mask;
    char snapshot[65];
    struct cc_review *target;
    struct cc_directory_cache *directory;
    gboolean checked_order, continuation, row_fetch;
    struct cc_plan_check check;
    struct cc_maintenance_reply *maintenance;
    struct cc_decision_reply *decisions;
    struct cc_inspection *inspection;
    struct cc_statistics_page *statistics;
    struct cc_pending_list *pending_list;
    struct cc_queue_reply queue;
    struct cc_order_reply *source_order;
    struct cc_removal_impact removal;
    struct cc_exclusion_review *exclusion;
    char *review_catalog;
    struct cc_listing listing;
    struct cc_folder_page folders;
    struct cc_origin_page origins;
    struct cc_review_reply *review_reply;
    struct cc_folder_check children;
    struct cc_status status_reply;
    struct cc_overview overview;
    struct cc_verification verification;
    struct cc_binding_report binding_reply;
    struct cc_coverage_page *coverage;
    GBytes *evidence;
    GMutex mutex;
    char *progress;
    struct cc_scan_progress pending_scan, scan_sample;
    guint timer, scan_progress_ms;
    char *focus, *focus_source;
};

#ifdef G_OS_UNIX
static struct cc_project_cache project_cache;

/* Only the UI thread takes and releases references. Each queued job holds
 * its project cache until completion. Switching projects therefore neither
 * waits for a merge nor reuses its temporary files in another project. */
struct aggregate_cache {
    GMutex lock;
    struct cc_compare_cache results;
};
static struct aggregate_cache *aggregates;

static void clear_aggregate(gpointer data)
{
    struct aggregate_cache *cache = data;
    cc_compare_clear(&cache->results);
    g_mutex_clear(&cache->lock);
}

static void release_aggregate(struct aggregate_cache *cache)
{
    if (cache)
        g_rc_box_release_full(cache, clear_aggregate);
}
#endif

void cc_window_removed(GtkApplication *app, GtkWindow *window, gpointer data)
{
    (void)app;
    struct desk *d = data;
    if (GTK_WIDGET(window) != d->window)
        return;
    d->stopped = TRUE;
    d->closing = TRUE;
    /* Drop focus while the notebook is still rooted. Otherwise a final
     * switch-page during GTK disposal can follow a detached child. */
    gtk_window_set_focus(window, NULL);
    g_clear_handle_id(&d->mount_timer, g_source_remove);
    for (GSList *link = d->operations; link; link = link->next) {
        struct operation *op = link->data;
        if (op->mutation && !strcmp(op->args[1], "execute")) {
            int running = 0;
            atomic_compare_exchange_strong(&op->cancelled, &running, CC_STOP_PAUSE);
        } else if (!op->mutation && !op->report)
            atomic_store(&op->cancelled, 1);
    }
}

void release_project_cache(void)
{
#ifdef G_OS_UNIX
    release_aggregate(g_steal_pointer(&aggregates));
    cc_project_cache_clear(&project_cache);
#endif
}

static void clear_directory(gpointer data)
{
#ifdef G_OS_UNIX
    cc_directory_clear(data);
#else
    (void)data;
#endif
}

static void release_directory(gpointer data)
{
    if (data)
        g_rc_box_release_full(data, clear_directory);
}

#ifdef G_OS_UNIX
static void release_decisions(gpointer data)
{
    cc_decision_reply_clear(data);
    g_free(data);
}
#endif

static gboolean decision_query(const char *verb)
{
    return !strcmp(verb, "labels") || !strcmp(verb, "decisions") || !strcmp(verb, "members");
}

static void release_review(gpointer data)
{
    struct cc_review *review = data;
    if (!review)
        return;
#ifdef G_OS_UNIX
    if (review->fd >= 0)
        close(review->fd);
#endif
    g_free(review);
}

static gboolean refreshing(const struct operation *op)
{
    const char *verb = op->args[1];
    return !strcmp(verb, "refresh") || !strcmp(verb, "incremental") ||
           !strcmp(verb, "refresh-confirmed") || !strcmp(verb, "retry");
}

/* Published inventories remain readable throughout a scan. Keep the existing
 * exclusion for other writers, such as a running transfer or project switch. */
gboolean cc_catalog_read_blocked(const struct desk *d)
{
    for (const struct operation *op = d->writer; op; op = op->next) {
        if (!op->tag && !refreshing(op)) {
            return TRUE;
        }
    }
    return FALSE;
}

/* A single ordinary refresh may share the project guard with new sources.
 * No removal, scan correction, manual analysis or second refresh can join. */
gboolean cc_refresh_blocked(const struct desk *d)
{
    if (d->loading || d->restoring || d->closing || (d->busy && !d->writer)) {
        return TRUE;
    }
    for (const struct operation *op = d->writer; op; op = op->next) {
        if (!op->tag || !op->batch) {
            return TRUE;
        }
    }
    return FALSE;
}

static void refresh_progress(struct operation *op)
{
    const char *text = op->visible;
    g_autofree char *progress = text ? g_strdup_printf("Refreshing  %s", text) : NULL;
    cc_refresh_row(op->desk, op->args[3], atomic_load(&op->cancelled) ? "Stopping refresh…"
                                          : progress ? progress : "Refreshing…", FALSE);
}

/* A stop button is scoped to its job category and current run. Recheck
 * both when clicked, even if an old tab still has keyboard focus. */
static gboolean owns_job(const struct page *p, const struct operation *op)
{
    if (!op || op->generation != p->desk->generation)
        return FALSE;
    const char *verb = op->args[1];
    if (!strcmp(verb, "verify-migration"))
        return p->type == op->origin;
    if (p->type == analysis)
        return op->helper != NULL || !strcmp(verb, "exposure");
    if (p->type == jobs)
        return !strcmp(verb, "execute");
    if (p->type == integrity)
        return !strcmp(verb, "audit-run") || !strcmp(verb, "audit-plan");
    if (p->type == archive)
        return !strcmp(verb, "archive-index") || !strcmp(verb, "archive-import") ||
               !strcmp(verb, "archive-activate") || !strcmp(verb, "archive-manage") ||
               !strcmp(verb, "archive-folder") || !strcmp(verb, "restore") || !strcmp(verb, "audit") ||
               !strcmp(verb, "archive-inspect") || !strcmp(verb, "compare-archive");
    if (p->type != scan)
        return FALSE;
    if (op->tag)
        return !strcmp(op->tag, p->id);
    return (refreshing(op) || !strcmp(verb, "move-catalog")) &&
           !strcmp(op->args[3], p->id);
}

static struct operation *page_job(const struct page *p)
{
    for (struct operation *op = p->desk->writer; op; op = op->next)
        if (owns_job(p, op))
            return op;
    return NULL;
}

char **cc_running_scan(const struct page *p)
{
    if (p->type != scan || *p->id != '~')
        return NULL;
    struct operation *op = page_job(p);
    return op ? op->args : NULL;
}

GHashTable *cc_active_attempts(struct desk *d)
{
    GHashTable *active = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (struct operation *op = d->writer; op; op = op->next) {
        const char *file = cc_attempt_file(op->attempt);
        if (file) {
            g_hash_table_add(active, g_strdup(file));
        }
    }
    return active;
}

static void stop_clicked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    struct operation *op = page_job(p);
    if (!p->stop || !op || op->token != p->stop_token)
        return;
    gboolean copying = !strcmp(op->args[1], "execute");
    gboolean cancel = button != p->stop;
    if (cancel && (!copying || button != g_object_get_data(G_OBJECT(p->stop), "cancel-copy")))
        return;
    int running = 0;
    int reason = cancel ? CC_STOP_CANCEL : CC_STOP_PAUSE;
    if (!atomic_compare_exchange_strong(&op->cancelled, &running, reason))
        return;
#ifdef G_OS_UNIX
    if (op->helper)
        g_subprocess_send_signal(op->helper, SIGINT);
#endif
    sync_job(p);
    if (op->tag)
        cc_scan_progress_row(d, op->tag, NULL, TRUE);
    else if (refreshing(op))
        refresh_progress(op);
    diagnostic(d, "WARN", !copying ? "Stop requested. Waiting for the worker to finish safely."
                          : cancel ? "Cancelling the copy. Verified outputs will be kept."
                                   : "Pausing the copy. Waiting for a safe checkpoint.");
}

void sync_job(struct page *p)
{
    struct desk *d = p->desk;
    struct operation *op = page_job(p);
    p->stop_token = op ? op->token : 0;
    if (p->type == analysis) {
        cc_manual_busy(p, d->busy != 0);
#ifdef G_OS_UNIX
        cc_manual_inspect(p, op && op->helper && op->item.examined &&
                                 !g_strcmp0(op->snapshot, d->snapshot) ? &op->item : NULL);
#endif
    }
    if (!p->stop || !p->job_label)
        return;
    gboolean own = op != NULL;
    if (!op && p->type == jobs && d->writer && !d->writer->tag)
        op = d->writer;
    gboolean enabled = own && !atomic_load(&op->cancelled);
    gboolean copying = own && !strcmp(op->args[1], "execute");
    GtkWidget *cancel = g_object_get_data(G_OBJECT(p->stop), "cancel-copy");
    if (cancel) {
        if (gtk_widget_get_visible(cancel) != copying) {
            gtk_widget_set_visible(cancel, copying);
            gtk_button_set_label(GTK_BUTTON(p->stop), copying ? "Pause copy" : "Stop check");
            cc_button_icon(p->stop, copying ? "media-playback-pause-symbolic"
                                            : "media-playback-stop-symbolic");
        }
        gtk_widget_set_sensitive(cancel, copying && enabled);
    }
    gtk_widget_set_sensitive(p->stop, enabled);
    gtk_widget_set_tooltip_text(p->stop, !own ? "No running job for this view"
                                 : copying ? "Pause safely and resume after checking the target"
                                           : "Request a safe stop for this job");
    gboolean visible = own || (p->type == jobs && op);
    gtk_widget_set_visible(p->job_label, visible);
    if (visible && p->type == scan) {
        cc_scan_meter_update(p->job_label, &op->scan_sample, op->visible, !enabled);
        return;
    }
    if (visible) {
        g_autofree char *state =
            g_strdup_printf("%s    /    %s", op->args[1], op->visible ? op->visible : "Starting…");
        gtk_label_set_text(GTK_LABEL(p->job_label), state);
        gtk_widget_set_tooltip_text(p->job_label, state);
    }
}

static void live_scans(struct page *p, GtkWidget *box)
{
    struct desk *d = p->desk;
    clear_box(box);
    for (struct operation *op = d->writer; op; op = op->next) {
        if (!op->tag)
            continue;
        GtkWidget *line = row(box, 6);
        caption(line, "mint", "Scanning");
        link_view(line, d, scan, op->tag, op->args[5], "link");
        stretch(caption(line, "mono", "%s", op->args[4]));
        link_view(line, d, scan, op->tag, "Open Scan", "border");
    }
}

static void sync_jobs(struct desk *d, gboolean changed_jobs)
{
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (p)
                sync_job(p);
            if (p && p->type == jobs && changed_jobs) {
                GtkWidget *box = g_object_get_data(G_OBJECT(w), "live-scans");
                if (box)
                    live_scans(p, box);
            }
        }
    }
}

void cc_job_attention(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *box = column(p->content, 4);
    GtkWidget *list = column(box, 4);
    g_object_set_data(G_OBJECT(p->box), "live-scans", list);
    live_scans(p, list);
    cc_attempt_list(p, column(box, 4));
    for (guint i = 0; d->sources && i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        const char *partial = g_strv_length(s) > partial_metadata ? s[partial_metadata] : "0";
        gboolean missing = !g_strcmp0(s[field_count], "missing");
        gboolean stale = !g_strcmp0(s[field_count], "changed");
        gboolean needs_scan = g_strv_length(s) > scan_timestamp && !strcmp(s[scan_timestamp], "0");
        if (!missing && !stale && !needs_scan && !binding_conflict(s) &&
            !strcmp(s[pending], "0") && !strcmp(partial, "0")) {
            continue;
        }
        GtkWidget *line = row(box, 6);
        link_view(line, d, scan, s[uuid], s[label], "link");
        if (missing || stale || binding_conflict(s)) {
            caption(line, "gold", "%s", missing ? "Locate the missing catalog"
                                       : stale ? "Review the changed catalog"
                                                 : "Reconnect the expected source");
        } else if (needs_scan) {
            caption(line, "gold", "Scan required");
        } else {
            caption(line, "gold", "%s unverified files    /    %s incomplete metadata records",
                    s[pending], partial);
        }
        link_view(line, d, scan, s[uuid], "Open Scan", "border");
    }
}

void job_controls(struct page *p)
{
    const char *name = p->type == scan       ? "Stop scan"
                       : p->type == analysis ? "Stop analysis"
                       : p->type == jobs     ? "Stop check"
                                             : "Stop archive job";
    p->stop = action(p->header, name, "border", G_CALLBACK(stop_clicked), p);
    if (p->type == jobs) {
        GtkWidget *cancel = action(p->header, "Cancel copy", "border", G_CALLBACK(stop_clicked), p);
        cc_button_icon(p->stop, "media-playback-stop-symbolic");
        cc_button_icon(cancel, "media-playback-stop-symbolic");
        cc_initial_tooltip(cancel, "End this run and keep verified outputs and records");
        gtk_widget_set_visible(cancel, FALSE);
        g_object_set_data(G_OBJECT(p->stop), "cancel-copy", cancel);
    }
    p->job_label = p->type == scan ? cc_scan_meter(p->content)
                                    : caption(p->content, "mint", "%s", "");
    sync_job(p);
}

/* Operations and this pointer are owned by the GTK main context. Workers
 * read only the atomic cancellation flag. Superseded pages ignore late replies. */
void stop_directory(struct page *p)
{
    if (p->directory_request) {
        atomic_store(&p->directory_request->cancelled, 1);
        p->directory_request = NULL;
    }
}

#ifdef G_OS_UNIX
static void record_sources(void *data, const struct cc_row_sources *row)
{
    struct operation *op = data;
    if (!op->source_rows) {
        op->source_rows = g_array_new(FALSE, FALSE, sizeof(*row));
    }
    g_array_append_vals(op->source_rows, row, 1);
}

/* Transfer the latest complete sample, including the untruncated raw
 * relative path. A fast scan never queues one GTK event per file. */
static void record_scan(void *data, const struct cc_scan_progress *sample)
{
    struct operation *op = data;
    g_mutex_lock(&op->mutex);
    g_free((char *)op->pending_scan.path);
    op->pending_scan = *sample;
    op->pending_scan.path = g_strdup(sample->path);
    g_mutex_unlock(&op->mutex);
}

static void record_progress(void *data, const char *line)
{
    struct operation *op = data;
    cc_attempt_progress(op->attempt, line);
    g_mutex_lock(&op->mutex);
    g_free(op->progress);
    op->progress = g_strdup(line);
    g_mutex_unlock(&op->mutex);
}
#endif

static void cancel_check(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct operation *op = p->directory_request;
    if (op && op->target && op->serial == p->serial) {
        atomic_store(&op->cancelled, 1);
        gtk_button_set_label(GTK_BUTTON(button), "Cancelling…");
        gtk_widget_set_sensitive(button, FALSE);
    }
}

static void check_started(struct page *p)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    GtkWidget *bar = row(box, 6);
    GtkWidget *status = caption(bar, "sub", "%s", p->type == archive
                              ? "Checking original paths and archive data…"
                              : "Checking the destination and approved paths…");
    stretch(status);
    g_object_set_data(G_OBJECT(bar), "check-progress", status);
    action(bar, "Cancel check", "border", G_CALLBACK(cancel_check), p);
}

static gboolean progress_tick(gpointer data)
{
    struct operation *op = data;
    if (op->desk->stopped)
        return G_SOURCE_CONTINUE;
    g_mutex_lock(&op->mutex);
    g_autofree char *line = g_steal_pointer(&op->progress);
    gboolean sampled = op->pending_scan.phase != CC_SCAN_IDLE;
    if (sampled) {
        g_free((char *)op->scan_sample.path);
        op->scan_sample = op->pending_scan;
        op->pending_scan = (struct cc_scan_progress){0};
    }
    g_mutex_unlock(&op->mutex);
    if ((sampled || line) && op->scan_sample.phase) {
        g_free(line);
        line = cc_scan_status(&op->scan_sample);
    }
#ifdef G_OS_UNIX
    if (op->manual_fd >= 0) {
        struct cc_manual_progress item;
        while (read(op->manual_fd, &item, sizeof(item)) == (ssize_t)sizeof(item)) {
            item.uuid[sizeof(item.uuid) - 1] = '\0';
            item.path[sizeof(item.path) - 1] = '\0';
            op->item = item;
            g_free(line);
            line = g_strdup_printf("%s    /    %s %" G_GUINT64_FORMAT
                                   "    /    %" G_GUINT64_FORMAT " findings"
                                   "    /    %" G_GUINT64_FORMAT " skipped",
                                   op->args[1], item.rebuilding ? "Rechecking" : "Inspecting",
                                   (guint64)item.examined, (guint64)item.findings,
                                   (guint64)item.skipped);
        }
    }
#endif
    if (!line || op->generation != op->desk->generation)
        return G_SOURCE_CONTINUE;
    if (op->mutation) {
        g_autofree char *safe = g_utf8_make_valid(g_strchomp(line), -1);
        replace(&op->visible, safe);
        g_autofree char *status = op->tag ? g_strdup_printf("%s    /    %s", op->args[5], safe)
                                          : g_strdup(safe);
        gtk_label_set_text(GTK_LABEL(op->desk->status), status);
        gtk_widget_set_tooltip_text(op->desk->status, status);
        sync_jobs(op->desk, FALSE);
        if (op->tag)
            cc_scan_progress_row(op->desk, op->tag, op->visible, atomic_load(&op->cancelled));
        else if (refreshing(op))
            refresh_progress(op);
    } else {
        g_autoptr(GObject) widget = g_weak_ref_get(&op->page);
        struct page *p = widget ? g_object_get_data(widget, "page") : NULL;
        if (p && p->directory_request == op && p->serial == op->serial) {
            GtkWidget *status = g_object_get_data(G_OBJECT(p->header), "directory-progress");
            if (op->target) {
                GtkWidget *box = g_object_get_data(widget, "report");
                GtkWidget *first = box ? gtk_widget_get_first_child(box) : NULL;
                status = first ? g_object_get_data(G_OBJECT(first), "check-progress") : NULL;
            }
            if (status)
                gtk_label_set_text(GTK_LABEL(status), g_strchomp(line));
        }
    }
    return G_SOURCE_CONTINUE;
}

#ifdef G_OS_UNIX
static void release_scope(gpointer data)
{
    close(GPOINTER_TO_INT(data));
}
#endif

static void release_inventory(gpointer data)
{
    fclose(data);
}

/* Only rebind the temporary tabs for this scan. Source registration must
 * never reopen a closed tab, steal focus or reset another draft. */
static void scan_finished(struct operation *op, char **lines)
{
    struct desk *d = op->desk;
#ifdef G_OS_UNIX
    (void)lines;
    const char *id = !op->error && *op->status_reply.registered ? op->status_reply.registered : NULL;
#else
    const char *id = !op->error && lines && lines[0] && g_uuid_string_is_valid(lines[0])
                         ? lines[0] : NULL;
#endif
    GKeyFile *record = cc_attempt_record(op->attempt);
    cc_scan_ended(d, op->tag, op->args, id, op->error, atomic_load(&op->cancelled), record);
    if (id)
        g_hash_table_add(d->expanded, g_strdup(id));
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (!p || p->type != scan || strcmp(p->id, op->tag))
                continue;
            if (id)
                replace(&p->id, id);
            else {
                g_object_set_data_full(G_OBJECT(w), "scan-failure",
                                       g_strdup(op->error ? op->error : "Source UUID missing."),
                                       g_free);
                if (record)
                    g_object_set_data_full(G_OBJECT(w), "scan-setup", g_key_file_ref(record),
                                           (GDestroyNotify)g_key_file_unref);
            }
        }
    }
    update_project(d);
}

static void completed(GObject *source, GAsyncResult *result, gpointer data)
{
    struct operation *op = data;
    struct desk *d = op->desk;
    g_autoptr(GObject) widget = g_weak_ref_get(&op->page);
    struct page *p = widget ? g_object_get_data(widget, "page") : NULL;
    g_autoptr(GtkWidget) rows = g_weak_ref_get(&op->rows);
    if (!p && widget && (!strcmp(op->args[1], "exclusion-impact") ||
                         !strcmp(op->args[1], "verify"))) {
        p = g_object_get_data(widget, "scan-query");
    } else if (!p && widget && !strcmp(op->args[1], "check-folder")) {
        p = g_object_get_data(widget, "folder-query");
    } else if (!p && widget &&
               (!strcmp(op->args[1], "live-path") || !strcmp(op->args[1], "hex"))) {
        p = g_object_get_data(widget, "preview-query");
    } else if (!p && widget &&
               (!strcmp(op->args[1], "archive-file") || !strcmp(op->args[1], "archive-names"))) {
        p = g_object_get_data(widget, "archive-query");
    } else if (!p && widget && (!strcmp(op->args[1], "source-order") ||
                                !strcmp(op->args[1], "job-progress"))) {
        p = g_object_get_data(widget, "order-query");
    }
    g_auto(GStrv) lines = NULL;
    (void)source;
    (void)g_task_propagate_boolean(G_TASK(result), NULL);
    d->operations = g_slist_remove(d->operations, op);
    if (widget && g_object_get_data(widget, "pending-read") == op)
        g_object_set_data(widget, "pending-read", NULL);
    if (p && p->directory_request == op) {
        p->directory_request = NULL;
        if (op->directory && !op->continuation && p->serial == op->serial &&
            d->generation == op->generation && !(op->checked_order && op->error))
            g_object_set_data_full(widget, op->checked_order ? "checked-order" : "directory-cache",
                                   g_steal_pointer(&op->directory), release_directory);
    }
    /* A click after the worker finishes, before this callback, still
     * cancels the review. Never expose a confirmation from such a race. */
    gboolean folder_review = !strcmp(op->args[1], "archive-folder") && g_strv_length(op->args) == 5;
    if (((op->target && !op->mutation) || op->links || folder_review || op->exclusion ||
         op->decisions) &&
        atomic_load(&op->cancelled))
        replace(&op->error, "Check cancelled. No files written.");
    if ((!strcmp(op->args[1], "validate") || !strcmp(op->args[1], "verify-migration")) &&
        atomic_load(&op->cancelled))
        replace(&op->error, "Plan check cancelled.");
    if ((op->queue.local || op->queue.connected) && atomic_load(&op->cancelled))
        replace(&op->error, "Queue inspection cancelled.");
    if (op->maintenance && !op->error && !cc_maintenance_published(op->maintenance->kind) &&
        atomic_load(&op->cancelled))
        replace(&op->error, "Archive review cancelled.");
    if (op->origin == usage && atomic_load(&op->cancelled) &&
        (!strcmp(op->args[1], "usage") || !strcmp(op->args[1], "usage-groups")))
        replace(&op->error, "Disk Usage cancelled. Apply to measure again.");
    if (op->source_order && atomic_load(&op->cancelled)) {
        replace(&op->error, "Source order cancelled.");
    }
    if (op->origins.rows && atomic_load(&op->cancelled))
        replace(&op->error, "Ranking cancelled. No choices changed.");
    if (op->review_reply) {
        if (atomic_load(&op->cancelled)) {
            /* The target guard above already records that no files were written. */
            if (!op->target)
                replace(&op->error, "Review cancelled. No changes made.");
        } else if (op->review_reply->kind && strcmp(op->review_reply->snapshot, d->snapshot)) {
            replace(&op->error, "The project changed. Review the current selection again.");
        }
    }
    release_directory(op->directory);
    if (op->timer)
        g_source_remove(op->timer);
    if (op->mutation) {
        d->busy--;
        struct operation **link = &d->writer;
        while (*link != op)
            link = &(*link)->next;
        *link = op->next;
#ifdef G_OS_UNIX
        if (op->batch && (!d->writer || d->writer->batch != op->batch))
            cc_scan_batch_free(op->batch);
#endif
        if (!d->stopped)
            sync_jobs(d, TRUE);
        if (!d->stopped && d->generation == op->generation && op->args[2])
            cc_order_event(d, op->args[1], op->args[3], FALSE,
                           op->error && !op->result ? -1 : op->result);
        if (!d->stopped && !d->busy)
            gtk_spinner_stop(GTK_SPINNER(d->activity));
    }
    if (d->stopped)
        goto cleanup;
    if (d->generation == op->generation && op->mutation && refreshing(op)) {
        const char *state = atomic_load(&op->cancelled) ? "Refresh stopped" : "Refresh failed";
        g_autofree char *failure = op->error ? g_strdup_printf("%s    /    %s", state, op->error)
                                             : NULL;
        cc_refresh_row(d, op->args[3], failure, TRUE);
    }
    gboolean current = !op->serial || (p && p->serial == op->serial);
    if ((op->origins.rows || op->review_reply) && p && !gtk_widget_get_root(GTK_WIDGET(widget)))
        current = FALSE;
    if (d->generation == op->generation && op->mutation && op->error) {
        const char *subject = op->tag ? op->args[5] : op->args[1];
        g_autofree char *status = g_strdup_printf("%s    /    %s", subject, op->error);
        diagnostic(d, op->result == 2 || atomic_load(&op->cancelled) ? "WARN" : "ERROR", status);
    } else if (d->generation == op->generation && op->mutation) {
        g_autofree char *status = g_strdup_printf("Completed    /    %s", op->tag ? op->args[5] : op->args[1]);
        message(d, status);
    }
    if (d->generation == op->generation && !cc_attempt_saved(op->attempt)) {
        diagnostic(d, "WARN", "Could not save this job's local recovery notice.");
    }
    if (d->generation == op->generation && op->history_unavailable)
        diagnostic(d, "WARN", "Offline progress could not be saved. Recheck the archive ledger.");
    if (op->hint) {
        if (d->generation == op->generation && widget && gtk_widget_get_root(GTK_WIDGET(widget)) &&
            !op->error && op->inspection && !d->closing && !strcmp(op->snapshot, d->snapshot)) {
            show_locations_hint(d, GTK_WIDGET(widget), op->inspection);
        }
    } else if (d->generation == op->generation && (current || op->done == changed)) {
        if (!op->error && (!strcmp(op->args[1], "status") ||
                           !strcmp(op->args[1], "layout-save"))) {
            d->project_bytes = op->project_bytes;
        }
        if (op->done == changed && !op->error) {
            if (!strcmp(op->args[1], "detach"))
                g_object_set_data_full(G_OBJECT(d->window), "removed-source",
                                       g_strdup(op->args[3]), g_free);
#ifdef G_OS_UNIX
            /* An unpinned inspector follows the live selection. Skip a stale
             * locations request if that address has just been purged. */
            if (!strcmp(op->args[1], "exclude") && !g_strcmp0(d->selected_id, op->args[3]) &&
                cc_under(op->args[4], d->selected)) {
                replace(&d->selected, "");
                replace(&d->selected_id, "");
            }
#endif
            cc_review_edit(d, current && op->advance ? p : NULL, op->args, op->advance_scroll);
        }
        if (!op->error && p && (p->type == files || p->type == search) &&
            (!strcmp(op->args[1], "add-mixed") || !strcmp(op->args[1], "add-eligible"))) {
            for (guint i = 3; op->args[i] && op->args[i + 1] && op->args[i + 2]; i += 3) {
                g_autofree char *key = p->type == files
                    ? g_strdup(op->args[i + 1])
                    : g_strconcat(op->args[i], ":", op->args[i + 1], NULL);
                g_hash_table_remove(p->marks, key);
            }
            if (!g_hash_table_size(p->marks)) {
                g_clear_pointer(&p->batch_dest, g_free);
            }
        }
        if (!op->error && p && p->type == files && !strcmp(op->args[1], "add")) {
            for (guint i = 4; op->args[i] && op->args[i + 1]; i += 2)
                g_hash_table_remove(p->marks, op->args[i]);
            if (!g_hash_table_size(p->marks))
                g_clear_pointer(&p->batch_dest, g_free);
        }
        const char *text = op->text ? op->text : "";
        lines = g_strsplit(text, "\n", -1);
        if (op->report) {
            if (op->error) {
                g_autofree char *notice =
                    g_strdup_printf("Incomplete report    /    %s", op->error);
                message(d, notice);
            } else
                message(d, !strcmp(op->args[1], "report") ? "Project report exported"
                                                          : "Archive report exported");
        } else if (op->error && !op->mutation && !atomic_load(&op->cancelled)) {
            g_autofree char *status = g_strdup_printf("%s    /    %s", op->args[1], op->error);
            diagnostic(d, "ERROR", status);
        }
        if (p && !op->error && (!strcmp(op->args[1], "preflight") ||
                                !strcmp(op->args[1], "restore-check")))
            g_object_set_data_full(widget, "checked-target", g_steal_pointer(&op->target),
                                   release_review);
        if (p && current && op->exposure && !op->error) {
            g_object_set_data_full(widget, "exposure", g_steal_pointer(&op->exposure),
                                   release_inventory);
        }
        if (p && current && op->links && !atomic_load(&op->cancelled)) {
            gboolean restore = !strcmp(op->args[1], "restore-check");
            if (restore || !op->error)
                g_object_set_data_full(widget, restore ? "restore-paths" : "management-links",
                                       g_steal_pointer(&op->links), release_inventory);
        }
        if (p && current && op->issues) {
            g_object_set_data_full(widget, "issues", g_steal_pointer(&op->issues), release_inventory);
            g_object_set_data_full(widget, "issue-revision", g_strdup(op->snapshot), g_free);
        }
        if (p && current && op->inventory && (!op->maintenance || !atomic_load(&op->cancelled)))
            g_object_set_data_full(G_OBJECT(p->box), "inventory", g_steal_pointer(&op->inventory),
                                   release_inventory);
        if (p && current && !op->continuation && !strcmp(op->args[1], "directory")) {
            if (op->mask && !op->error) {
                g_autoptr(GDateTime) now = g_date_time_new_now_local();
                g_object_set_data_full(widget, "unsecured-time",
                                       g_date_time_format(now, "%Y-%m-%d %H:%M:%S"), g_free);
            }
            g_object_set_data_full(widget, "unsecured-mask",
                                   op->error ? NULL : g_steal_pointer(&op->mask),
                                   (GDestroyNotify)g_bytes_unref);
        }
        if (p && current && !op->error && op->source_rows) {
            g_object_set_data_full(widget, "source-rows", g_steal_pointer(&op->source_rows),
                                   (GDestroyNotify)g_array_unref);
        }
        /* Only the current request may present its borrowed page. The view
         * retains the cells it needs and no worker or catalog pointers. */
        if (current && p && *op->check.snapshot && !atomic_load(&op->cancelled))
            g_object_set_data(widget, "plan-check", &op->check);
        if (current && p && op->maintenance && op->maintenance->kind &&
            (cc_maintenance_published(op->maintenance->kind) || !atomic_load(&op->cancelled)))
            g_object_set_data(widget, "maintenance-reply", op->maintenance);
        if (current && p && op->statistics && !op->error)
            g_object_set_data(widget, "statistics-page", op->statistics);
        if (current && p && op->exclusion && !op->error)
            g_object_set_data(widget, "exclusion-review", op->exclusion);
        if (current && p && *op->removal.snapshot && !op->error)
            g_object_set_data(widget, "removal-impact", &op->removal);
        if (current && p && op->pending_list && !op->error)
            g_object_set_data(widget, "pending-list", op->pending_list);
        if (current && p && (op->queue.local || op->queue.connected) && !op->error &&
            !atomic_load(&op->cancelled))
            g_object_set_data(widget, "queue-page", &op->queue);
        if (current && p && op->source_order && !op->error) {
            g_object_set_data(widget, "source-order", op->source_order);
        }
        if (current && p && op->folders.ready && !op->error)
            g_object_set_data(widget, "folder-page", &op->folders);
        if (current && p && op->origins.ready && !op->error)
            g_object_set_data(widget, "origin-page", &op->origins);
        if (current && p && op->review_reply &&
            (!op->error || op->review_reply->kind == CC_REVIEW_CONFLICTS ||
             op->review_reply->kind == CC_REVIEW_PREFLIGHT) &&
            !atomic_load(&op->cancelled) && !strcmp(op->review_reply->snapshot, d->snapshot))
            g_object_set_data(widget, "review-reply", op->review_reply);
        if (current && p && op->listing.items && !op->error)
            g_object_set_data(widget, "listing-page", &op->listing);
        if (current && p && op->listing.items)
            g_object_set_data(widget, "listing-request", op->args);
#ifdef G_OS_UNIX
        if (current && p && op->decisions && !op->error)
            g_object_set_data_full(widget, "decision-page", g_steal_pointer(&op->decisions),
                                   release_decisions);
#endif
        if (current && p && op->coverage && !op->error) {
            g_object_set_data(widget, "coverage-page", op->coverage);
            if (op->coverage->observed) {
                struct cc_coverage_evidence *proof = g_steal_pointer(&op->coverage->observed);
                GBytes *evidence = g_bytes_new_take(proof, sizeof(*proof) + proof->count);
                g_object_set_data_full(widget, "coverage-evidence", evidence,
                                       (GDestroyNotify)g_bytes_unref);
            }
        }
        if (*op->verification.revision && !op->error)
            d->verified_revision = op->verification.revision;
        if (op->overview.requested)
            d->overview_reply = &op->overview;
        if (!op->error)
            d->inspection_reply = op->inspection;
        if (!op->error && (op->status_reply.name || *op->status_reply.registered ||
            ((op->status_reply.notes || op->status_reply.layout) && !atomic_load(&op->cancelled))))
            d->status_reply = &op->status_reply;
        if (*op->binding_reply.token)
            d->binding_reply = &op->binding_reply;
#ifdef G_OS_UNIX
        if (current && p && op->review_fd > 0 && !op->error) {
            g_object_set_data_full(widget, "manual-scope-fd", GINT_TO_POINTER(op->review_fd),
                                   release_scope);
            op->review_fd = 0;
        }
        if (current && p && op->usage_index && !op->error)
            g_object_set_data_full(G_OBJECT(p->content), "usage-index",
                                   g_steal_pointer(&op->usage_index),
                                   (GDestroyNotify)cc_usage_index_free);
#endif
        gboolean children = current && p && !strcmp(op->args[1], "check-folder");
        if (children && !op->error) {
            g_object_set_data(widget, "folder-check", &op->children);
        }
        if (op->tag)
            scan_finished(op, lines);
        else if (!op->row_fetch)
            op->done(d, current ? p : NULL, lines, op->error);
        else if (current && p && rows && gtk_widget_get_root(rows)) {
            g_object_set_data(widget, "row-response", rows);
            op->done(d, p, lines, op->error);
            g_object_set_data(widget, "row-response", NULL);
            if (op->error)
                cc_rows_problem(rows, op->error);
        }
        if (children) {
            g_object_set_data(widget, "folder-check", NULL);
        }
        d->verified_revision = NULL;
        d->overview_reply = NULL;
        d->status_reply = NULL;
        d->inspection_reply = NULL;
        d->binding_reply = NULL;
        if (current && p && *op->check.snapshot)
            g_object_set_data(widget, "plan-check", NULL);
        if (current && p && op->maintenance)
            g_object_set_data(widget, "maintenance-reply", NULL);
        if (current && p && op->statistics)
            g_object_set_data(widget, "statistics-page", NULL);
        if (current && p && op->exclusion)
            g_object_set_data(widget, "exclusion-review", NULL);
        if (current && p && *op->removal.snapshot)
            g_object_set_data(widget, "removal-impact", NULL);
        if (current && p && op->pending_list)
            g_object_set_data(widget, "pending-list", NULL);
        if (current && p && (op->queue.local || op->queue.connected))
            g_object_set_data(widget, "queue-page", NULL);
        if (current && p && op->source_order) {
            g_object_set_data(widget, "source-order", NULL);
        }
        if (current && p && op->folders.ready)
            g_object_set_data(widget, "folder-page", NULL);
        if (current && p && op->origins.ready)
            g_object_set_data(widget, "origin-page", NULL);
        if (current && p && op->review_reply)
            g_object_set_data(widget, "review-reply", NULL);
        if (current && p && op->listing.items) {
            g_object_set_data(widget, "listing-page", NULL);
            g_object_set_data(widget, "listing-request", NULL);
        }
        if (current && p && op->coverage)
            g_object_set_data(widget, "coverage-page", NULL);
    }
cleanup:
#ifdef G_OS_UNIX
    cc_usage_index_free(op->usage_index);
    release_aggregate(op->aggregate);
    cc_plan_check_clear(&op->check);
    cc_maintenance_clear(op->maintenance);
    g_free(op->maintenance);
    release_decisions(op->decisions);
    cc_coverage_clear(op->coverage);
    cc_status_clear(&op->status_reply);
    cc_statistics_clear(op->statistics);
    g_free(op->statistics);
    cc_removal_clear(&op->removal);
    cc_exclusion_clear(op->exclusion);
    g_free(op->exclusion);
    cc_pending_clear(op->pending_list);
    g_free(op->pending_list);
    cc_queue_clear(&op->queue);
    cc_source_order_clear(op->source_order);
    g_free(op->source_order);
    cc_folder_page_clear(&op->folders);
    g_free(op->folders.rows);
    cc_origin_page_clear(&op->origins);
    g_free(op->origins.rows);
    cc_review_reply_clear(op->review_reply);
    g_free(op->review_reply);
    if (op->inspection) {
        cc_inspection_clear(op->inspection);
        g_free(op->inspection->items);
        g_free(op->inspection);
    }
    cc_listing_clear(&op->listing);
    g_free(op->listing.items);
#endif
    free(op->overview.sources);
    g_free(op->coverage);
    g_clear_pointer(&op->evidence, g_bytes_unref);
    cc_attempt_release(op->attempt);
    g_clear_pointer(&op->source_rows, g_array_unref);
    g_clear_pointer(&op->mask, g_bytes_unref);
    release_review(op->target);
    if (rows)
        cc_rows_finished(rows);
    g_weak_ref_clear(&op->rows);
    g_weak_ref_clear(&op->page);
#ifdef G_OS_UNIX
    if (op->manual_fd >= 0)
        close(op->manual_fd);
    if (op->review_fd > 0)
        close(op->review_fd);
#endif
    g_clear_object(&op->helper);
    g_mutex_clear(&op->mutex);
    g_free(op->progress);
    g_free((char *)op->pending_scan.path);
    g_free((char *)op->scan_sample.path);
    g_free(op->visible);
    g_free(op->tag);
    if (op->inventory)
        fclose(op->inventory);
    if (op->issues)
        fclose(op->issues);
    if (op->links)
        fclose(op->links);
    if (op->exposure)
        fclose(op->exposure);
    g_free(op->report);
    g_free(op->report_root);
    g_free(op->review_catalog);
    g_strfreev(op->roots);
    g_free(op->focus);
    g_free(op->focus_source);
    g_free(op->text);
    g_free(op->error);
    g_strfreev(op->args);
    g_free(op);
}

/* Keep canonicalization and filesystem probes out of the GTK thread.
 * This guard supplements the engine checks with every known project root,
 * including disconnected sources that the archive itself cannot name. */
static const char *destination(const struct operation *op, gboolean *tree)
{
    const char *verb = op->args[1];
    *tree = FALSE;
    if (op->report)
        return op->report;
    guint arg;
    if (!strcmp(verb, "move-catalog"))
        arg = 4;
    else if (!strcmp(verb, "archive-index"))
        arg = 3;
    else {
        *tree = TRUE;
        if (!strcmp(verb, "archive-import") || !strcmp(verb, "archive-activate"))
            arg = 2;
        else if (!strcmp(verb, "restore-check") || !strcmp(verb, "restore"))
            arg = 4;
        else
            return NULL;
    }
    return g_strv_length(op->args) > arg ? op->args[arg] : "";
}

static const char *destination_problem(const struct operation *op, char **report_path)
{
    if (!op->roots)
        return NULL;
    gboolean tree;
    const char *path = destination(op, &tree);
#ifdef G_OS_UNIX
    if (op->report) {
        GStatBuf st;
        g_autofree char *selected = cc_canonical(path);
        if (!selected || !g_lstat(path, &st) || errno != ENOENT)
            return "Choose an unused report name in an existing folder.";
        g_autofree char *target_path = cc_canonical(op->report_root);
        if ((!strcmp(op->args[1], "export") && !target_path) || cc_under(target_path, selected))
            return "Choose a report path outside the archive.";
        path = *report_path = g_steal_pointer(&selected);
    }
#else
    (void)report_path;
#endif
    if (!cc_separate_destination(op->roots, path, tree))
        return op->report ? "Choose a report path outside the source folders."
                          : "Use a separate destination outside every project source.";
    return NULL;
}

static void process_job(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    (void)cancel;
    struct operation *op = data;
    if (!op->mutation && atomic_load(&op->cancelled)) {
        op->result = 2;
        op->error = g_strdup("Operation cancelled");
        g_task_return_boolean(task, TRUE);
        return;
    }
    cc_attempt_start(op->attempt);
    g_autofree char *report_path = NULL;
    const char *problem = destination_problem(op, &report_path);
    if (problem) {
        op->result = -1;
        op->error = g_strdup(problem);
    } else if (op->helper) {
        g_autoptr(GError) error = NULL;
        g_autofree char *diagnostic = NULL;
        if (!g_subprocess_communicate_utf8(op->helper, NULL, NULL,
                                          op->inventory ? NULL : &op->text, &diagnostic, &error))
            op->error = g_strdup(error->message);
        else if (!g_subprocess_get_successful(op->helper))
            op->error =
                g_strdup(diagnostic && *diagnostic ? diagnostic : "Analysis could not finish");
#ifdef G_OS_UNIX
        /* The GTK tab can have gone away during the helper run. Commit
         * completed work before relying on any view or GTK callback. */
        if (!cc_pause_record(op->args, op->snapshot, op->inventory,
                             atomic_load(&op->cancelled), !op->error)) {
            char *first = op->error;
            op->error = g_strdup_printf("%s%sCould not update the local pause file",
                                        first ? first : "", first ? "    /    " : "");
            g_free(first);
        }
#endif
        if (op->inventory && fseek(op->inventory, 0, SEEK_SET)) {
            g_clear_pointer(&op->inventory, release_inventory);
            if (!op->error) {
                op->error = g_strdup("Cannot rewind analysis findings");
            }
        }
    } else {
#ifdef G_OS_UNIX
        struct cc_error err = {0};
        size_t length = 0;
        char *buffer = NULL;
        g_autofree char *stage = NULL;
        FILE *out = NULL;
        gboolean inventory = !strcmp(op->args[1], "archive-inspect");
        if (inventory)
            out = tmpfile();
        else if (op->report) {
            g_autofree char *folder = g_path_get_dirname(report_path);
            stage = g_build_filename(folder, ".ccurate-report-XXXXXX", NULL);
            int fd = g_mkstemp_full(stage, O_WRONLY | O_CLOEXEC, 0600);
            if (fd >= 0) {
                out = fdopen(fd, "wb");
                if (!out) {
                    close(fd);
                    unlink(stage);
                }
            }
        } else
            out = open_memstream(&buffer, &length);
        gboolean links = !strcmp(op->args[1], "archive-manage") &&
                         g_strv_length(op->args) > 4 && g_str_has_prefix(op->args[4], "review-");
        if (!strcmp(op->args[1], "restore-check"))
            links = TRUE;
        gboolean issues = !strcmp(op->args[1], "verify-migration") ||
                          !strcmp(op->args[1], "preflight") || !strcmp(op->args[1], "validate");
        if (out && ((links && !(op->links = tmpfile())) ||
                    (issues && !(op->issues = tmpfile())) ||
                    (!strcmp(op->args[1], "exposure") && !(op->exposure = tmpfile())))) {
            fclose(out);
            out = NULL;
            free(buffer);
            buffer = NULL;
        }
        if (out) {
            struct cc_job job = {.exposure = op->exposure,
                                 .available_only = op->available_only,
                                 .portable_names = op->portable_names,
                                 .all_originals = op->all_originals,
                                 .review_reply = op->review_reply,
                                 .local_owner = op->local_owner,
                                 .issues = op->issues,
                                 .links = op->links,
                                 .coverage = op->coverage,
                                 .verification = &op->verification,
                                 .target = op->target,
                                 .scan_batch = op->batch,
                                 .project_cache = &project_cache,
                                 .directory = op->continuation ? NULL : op->directory,
                                 .checked_directory = op->continuation ? op->directory : NULL,
                                 .focus = op->focus,
                                 .focus_source = op->focus_source,
                                 .output = out,
                                 .expected = op->snapshot,
                                 .progress = record_progress,
                                 .scan_progress_ms = op->scan_progress_ms,
                                 .context = op,
                                 .cancel = &op->cancelled};
            if (op->tag || !strcmp(op->args[1], "refresh") ||
                !strcmp(op->args[1], "refresh-confirmed") || !strcmp(op->args[1], "incremental"))
                job.scan_progress = record_scan;
            if (!strcmp(op->args[1], "exclusions") || !strcmp(op->args[1], "exclusion-impact"))
                job.exclusion = op->exclusion = g_new0(struct cc_exclusion_review, 1);
            if (!strcmp(op->args[1], "impact-detach"))
                job.removal = &op->removal;
            if (!strcmp(op->args[1], "validate") || !strcmp(op->args[1], "verify-migration"))
                job.plan_check = &op->check;
            if (inventory || !strcmp(op->args[1], "archive-names") ||
                !strcmp(op->args[1], "compare-archive") || !strcmp(op->args[1], "audit") ||
                !strcmp(op->args[1], "archive-verify") || !strcmp(op->args[1], "audit-status") ||
                !strcmp(op->args[1], "audit-plan") || !strcmp(op->args[1], "audit-run") ||
                !strcmp(op->args[1], "archive-file") || !strcmp(op->args[1], "archive-index") ||
                !strcmp(op->args[1], "archive-import") || !strcmp(op->args[1], "archive-activate") ||
                !strcmp(op->args[1], "archive-folder") || !strcmp(op->args[1], "archive-manage") ||
                !strcmp(op->args[1], "restore-check"))
                job.maintenance = op->maintenance = g_new0(struct cc_maintenance_reply, 1);
            if (decision_query(op->args[1]))
                job.decisions = op->decisions = g_new0(struct cc_decision_reply, 1);
            if (!strcmp(op->args[1], "unverified"))
                job.pending_list = op->pending_list = g_new0(struct cc_pending_list, 1);
            if (!strcmp(op->args[1], "job-progress") || !strcmp(op->args[1], "job-status"))
                job.queue = &op->queue;
            if (!strcmp(op->args[1], "source-order")) {
                job.source_order = op->source_order = g_new0(struct cc_order_reply, 1);
            }
            if (!strcmp(op->args[1], "scope") && op->args[2] &&
                !g_strcmp0(op->args[3], "--statistics"))
                job.statistics = op->statistics = g_new0(struct cc_statistics_page, 1);
            if (!strcmp(op->args[1], "status") || !strcmp(op->args[1], "notes") ||
                !strcmp(op->args[1], "layout-load") || !strcmp(op->args[1], "attach") ||
                !strcmp(op->args[1], "init") || !strcmp(op->args[1], "scan") ||
                !strcmp(op->args[1], "scan-resume"))
                job.status = &op->status_reply;
            if (!strcmp(op->args[1], "check-folder")) {
                job.folder_check = &op->children;
            }
            if (!strcmp(op->args[1], "check-binding"))
                job.binding_report = &op->binding_reply;
            struct cc_directory_mask *saved = NULL;
            if (!op->continuation && !strcmp(op->args[1], "directory"))
                job.save_mask = &saved;
            else if (op->mask)
                job.mask = g_bytes_get_data(op->mask, NULL);
            if (op->directory && op->origin == folder_compare) {
                op->folders.capacity = CC_VISIBLE_ROWS;
                op->folders.rows = g_new0(struct cc_folder_row, CC_VISIBLE_ROWS);
                job.folders = &op->folders;
            } else if (!strcmp(op->args[1], "originals") ||
                       !strcmp(op->args[1], "review-originals")) {
                op->origins.capacity = CC_VISIBLE_ROWS;
                op->origins.rows = g_new0(struct cc_origin_row, CC_VISIBLE_ROWS);
                job.origins = &op->origins;
            } else if (op->directory || !strcmp(op->args[1], "plan-tree")) {
                op->listing.capacity = CC_VISIBLE_ROWS;
                op->listing.items = g_new0(struct cc_listing_item, CC_VISIBLE_ROWS);
                job.listing = &op->listing;
            }
            if (!strcmp(op->args[1], "locations") || !strcmp(op->args[1], "live-path") ||
                !strcmp(op->args[1], "archive-file") || !strcmp(op->args[1], "hex")) {
                job.inspection = op->inspection = g_new0(struct cc_inspection, 1);
                if (!strcmp(op->args[1], "locations")) {
                    job.inspection->capacity = CC_VISIBLE_ROWS;
                    job.inspection->items = g_new0(struct cc_location, CC_VISIBLE_ROWS);
                }
            }
            if (job.listing || op->origin == preview || op->origin == file_details) {
                job.visible_sources = record_sources;
            }
            /* A restored workspace can open three views of the same data.
             * Serialize only aggregate work, never GUI or file navigation. */
            if (op->aggregate) {
                g_mutex_lock(&op->aggregate->lock);
                job.comparisons = &op->aggregate->results;
                if (!strcmp(op->args[1], "capacity") ||
                    (op->args[2] && op->args[3] && !strcmp(op->args[3], "--explorer")))
                    job.overview = &op->overview;
            }
            job.matrix_counts = op->origin == compare;
            job.native_usage = op->origin == usage;
            job.index_usage = (op->origin == usage && (!strcmp(op->args[1], "usage") ||
                               !strcmp(op->args[1], "usage-groups"))) ||
                              (op->origin == archive && !strcmp(op->args[1], "compare-archive"));
            g_auto(GStrv) review_args = op->review_catalog
                ? cc_exclusion_arguments(op->args, op->review_catalog, &op->cancelled) : NULL;
            char **args = review_args ? review_args : op->args;
            int rc = cc_run(&job, g_strv_length(args), args, &err);
            /* Persist the reviewed fields on this worker. Run can then
             * hand the prepared descriptor to the media helper without
             * serializing millions of paths on the GTK event thread. */
            if (!rc && op->origin == analysis && !strcmp(op->args[1], "scope") &&
                !g_strcmp0(op->args[3], "--analysis")) {
                op->review_fd = cc_manual_scope_stream((const char *const *)(op->args + 5),
                                                       &op->cancelled, &err);
                if (op->review_fd < 0)
                    rc = -1;
            }
            op->usage_index = job.usage_index;
            if (op->issues && (fflush(op->issues) || ferror(op->issues))) {
                g_clear_pointer(&op->issues, release_inventory);
                rc = cc_fail(&err, "Issue list incomplete. Check temporary storage and repeat the check.");
            }
            op->history_unavailable = job.history_unavailable;
            if (job.comparisons)
                g_mutex_unlock(&op->aggregate->lock);
            if (saved)
                op->mask = g_bytes_new_take(saved, sizeof(*saved) + saved->rows / 8 + 1);
            if (op->exposure && !rc && (fflush(op->exposure) || fseeko(op->exposure, 0, SEEK_SET))) {
                rc = cc_fail(&err, "Cannot finish the source loss report");
            }
            if (stage && !rc && (fflush(out) || fsync(fileno(out))))
                rc = cc_fail(&err, "Cannot synchronize the report");
            if (inventory && (rc == 0 || rc == 2) && !fflush(out) && !fseeko(out, 0, SEEK_SET))
                op->inventory = out;
            else if ((fclose(out) || inventory) && (!rc || rc == 2))
                rc = cc_fail(&err, "Cannot finish writing results");
            if (stage) {
                /* No partial final files and no overwrite even when another
                 * process created the destination after the file dialog. */
                if (!rc && link(stage, report_path))
                    rc = cc_fail(&err, "Cannot publish a new report. Check the name and the "
                                       "destination's hard-link support.");
                unlink(stage);
            }
            if (!rc && (!strcmp(op->args[1], "status") ||
                        !strcmp(op->args[1], "layout-save"))) {
                GStatBuf file;
                if (!g_stat(op->args[2], &file) && file.st_size > 0) {
                    op->project_bytes = file.st_size;
                }
            }
            op->result = rc;
            if (rc)
                op->error = g_utf8_make_valid(*err.message ? err.message : "Operation failed", -1);
            if (buffer) {
                op->text = g_strndup(buffer, length);
                free(buffer);
                if (!rc && !strcmp(op->args[1], "status"))
                    cc_pause_expire(op->args[2], op->status_reply.snapshot);
            }
        } else
            op->error = g_strdup(op->report ? "Cannot stage the report in this folder"
                                            : "Cannot allocate the result buffer");
#else
        op->error =
            g_strdup("Native file operations are not available in this desktop test build.");
#endif
    }
    cc_attempt_finish(op->attempt, op->error, atomic_load(&op->cancelled));
    g_task_return_boolean(task, TRUE);
}

/* Only the main context touches this queue. Limit expensive reads before
 * they reach GLib's shared pool, leaving workers available for navigation,
 * project changes, preview and interactive checks. Completion starts the
 * next request while the running task still holds the application. */
static GQueue queued_reads = G_QUEUE_INIT;
static guint running;

static void read_slot_free(GObject *task, GParamSpec *spec, gpointer data)
{
    (void)task;
    (void)spec;
    (void)data;
    g_autoptr(GTask) next = g_queue_pop_head(&queued_reads);
    if (next)
        cc_background(next, process_job);
    else
        --running;
}

static void dispatch(GTask *task, gboolean large, gboolean foreground)
{
    if (!large) {
        cc_background(task, process_job);
        return;
    }
    g_task_set_priority(task, G_PRIORITY_DEFAULT + (foreground ? 5 : 20));
    g_signal_connect(task, "notify::completed", G_CALLBACK(read_slot_free), NULL);
    if (running < 3) {
        ++running;
        cc_background(task, process_job);
        return;
    }
    GList *at = queued_reads.head;
    while (at && g_task_get_priority(at->data) <= g_task_get_priority(task))
        at = at->next;
    g_queue_insert_before(&queued_reads, at, g_object_ref(task));
}

static void launch(struct desk *d, struct page *p, response_fn done, const char **argv,
                   const char *report, GtkWidget *hint, GBytes *mask)
{
    if (d->stopped)
        return;
    bool manual = !strcmp(argv[1], "quality") || !strcmp(argv[1], "similarity");
    gboolean loss = !strcmp(argv[1], "exposure");
    /* A mount notification invalidates the GUI's old binding snapshot.
     * Only the independent read-only observer can query fresh bindings. */
    gboolean observer = p && (!strcmp(argv[1], "source-order") ||
                              !strcmp(argv[1], "job-progress")) &&
                        g_object_get_data(G_OBJECT(p->box), "order-query") == p;
    gboolean archive_read = !strcmp(argv[1], "archive-file") || !strcmp(argv[1], "archive-names");
    gboolean mutation = done == changed || manual || loss || !strcmp(argv[1], "init") ||
                        !strcmp(argv[1], "archive-index") || !strcmp(argv[1], "archive-import") ||
                        !strcmp(argv[1], "archive-activate") || !strcmp(argv[1], "archive-manage") ||
                        !strcmp(argv[1], "archive-folder") || !strcmp(argv[1], "audit-run") ||
                        !strcmp(argv[1], "set-notes") ||
                        !strcmp(argv[1], "audit-plan") || !strcmp(argv[1], "restore") ||
                        !strcmp(argv[1], "layout-save") || !strcmp(argv[1], "verify-migration") ||
                        !strcmp(argv[1], "audit") || !strcmp(argv[1], "archive-inspect") ||
                        !strcmp(argv[1], "compare-archive");
    gboolean initial = !strcmp(argv[1], "scan") || !strcmp(argv[1], "scan-resume");
    gboolean overlap = initial && d->writer && (d->writer->tag || d->writer->helper);
    gboolean join = mutation && d->busy &&
                    (!strcmp(argv[1], "refresh") || !strcmp(argv[1], "incremental")) &&
                    !cc_refresh_blocked(d);
    if (mutation && d->busy && !overlap && !join) {
        message(d, "A project change is in progress. Try again when it finishes.");
        return;
    }
    GSubprocess *helper = NULL;
#ifdef G_OS_UNIX
    int pipe_ends[2] = {-1, -1};
#endif
    FILE *findings = NULL;
    if (manual) {
        g_autofree char *dir = g_path_get_dirname(d->cli);
        g_autofree char *path = g_build_filename(dir, "ccurate-media", NULL);
        g_autoptr(GError) failure = NULL;
        g_autoptr(GPtrArray) command = g_ptr_array_new();
        g_ptr_array_add(command, path);
#ifdef G_OS_UNIX
        /* Keep the complete list in op->args for pause recording. Only the
         * project, review and optional resume token travel in argv. */
        size_t count = g_strv_length((char **)argv);
        size_t first = count > 5 && !strcmp(argv[5], "--resume") ? 7 : 5;
        if (count < first + 2 || strcmp(argv[3], "--review") || strlen(argv[4]) != 64) {
            done(d, p, NULL, "Review the analysis selection again");
            return;
        }
        for (size_t i = 1; i < first; ++i)
            g_ptr_array_add(command, (gpointer)argv[i]);
        g_ptr_array_add(command, "--scope-fd");
#else
        for (size_t i = 1; argv[i]; ++i)
            g_ptr_array_add(command, (gpointer)argv[i]);
#endif
        g_ptr_array_add(command, NULL);
        /* Keep the native desktop's complete review in a private anonymous
         * stream. Pagination never launches a second analysis. */
        GSubprocessFlags flags = G_SUBPROCESS_FLAGS_STDERR_PIPE;
#ifdef G_OS_UNIX
        findings = p ? g_object_steal_data(G_OBJECT(p->box), "resume-findings") : NULL;
        if (!findings) {
            findings = tmpfile();
        }
        int stream_fd = findings ? dup(fileno(findings)) : -1;
        if (stream_fd < 0) {
            if (findings) {
                fclose(findings);
            }
            done(d, p, NULL, "Cannot create a private review stream");
            return;
        }
#else
        flags |= G_SUBPROCESS_FLAGS_STDOUT_PIPE;
#endif
        g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(flags);
#ifdef G_OS_UNIX
        g_subprocess_launcher_take_stdout_fd(launcher, stream_fd);
        int scope_fd = p ? GPOINTER_TO_INT(g_object_steal_data(G_OBJECT(p->box),
                                                               "manual-scope-fd")) : 0;
        if (scope_fd <= 0) {
            fclose(findings);
            done(d, p, NULL, "Review the analysis selection again");
            return;
        }
        g_subprocess_launcher_take_stdin_fd(launcher, scope_fd);
        if (g_unix_open_pipe(pipe_ends, FD_CLOEXEC, NULL)) {
            if (g_unix_set_fd_nonblocking(pipe_ends[0], TRUE, NULL) &&
                g_unix_set_fd_nonblocking(pipe_ends[1], TRUE, NULL)) {
                g_subprocess_launcher_take_fd(launcher, pipe_ends[1], 3);
                g_ptr_array_insert(command, 3, "--progress-pipe");
            } else {
                close(pipe_ends[0]);
                close(pipe_ends[1]);
                pipe_ends[0] = -1;
            }
        }
#endif
        helper = g_subprocess_launcher_spawnv(launcher, (const gchar *const *)command->pdata,
                                              &failure);
        if (!helper) {
#ifdef G_OS_UNIX
            if (pipe_ends[0] >= 0)
                close(pipe_ends[0]);
#endif
            if (findings) {
                fclose(findings);
            }
            message(d, failure->message);
            done(d, p, NULL, failure->message);
            return;
        }
    }
    struct operation *op = g_new0(struct operation, 1);
#ifdef G_OS_UNIX
    op->manual_fd = pipe_ends[0];
    if (join) {
        op->batch = d->writer->batch;
    } else if (initial) {
        op->batch = d->writer && d->writer->batch ? d->writer->batch : cc_scan_batch_new();
        if (!op->batch) {
            g_free(op);
            message(d, "Cannot reserve another source scan");
            return;
        }
    }
#endif
    op->origin = p ? p->type : view_count;
    op->helper = helper;
    op->inventory = findings;
    if (p && (!strcmp(argv[1], "restore-check") || !strcmp(argv[1], "restore"))) {
        GtkCheckButton *available = g_object_get_data(G_OBJECT(p->box), "available-only");
        GtkCheckButton *owner = g_object_get_data(G_OBJECT(p->box), "local-owner");
        GtkCheckButton *all = g_object_get_data(G_OBJECT(p->box), "all-originals");
        op->all_originals = all && gtk_check_button_get_active(all);
        op->available_only = available && gtk_check_button_get_active(available);
        op->local_owner = owner && gtk_check_button_get_active(owner);
    }
    op->desk = d;
    if (p && (!strcmp(argv[1], "preflight") || !strcmp(argv[1], "execute"))) {
        op->portable_names = p->portable_names;
    }
    if (!strcmp(argv[1], "preflight") || !strcmp(argv[1], "restore-check")) {
        op->target = g_new0(struct cc_review, 1);
        op->target->fd = -1;
        if (p)
            g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    } else if (!strcmp(argv[1], "execute") || !strcmp(argv[1], "restore")) {
        if (p)
            op->target = g_object_steal_data(G_OBJECT(p->box), "checked-target");
        if (!op->target) {
            g_free(op);
            message(d, !strcmp(argv[1], "restore") ? "Check this restore location again"
                                                  : "Check this destination before copying");
            return;
        }
        p = NULL;
    }
    if (p && !strcmp(argv[1], "coverage")) {
        op->coverage = g_new0(struct cc_coverage_page, 1);
        GBytes *saved = g_object_get_data(G_OBJECT(p->box), "coverage-evidence");
        if (saved) {
            op->evidence = g_bytes_ref(saved);
            op->coverage->prior = g_bytes_get_data(saved, NULL);
        }
    }
#ifdef G_OS_UNIX
    if (!strcmp(argv[1], "compare") || !strcmp(argv[1], "capacity")) {
        if (!aggregates) {
            aggregates = g_rc_box_new0(struct aggregate_cache);
            g_mutex_init(&aggregates->lock);
        }
        op->aggregate = g_rc_box_acquire(aggregates);
    }
#endif
    gboolean stats = !strcmp(argv[1], "scope") || op->coverage;
    gboolean folder_probe = p && !strcmp(argv[1], "list");
    gboolean report_preview = p && !strcmp(argv[1], "report") &&
                              argv[2] && argv[3] && !strcmp(argv[3], "preview");
    gboolean placement = !strcmp(argv[1], "impact-mixed") || !strcmp(argv[1], "impact-eligible") ||
                         !strcmp(argv[1], "preview-mixed") || !strcmp(argv[1], "preview-eligible");
#ifdef G_OS_UNIX
    if (p && (loss || report_preview || placement || !strcmp(argv[1], "impact-results") ||
              (p->type == output && !strcmp(argv[1], "plan-details")) ||
              (p->type == compare && !strcmp(argv[1], "compare") && argv[2] &&
               !g_strcmp0(argv[3], "--sets")) ||
              !strcmp(argv[1], "preflight") ||
              !strcmp(argv[1], "impact-move") || !strcmp(argv[1], "impact-remove") ||
              !strcmp(argv[1], "replacement") ||
              (!strcmp(argv[1], "scope") && argv[2] &&
               (!g_strcmp0(argv[3], "--analysis") || !g_strcmp0(argv[3], "--mark")))))
        op->review_reply = g_new0(struct cc_review_reply, 1);
#endif
    gboolean folders = !strcmp(argv[1], "folder-rank") || !strcmp(argv[1], "folder-diff");
    gboolean merged = !strcmp(argv[1], "compare") || !strcmp(argv[1], "capacity");
    gboolean usage_query = !strcmp(argv[1], "usage") || !strcmp(argv[1], "usage-groups");
    gboolean ordered = folders || !strcmp(argv[1], "directory") || !strcmp(argv[1], "search") ||
                       !strcmp(argv[1], "content") || !strcmp(argv[1], "groups") ||
                       !strcmp(argv[1], "pair") || !strcmp(argv[1], "single");
    if ((mutation && strcmp(argv[1], "locate")) || merged || ordered ||
        !strcmp(argv[1], "check-folder") ||
        !strcmp(argv[1], "check-binding") ||
        !strcmp(argv[1], "unverified") || !strcmp(argv[1], "exclusions") ||
        !strcmp(argv[1], "exclusion-impact") ||
        !strcmp(argv[1], "impact") || !strcmp(argv[1], "preflight") ||
        g_str_has_prefix(argv[1], "impact-") || g_str_has_prefix(argv[1], "preview-") ||
        !strcmp(argv[1], "validate") || !strcmp(argv[1], "job-status") ||
        (!observer && !strcmp(argv[1], "source-order")) || !strcmp(argv[1], "locations") ||
        !strcmp(argv[1], "live-path") || !strcmp(argv[1], "hex") ||
        !strcmp(argv[1], "compare-archive") || !strcmp(argv[1], "plan-tree") ||
        !strcmp(argv[1], "plan-details") ||
        decision_query(argv[1]) || !strcmp(argv[1], "coverage") ||
        report_preview || folder_probe || usage_query ||
        !strcmp(argv[1], "review-originals") || !strcmp(argv[1], "scope") ||
        !strcmp(argv[1], "originals") || !strcmp(argv[1], "replacement"))
        g_strlcpy(op->snapshot, d->snapshot, sizeof(op->snapshot));
    op->generation = d->generation;
    op->done = done;
    op->mutation = mutation;
    op->scan_progress_ms = cc_scan_interval(d->scan_progress_ms);
    op->args = g_strdupv((char **)argv);
    op->advance = p && p->type == files && p->advance && !strcmp(argv[1], "add-mixed") &&
                  g_strv_length(op->args) == 6 && !g_hash_table_size(p->marks);
    if (op->advance)
        op->advance_scroll = gtk_adjustment_get_value(
            gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller)));
    op->report = g_strdup(report);
    if (report)
        op->report_root = g_strdup(!strcmp(argv[1], "export") ? argv[2] : d->target);
    gboolean tree;
    if (destination(op, &tree))
        op->roots = cc_source_paths(d);
    if (!mask && p && (p->type == usage || p->type == statistics))
        mask = g_object_get_data(G_OBJECT(p->box), "unsecured-mask");
    if (mask)
        op->mask = g_bytes_ref(mask);
    op->hint = hint != NULL;
    g_weak_ref_init(&op->page, hint ? hint : p ? p->box : NULL);
    GtkWidget *fetching = p && p->header
                              ? g_object_get_data(G_OBJECT(p->header), "fetching-rows")
                              : NULL;
    op->row_fetch = fetching != NULL;
    g_weak_ref_init(&op->rows, fetching);
    if (p && p->box)
        g_object_set_data(G_OBJECT(p->box), "pending-read", op);
    g_mutex_init(&op->mutex);
    atomic_init(&op->cancelled, 0);
    if (report_preview || folder_probe || (p && (placement || decision_query(argv[1])))) {
        /* The popover has its own progress message. Leave the existing
         * listing, cached order and captured selection scope intact. */
        stop_directory(p);
        p->directory_request = op;
    } else if (p && ordered) {
        stop_directory(p);
        /* Move the last order into the worker. A superseded worker releases
         * its private order when it finishes, even if its tab was closed. */
        if (p->type == files && !strcmp(argv[1], "directory") &&
            !g_strcmp0(p->id, p->selection_id) &&
            !g_object_get_data(G_OBJECT(p->header), "fetching-rows") &&
            !g_object_get_data(G_OBJECT(p->header), "advance-target"))
            op->focus = g_strdup(p->selection);
        if (p->type == search && p->reordering && p->selection && *p->selection &&
            !g_object_get_data(G_OBJECT(p->header), "fetching-rows")) {
            op->focus = g_strdup(p->selection);
            op->focus_source = g_strdup(p->selection_id);
        }
        /* A checked order and its presentation mask belong to this exact
         * view. Keep the order immutable across overlapping scroll reads,
         * including a keyboard jump that supersedes a pending prefetch. */
        op->checked_order = p->type == files && !strcmp(argv[1], "directory") &&
                            g_strv_length(op->args) == 11 && *argv[10];
        op->continuation = op->checked_order &&
                           (g_object_get_data(G_OBJECT(p->header), "fetching-rows") ||
                            g_object_get_data(G_OBJECT(p->header), "keyboard-scroll"));
        if (op->continuation) {
            gpointer order = g_object_get_data(G_OBJECT(p->box), "checked-order");
            if (order)
                op->directory = g_rc_box_acquire(order);
        } else {
            g_object_set_data(G_OBJECT(p->box), "checked-order", NULL);
            g_object_set_data(G_OBJECT(p->box), "unsecured-mask", NULL);
            g_object_set_data(G_OBJECT(p->box), "unsecured-time", NULL);
            op->directory = g_object_steal_data(G_OBJECT(p->box), "directory-cache");
        }
        if (!op->directory)
            op->directory = g_rc_box_new0(struct cc_directory_cache);
    } else if (p && (stats || archive_read || usage_query || merged))
        stop_directory(p);
    if (p && (op->directory || stats || archive_read || !strcmp(argv[1], "impact-results") ||
              usage_query || merged)) {
        p->directory_request = op;
        op->timer = g_timeout_add(200, progress_tick, op);
    }
    if (p && !strcmp(argv[1], "exclusion-impact")) {
        char **s = lookup(d, argv[3]);
        if (s)
            op->review_catalog = g_strdup(s[catalog]);
    }
    if (p && (!strcmp(argv[1], "impact-detach") || !strcmp(argv[1], "exclusion-impact") ||
              !strcmp(argv[1], "originals") || !strcmp(argv[1], "review-originals"))) {
        stop_directory(p);
        p->directory_request = op;
    }
    if (observer || (p && op->target)) {
        stop_directory(p);
        p->directory_request = op;
        if (op->target) {
            check_started(p);
            op->timer = g_timeout_add(200, progress_tick, op);
        }
    }
    if (p)
        op->serial = ++p->serial;
    if (mutation) {
        op->attempt = cc_attempt_new(d, op->args);
        d->busy++;
        op->next = d->writer;
        d->writer = op;
        op->token = ++d->job_token;
        if (initial) {
            op->tag = g_strdup_printf("~%u", op->token);
            cc_scan_started(d, op->tag, op->args);
            show(d, scan, op->tag, main_group);
        } else if (refreshing(op))
            refresh_progress(op);
        sync_jobs(d, TRUE);
        if (op->args[2])
            cc_order_event(d, op->args[1], op->args[3], TRUE, 0);
        gtk_spinner_start(GTK_SPINNER(d->activity));
        const char *subject = initial ? argv[5]
                              : !strcmp(argv[1], "execute") || !strcmp(argv[1], "verify-migration")
                                  ? argv[3]
                                  : NULL;
        g_autofree char *status =
            g_strdup_printf("Running    /    %s    %s", argv[1], subject ? subject : "");
        message(d, status);
        op->timer = g_timeout_add(MIN(200u, op->scan_progress_ms), progress_tick, op);
    }
    g_autoptr(GTask) task = g_task_new(NULL, NULL, completed, op);
    g_task_set_task_data(task, op, NULL);
    d->operations = g_slist_prepend(d->operations, op);
    gboolean large = !mutation && !report &&
                     (stats || usage_query || merged || op->review_catalog ||
                      (ordered && strcmp(argv[1], "directory")));
    dispatch(task, large, p && gtk_widget_get_mapped(p->box));
}

void request_locations_hint(struct desk *d, GtkWidget *button)
{
    const char *args[] = {d->cli,
                          "locations",
                          d->project,
                          g_object_get_data(G_OBJECT(button), "uuid"),
                          g_object_get_data(G_OBJECT(button), "path"),
                          "0",
                          "6",
                          "--details",
                          NULL};
    /* A tooltip belongs to the row button. Never supersede a tab request,
     * and let a discarded page take its hint target with it. */
    launch(d, NULL, NULL, args, NULL, button, NULL);
}

void submit(struct desk *d, struct page *p, response_fn done, const char **argv)
{
    launch(d, p, done, argv, NULL, NULL, NULL);
}

void cc_filtered_report(struct desk *d, const char *path, const char **argv, GBytes *mask)
{
#ifdef G_OS_UNIX
    if (d->busy || d->loading || !g_path_is_absolute(path)) {
        message(d, "Wait for the project to load and choose an absolute path for a new report.");
        return;
    }
    launch(d, NULL, changed, argv, path, NULL, mask);
#else
    (void)mask;
    (void)path;
    (void)argv;
    message(d, "Report export requires a supported platform.");
#endif
}

void project_report(struct desk *d, const char *path, const char **argv)
{
    cc_filtered_report(d, path, argv, NULL);
}

void export_report(struct desk *d, const char *path, const char *archive_root, const char *format)
{
    const char *args[] = {d->cli, "export", archive_root, format, NULL};
    project_report(d, path, args);
}

void request(struct desk *d, struct page *p, response_fn done, const char *verb, const char *file,
             ...)
{
    const char *args[24] = {d->cli, verb, file};
    va_list ap;
    va_start(ap, file);
    for (size_t i = 3; i < G_N_ELEMENTS(args) - 1; i++)
        if (!(args[i] = va_arg(ap, const char *)))
            break;
    va_end(ap);
    submit(d, p, done, args);
}
