#include "ccurate/project.h"
#include "ui.h"
#include <fcntl.h>
#include <glib/gstdio.h>
#include <string.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#endif

struct operation {
    struct desk *desk;
    response_fn done;
    GWeakRef page;
    guint serial, generation;
    char **args, *text, *error;
    gboolean mutation;
    GSubprocess *helper;
    atomic_int cancelled;
    FILE *report;
    char snapshot[65];
    struct cc_review *target;
    GMutex mutex;
    char *progress;
    guint timer;
};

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

void stop_writer(struct desk *d)
{
    struct operation *op = d->writer;
    if (!op)
        return;
    atomic_store(&op->cancelled, 1);
#ifdef G_OS_UNIX
    if (op->helper)
        g_subprocess_send_signal(op->helper, SIGINT);
#endif
}

static void record_progress(void *data, const char *line)
{
    struct operation *op = data;
    g_mutex_lock(&op->mutex);
    g_free(op->progress);
    op->progress = g_strdup(line);
    g_mutex_unlock(&op->mutex);
}

static gboolean progress_tick(gpointer data)
{
    struct operation *op = data;
    g_mutex_lock(&op->mutex);
    g_autofree char *line = g_steal_pointer(&op->progress);
    g_mutex_unlock(&op->mutex);
    if (line && op->generation == op->desk->generation)
        message(op->desk, g_strchomp(line));
    return G_SOURCE_CONTINUE;
}

static void completed(GObject *source, GAsyncResult *result, gpointer data)
{
    struct operation *op = data;
    struct desk *d = op->desk;
    g_autoptr(GObject) widget = g_weak_ref_get(&op->page);
    struct page *p = widget ? g_object_get_data(widget, "page") : NULL;
    g_auto(GStrv) lines = NULL;
    (void)source;
    (void)g_task_propagate_boolean(G_TASK(result), NULL);
    if (op->mutation) {
        g_source_remove(op->timer);
        d->busy--;
        d->writer = NULL;
        gtk_spinner_stop(GTK_SPINNER(d->activity));
    }
    if (d->generation == op->generation && (!op->serial || (p && p->serial == op->serial))) {
        const char *text = op->text ? op->text : "";
        lines = g_strsplit(text, "\n", -1);
        if (!strcmp(op->args[1], "export")) {
            if (op->error) {
                g_autofree char *notice =
                    g_strdup_printf("Incomplete report    /    %s", op->error);
                message(d, notice);
            } else
                message(d, "Archive report exported");
        } else if (op->error)
            message(d, op->error);
        else if (op->mutation && !op->helper)
            message(d, *text ? text : "Project updated");
        if (p && !op->error && !strcmp(op->args[1], "preflight"))
            g_object_set_data_full(widget, "checked-target", g_steal_pointer(&op->target),
                                   release_review);
        op->done(d, p, lines, op->error);
    }
    release_review(op->target);
    g_weak_ref_clear(&op->page);
    g_clear_object(&op->helper);
    g_mutex_clear(&op->mutex);
    g_free(op->progress);
    g_free(op->text);
    g_free(op->error);
    g_strfreev(op->args);
    g_free(op);
}

static void process_job(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    (void)cancel;
    struct operation *op = data;
    if (op->helper) {
        g_autoptr(GError) error = NULL;
        g_autofree char *diagnostic = NULL;
        if (!g_subprocess_communicate_utf8(op->helper, NULL, NULL, &op->text, &diagnostic, &error))
            op->error = g_strdup(error->message);
        else if (!g_subprocess_get_successful(op->helper))
            op->error =
                g_strdup(diagnostic && *diagnostic ? diagnostic : "Analysis could not finish");
    } else {
#ifdef G_OS_UNIX
        struct cc_error err = {0};
        size_t length = 0;
        char *buffer = NULL;
        FILE *out = op->report ? op->report : open_memstream(&buffer, &length);
        if (out) {
            struct cc_job job = {.target = op->target,
                                 .output = out,
                                 .expected = op->snapshot,
                                 .progress = record_progress,
                                 .context = op,
                                 .cancel = &op->cancelled};
            /* A restored workspace can open three views of the same data.
             * Serialize only aggregate work, never GUI or file navigation. */
            static GMutex compare_lock;
            static struct cc_compare_cache last;
            if (!strcmp(op->args[1], "compare") || !strcmp(op->args[1], "capacity")) {
                g_mutex_lock(&compare_lock);
                job.comparisons = &last;
            }
            int rc = cc_run(&job, g_strv_length(op->args), op->args, &err);
            if (job.comparisons)
                g_mutex_unlock(&compare_lock);
            if (fclose(out))
                rc = cc_fail(&err, "Cannot finish writing results");
            if (rc)
                op->error = g_utf8_make_valid(*err.message ? err.message : "Operation failed", -1);
            if (buffer) {
                op->text = g_strndup(buffer, length);
                free(buffer);
            }
        } else
            op->error = g_strdup("Cannot allocate the result buffer");
#else
        op->error =
            g_strdup("Native file operations are not available in this desktop test build.");
#endif
    }
    g_task_return_boolean(task, TRUE);
}

