#include "preview.h"
#include "ccurate/inspection.h"

#define CC_PREVIEW_BYTES (16 * 1024 * 1024)
#define CC_PREVIEW_LOG 8192
/* The helper has its own 18 s alarm. Cover startup and stalled pipes too. */
#define CC_PREVIEW_DEADLINE 22

static void media_text(GtkWidget *panel, const char *text)
{
    GtkWidget *label_widget = caption(panel, "mono", "%s", text);
    gtk_label_set_selectable(GTK_LABEL(label_widget), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(label_widget), 46);
    gtk_label_set_ellipsize(GTK_LABEL(label_widget), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(label_widget), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(label_widget), PANGO_WRAP_WORD_CHAR);
}

void cc_preview_problem(GtkWidget *panel, const char *problem)
{
    caption(panel, "gold", "Preview unavailable");
    media_text(panel, problem);
}

static void media_step(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    p->media_position = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "target"));
    if (p->type == archive) {
        cc_preview_archive(p, FALSE);
        return;
    }
    render(p);
}

static void media_controls(GtkWidget *panel, struct page *p, const char *format, guint at,
                           guint count)
{
    if (count < 2) {
        return;
    }
    gboolean pdf = !strcmp(format, "pdf");
    GtkWidget *nav = row(panel, 6);
    GtkWidget *prev = action(nav, pdf ? "‹ Page" : "−10 s", "border", G_CALLBACK(media_step), p);
    g_object_set_data(G_OBJECT(prev), "target", GUINT_TO_POINTER(at ? at - 1 : 0));
    gtk_widget_set_sensitive(prev, at > 0);
    g_object_set_data(G_OBJECT(prev), "media-back", GINT_TO_POINTER(1));
    if (pdf) {
        caption(nav, "mono", "%u / %u", at + 1, count);
    } else {
        caption(nav, "mono", "%" G_GUINT64_FORMAT " s", (guint64)at * 10);
    }
    GtkWidget *next = action(nav, pdf ? "Page ›" : "+10 s", "border", G_CALLBACK(media_step), p);
    g_object_set_data(G_OBJECT(next), "target", GUINT_TO_POINTER(at + 1));
    gtk_widget_set_sensitive(next, at + 1 < count);
    g_object_set_data(G_OBJECT(next), "media-next", GINT_TO_POINTER(1));
}

/* Only the current panel can accept a decoder reply. The binary tail stays out of
 * the line-oriented command path. All metadata is rendered as selectable text. */
static gboolean media_result(GtkWidget *panel, GBytes *bytes, struct page *p, GError **error)
{
    gsize size = 0;
    const char *buf = g_bytes_get_data(bytes, &size);
    const char *nl = size ? memchr(buf, '\n', MIN(size, 8192)) : NULL;
    if (!nl || memchr(buf, 0, nl - buf)) {
        return FALSE;
    }
    g_autofree char *header = g_strndup(buf, nl - buf);
    g_auto(GStrv) parts = g_strsplit(header, "\t", -1);
    guint64 at, count;
    if (g_strv_length(parts) != 5 || strcmp(parts[0], "CCPV1") ||
        !g_ascii_string_to_unsigned(parts[2], 10, 0, G_MAXINT, &at, NULL) ||
        !g_ascii_string_to_unsigned(parts[3], 10, 1, G_MAXINT, &count, NULL) ||
        at >= count || at != p->media_position) {
        return FALSE;
    }
    gsize offset = nl - buf + 1;
    /* CCPV1 always returns a bounded PNG, whatever the original format.
     * Reject a mismatched helper reply before invoking the GTK decoder. */
    if (size - offset < 24 || memcmp(buf + offset, "\211PNG\r\n\032\n\0\0\0\rIHDR", 16)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Missing PNG header");
        return FALSE;
    }
    guint32 dimensions[2];
    memcpy(dimensions, buf + offset + 16, sizeof(dimensions));
    guint32 w = GUINT32_FROM_BE(dimensions[0]), h = GUINT32_FROM_BE(dimensions[1]);
    if (!w || !h || w > 1024 || h > 1024) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "Invalid preview dimensions %u × %u px", w, h);
        return FALSE;
    }
    g_autoptr(GBytes) image = g_bytes_new_from_bytes(bytes, offset, size - offset);
    g_autoptr(GdkTexture) texture = gdk_texture_new_from_bytes(image, error);
    if (!texture)
        return FALSE;
    media_controls(panel, p, parts[1], at, count);
    if (strcmp(parts[1], "audio")) {
        GtkWidget *picture = put(panel, gtk_picture_new(), NULL);
        gtk_widget_set_size_request(picture, 200, 150);
        gtk_picture_set_paintable(GTK_PICTURE(picture), GDK_PAINTABLE(texture));
    }
    gsize length = 0;
    g_autofree guchar *raw = g_base64_decode(parts[4], &length);
    if (length && length <= 4096) {
        g_autofree char *facts = g_utf8_make_valid((char *)raw, length);
        media_text(panel, g_strchomp(facts));
    }
    return TRUE;
}