static void launch(struct desk *d, struct page *p, response_fn done, const char **argv,
                   FILE *report)
{
    bool manual = !strcmp(argv[1], "quality") || !strcmp(argv[1], "similarity");
    gboolean mutation =
        done == changed || manual || !strcmp(argv[1], "restore") || !strcmp(argv[1], "layout-save");
    if (mutation && d->busy) {
        if (report)
            fclose(report);
        message(d, "A project change is in progress. Try again when it finishes.");
        return;
    }
    GSubprocess *helper = NULL;
    if (manual) {
        g_autofree char *dir = g_path_get_dirname(d->cli);
        g_autofree char *path = g_build_filename(dir, "ccurate-media", NULL);
        g_autoptr(GError) failure = NULL;
        helper = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE,
                                  &failure, path, argv[1], argv[2], argv[3], argv[4], NULL);
        if (!helper) {
            message(d, failure->message);
            done(d, p, NULL, failure->message);
            return;
        }
    }
    struct operation *op = g_new0(struct operation, 1);
    op->helper = helper;
    op->desk = d;
    if (!strcmp(argv[1], "preflight")) {
        op->target = g_new0(struct cc_review, 1);
        op->target->fd = -1;
        if (p)
            g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    } else if (!strcmp(argv[1], "execute")) {
        if (p)
            op->target = g_object_steal_data(G_OBJECT(p->box), "checked-target");
        if (!op->target) {
            g_free(op);
            message(d, "Check this destination before copying");
            return;
        }
        p = NULL;
    }
    if ((mutation && strcmp(argv[1], "locate")) || !strcmp(argv[1], "compare") ||
        !strcmp(argv[1], "capacity") || !strcmp(argv[1], "impact") || !strcmp(argv[1], "preflight"))
        g_strlcpy(op->snapshot, d->snapshot, sizeof(op->snapshot));
    op->generation = d->generation;
    op->done = done;
    op->mutation = mutation;
    op->args = g_strdupv((char **)argv);
    op->report = report;
    g_weak_ref_init(&op->page, p ? p->box : NULL);
    g_mutex_init(&op->mutex);
    atomic_init(&op->cancelled, 0);
    if (p)
        op->serial = ++p->serial;
    if (mutation) {
        d->busy++;
        d->writer = op;
        gtk_spinner_start(GTK_SPINNER(d->activity));
        g_autofree char *status = g_strdup_printf("Running   /   %s …", argv[1]);
        message(d, status);
        op->timer = g_timeout_add(200, progress_tick, op);
    }
    g_autoptr(GTask) task = g_task_new(NULL, NULL, completed, op);
    g_task_set_task_data(task, op, NULL);
    g_task_run_in_thread(task, process_job);
}

void submit(struct desk *d, struct page *p, response_fn done, const char **argv)
{
    launch(d, p, done, argv, NULL);
}

void export_report(struct desk *d, const char *path, const char *archive_root, const char *format)
{
#ifdef G_OS_UNIX
    if (d->busy || !*archive_root || !g_path_is_absolute(path)) {
        message(d, "Choose the archive and a new report file first.");
        return;
    }
    g_autofree char *selected = cc_canonical(path);
    g_autofree char *archive_path = realpath(archive_root, NULL);
    if (!selected || !archive_path || cc_under(archive_path, selected)) {
        message(d, "Select a report location outside the archive.");
        return;
    }
    int fd = g_open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    FILE *out = fd < 0 ? NULL : fdopen(fd, "wb");
    if (!out) {
        if (fd >= 0)
            close(fd);
        message(d, "Cannot create a new report here. Choose a writable, unused path.");
        return;
    }
    const char *args[] = {d->cli, "export", archive_root, format, NULL};
    launch(d, NULL, changed, args, out);
#else
    (void)path;
    (void)archive_root;
    (void)format;
    message(d, "Report export requires a supported platform.");
#endif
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