/* Drain stdout and stderr independently. A noisy decoder must neither block
 * behind a full pipe nor turn a failed preview into an unbounded allocation.
 * Only the panel that still owns this process may receive the result. */
struct preview_request {
    GWeakRef panel;
    GWeakRef tab;
    GSubprocess *child;
    GApplication *application;
    GCancellable *io;
    guint deadline;
    gint64 started;
    GByteArray *output;
    GString *diagnostics;
    char *context;
    GError *problem;
    unsigned pending;
    gboolean truncated;
};

static void display_reply(GtkWidget *panel, struct preview_request *r)
{
    /* Undo retains closed tabs and GtkExpander unparents its collapsed
     * content. Both can finish a verified preview without reopening files.
     * Require the exact tab, panel, container and decoder. */
    g_autoptr(GtkWidget) tab = g_weak_ref_get(&r->tab);
    struct page *p = tab ? g_object_get_data(G_OBJECT(tab), "page") : NULL;
    if (!p || g_object_get_data(G_OBJECT(tab), "preview-panel") != panel ||
        g_object_get_data(G_OBJECT(panel), "decoder") != r->child)
        return;
    if (p->type == archive) {
        GtkWidget *area = gtk_widget_get_parent(panel);
        if (!area || g_object_get_data(G_OBJECT(tab), "archive-preview") != area)
            return;
    } else if (!gtk_widget_is_ancestor(panel, tab))
        return;
    clear_box(panel);
    guint received = r->output->len;
    g_autoptr(GString) text = g_string_new(NULL);
    if (r->problem)
        g_string_append_printf(text, "Preview I/O    %s", r->problem->message);
    else if (g_subprocess_get_successful(r->child)) {
        g_autoptr(GError) error = NULL;
        g_autoptr(GBytes) bytes = g_byte_array_free_to_bytes(g_steal_pointer(&r->output));
        if (media_result(panel, bytes, p, &error))
            return;
        g_string_append_printf(text, "Invalid CCPV1 reply (%zu bytes)    %s",
                               g_bytes_get_size(bytes),
                               error ? error->message : "Invalid header or page index");
    } else if (g_subprocess_get_if_signaled(r->child)) {
        int sig = g_subprocess_get_term_sig(r->child);
        g_string_append_printf(text, "Decoder signal    %d (%s)", sig, g_strsignal(sig));
    } else {
        g_string_append_printf(text, "Decoder exit    %d", g_subprocess_get_exit_status(r->child));
    }
    if (r->diagnostics->len) {
        g_autofree char *safe = g_utf8_make_valid(r->diagnostics->str, r->diagnostics->len);
        g_string_append_printf(text, "\n%s%s", r->truncated ? "[stderr tail]\n" : "",
                               g_strchomp(safe));
    }
    g_string_append_printf(text, "\nElapsed    %.2f s    /    Reply    %u bytes",
                           (g_get_monotonic_time() - r->started) / 1000000.,
                           received);
    g_string_append_printf(text, "\n%s", r->context);
    cc_preview_problem(panel, text->str);
    if (p->media_position)
        action(panel, "Return to start", "border", G_CALLBACK(media_step), p);
}

static gboolean preview_expired(gpointer data)
{
    struct preview_request *r = data;
    r->deadline = 0;
    if (!r->problem)
        r->problem = g_error_new(G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                                 "No complete reply within %d seconds (%s)",
                                 CC_PREVIEW_DEADLINE,
                                 g_object_get_data(G_OBJECT(r->child), "finished")
                                     ? "waiting for output pipes" : "waiting for decoder");
    if (!g_object_get_data(G_OBJECT(r->child), "finished"))
        g_subprocess_force_exit(r->child);
    g_cancellable_cancel(r->io);
    return G_SOURCE_REMOVE;
}

static void preview_done(struct preview_request *r, GError *error)
{
    if (error) {
        if (!r->problem)
            r->problem = error;
        else
            g_error_free(error);
        if (!g_object_get_data(G_OBJECT(r->child), "finished"))
            g_subprocess_force_exit(r->child);
    }
    if (--r->pending)
        return;
    g_clear_handle_id(&r->deadline, g_source_remove);
    g_autoptr(GtkWidget) panel = g_weak_ref_get(&r->panel);
    if (panel) {
        display_reply(panel, r);
        if (g_object_get_data(G_OBJECT(panel), "decoder") == r->child)
            g_object_set_data(G_OBJECT(panel), "decoder", NULL);
    }
    g_weak_ref_clear(&r->panel);
    g_weak_ref_clear(&r->tab);
    g_clear_object(&r->io);
    g_clear_object(&r->child);
    g_clear_pointer(&r->output, g_byte_array_unref);
    g_string_free(r->diagnostics, TRUE);
    g_clear_error(&r->problem);
    g_free(r->context);
    if (r->application)
        g_application_release(r->application);
    g_free(r);
}

static void preview_exited(GObject *source, GAsyncResult *result, gpointer data)
{
    GError *error = NULL;
    if (g_subprocess_wait_finish(G_SUBPROCESS(source), result, &error))
        g_object_set_data(source, "finished", GINT_TO_POINTER(1));
    preview_done(data, error);
}

static void preview_read(GObject *source, GAsyncResult *result, gpointer data)
{
    struct preview_request *r = data;
    GInputStream *stream = G_INPUT_STREAM(source);
    GError *error = NULL;
    g_autoptr(GBytes) chunk = g_input_stream_read_bytes_finish(stream, result, &error);
    if (!chunk || !g_bytes_get_size(chunk)) {
        preview_done(r, error);
        return;
    }
    gsize n;
    const guint8 *bytes = g_bytes_get_data(chunk, &n);
    if (stream == g_subprocess_get_stderr_pipe(r->child)) {
        GString *log = r->diagnostics;
        g_string_append_len(log, (const char *)bytes, n);
        if (log->len > CC_PREVIEW_LOG) {
            g_string_erase(log, 0, log->len - CC_PREVIEW_LOG);
            r->truncated = TRUE;
        }
    } else {
        if (n > CC_PREVIEW_BYTES - r->output->len) {
            preview_done(r, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                                "CCPV1 reply exceeds 16 MiB"));
            return;
        }
        g_byte_array_append(r->output, bytes, n);
    }
    g_input_stream_read_bytes_async(stream, 65536, G_PRIORITY_DEFAULT, r->io, preview_read, r);
}

static void release_preview(gpointer data)
{
    GSubprocess *child = data;
    if (!g_object_get_data(G_OBJECT(child), "finished"))
        g_subprocess_force_exit(child);
    /* Pipes can remain open even after the helper exited. A superseded
     * request must release its application hold without waiting for the alarm. */
    g_cancellable_cancel(g_object_get_data(G_OBJECT(child), "preview-io"));
    g_object_unref(child);
}

void cc_load_preview(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *panel = g_object_get_data(G_OBJECT(p->box), "preview-panel");
    g_object_set_data(G_OBJECT(panel), "decoder", NULL);
    clear_box(panel);
    const char *path = d->inspection_reply ? d->inspection_reply->live_path : NULL;
    if (error || !path || !g_path_is_absolute(path)) {
        g_autofree char *selected = cc_display_path(p->selection ? p->selection : "");
        g_autofree char *why = g_strdup_printf(
            "%s\nSource    %s\nFile    %s",
            error ? error : "Live file check returned no absolute path",
            p->path ? p->path : "", selected);
        cc_preview_problem(panel, why);
        return;
    }
    g_autofree char *folder = g_path_get_dirname(d->cli);
#ifdef G_OS_WIN32
    g_autofree char *media = g_build_filename(folder, "ccurate-media.exe", NULL);
#else
    g_autofree char *media = g_build_filename(folder, "ccurate-media", NULL);
#endif
    g_autofree char *file = cc_display_path(path);
    g_autofree char *helper = cc_display_path(media);
    g_autofree char *context = g_strdup_printf(
        "File    %s\nHelper    %s\nPage or frame index    %u", file, helper, p->media_position);
    g_autofree char *position = g_strdup_printf("%u", p->media_position);
    g_autoptr(GError) problem = NULL;
    GSubprocess *child =
        g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE,
                         &problem, media, "inspect", path, position, NULL);
    if (!child) {
        g_autofree char *reason = g_strdup_printf("Cannot start decoder    %s\n%s",
                                                  problem->message, context);
        cc_preview_problem(panel, reason);
        return;
    }
    caption(panel, "sub", "Reading preview…");
    struct preview_request *r = g_new0(struct preview_request, 1);
    g_weak_ref_init(&r->panel, G_OBJECT(panel));
    g_weak_ref_init(&r->tab, G_OBJECT(p->box));
    r->application = g_application_get_default();
    if (r->application)
        g_application_hold(r->application);
    r->child = child;
    r->output = g_byte_array_new();
    r->diagnostics = g_string_new(NULL);
    r->context = g_steal_pointer(&context);
    r->pending = 3;
    r->started = g_get_monotonic_time();
    r->io = g_cancellable_new();
    g_object_set_data_full(G_OBJECT(child), "preview-io", g_object_ref(r->io), g_object_unref);
    g_object_set_data_full(G_OBJECT(panel), "decoder", g_object_ref(child), release_preview);
    r->deadline = g_timeout_add_seconds(CC_PREVIEW_DEADLINE, preview_expired, r);
    g_subprocess_wait_async(child, r->io, preview_exited, r);
    g_input_stream_read_bytes_async(g_subprocess_get_stdout_pipe(child), 65536, G_PRIORITY_DEFAULT,
                                    r->io, preview_read, r);
    g_input_stream_read_bytes_async(g_subprocess_get_stderr_pipe(child), CC_PREVIEW_LOG,
                                    G_PRIORITY_DEFAULT, r->io, preview_read, r);
}
