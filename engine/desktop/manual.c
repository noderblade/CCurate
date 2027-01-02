#include "manual_pause.h"
#include "marks.h"
#include "row_window.h"
#include "ui.h"
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#endif

static const char *setting(GPtrArray *pairs, const char *key)
{
    guint first = pairs->len && !strcmp(g_ptr_array_index(pairs, 0), "--kind") ? 2 : 0;
    if (pairs->len >= first + 2 && !strcmp(g_ptr_array_index(pairs, first), key))
        return g_ptr_array_index(pairs, first + 1);
    return NULL;
}

/* The tab retains the precise review request. A result stream is private to
 * one run. Neither paging nor dismissal can submit a new analysis job. */
struct manual {
    struct page *p;
    GtkWidget *checks, *summary, *results, *controls, *pending, *marked;
    GtkWidget *filter, *paused, *back, *live, *input, *inspect;
    GtkWidget *options, *quality[4], *depth;
    gboolean restored;
    GCancellable *reading;
    GPtrArray *pairs;
    struct cc_scratch paused_scope;
    char *tool, *token, *snapshot;
    char *state_path, *checkpoint;
    long committed;
    GKeyFile *dismissed;
};

static void clear_pairs(struct manual *m)
{
    g_clear_pointer(&m->pairs, g_ptr_array_unref);
    cc_scratch_clear(&m->paused_scope);
}

static void release(gpointer data)
{
    struct manual *m = data;
    clear_pairs(m);
    if (m->reading) {
        g_cancellable_cancel(m->reading);
        g_clear_object(&m->reading);
    }
    g_free(m->tool);
    g_free(m->token);
    g_free(m->snapshot);
    g_free(m->state_path);
    g_free(m->checkpoint);
    g_key_file_unref(m->dismissed);
    g_free(m);
}

static struct manual *panel(struct page *p)
{
    return p ? g_object_get_data(G_OBJECT(p->box), "manual") : NULL;
}

static void inspect(GtkWidget *button, gpointer data)
{
    struct manual *m = data;
    struct desk *d = m->p->desk;
    if (g_strcmp0(m->snapshot, d->snapshot)) {
        message(d, "Sources changed. Review the current scope first.");
        return;
    }
    replace(&d->selected_id, g_object_get_data(G_OBJECT(button), "source"));
    replace(&d->selected, g_object_get_data(G_OBJECT(button), "path"));
    show_preview(d, TRUE);
}

static void link_file(struct manual *m, GtkWidget *box, const char *id, const char *path)
{
    char **s = lookup(m->p->desk, id);
    if (!s) {
        caption(box, "gold", "Source unavailable");
        return;
    }
    g_autofree char *name = g_filename_display_name(path);
    g_strdelimit(name, "\n\r\t", ' ');
    g_autofree char *title = g_strdup_printf("%s    /    %s", s[label], name);
    GtkWidget *button = action(box, title, "link", G_CALLBACK(inspect), m);
    g_object_set_data_full(G_OBJECT(button), "source", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(button), "path", g_strdup(path), g_free);
}

static void toggle_dismiss(GtkWidget *button, gpointer data)
{
    struct manual *m = data;
    const char *key = g_object_get_data(G_OBJECT(button), "key");
    GtkWidget *body = g_object_get_data(G_OBJECT(button), "body");
    gboolean was = g_key_file_has_key(m->dismissed, "dismissed", key, NULL);
    if (was) {
        g_key_file_remove_key(m->dismissed, "dismissed", key, NULL);
    } else {
        g_key_file_set_boolean(m->dismissed, "dismissed", key, TRUE);
    }
    gtk_button_set_label(GTK_BUTTON(button), was ? "Dismiss" : "Restore");
    gtk_widget_set_opacity(body, was ? 1 : .45);
    g_autofree char *dir = g_path_get_dirname(m->state_path);
    if (g_mkdir_with_parents(dir, 0700) ||
        !g_key_file_save_to_file(m->dismissed, m->state_path, NULL)) {
        message(m->p->desk,
                "Dismissal applies to this session only. Cannot save review preferences.");
    }
}

static gboolean present(struct manual *m, GtkWidget *batch, const char *line)
{
    g_auto(GStrv) entry = fields(line, 4);
    if (!entry) {
        return FALSE;
    }
    gboolean pair = !strcmp(entry[0], "candidate");
    gboolean skipped = !strcmp(entry[0], "skipped");
    if ((!pair && !skipped && strcmp(entry[0], "review")) || (pair && (!entry[4] || !entry[5]))) {
        return FALSE;
    }
    GtkWidget *line_box = row(batch, 10);
    GtkWidget *body = stretch(column(line_box, 2));
    link_file(m, body, entry[pair ? 4 : 3], entry[1]);
    if (pair) {
        link_file(m, body, entry[5], entry[2]);
    }
    caption(body, skipped ? "gold" : "sub", "%s%s", skipped ? "Skipped    /    " : "",
            entry[pair ? 3 : 2]);
    /* Only a digest of a publication-bound finding is saved. No past file
     * attributes, absolute paths or candidate content persist here. */
    g_autoptr(GChecksum) sum = g_checksum_new(G_CHECKSUM_SHA256);
    g_checksum_update(sum, (const guchar *)m->token, -1);
    for (guint i = 0; i <= (guint)pair; ++i) {
        char **s = lookup(m->p->desk, entry[pair ? 4 + i : 3]);
        if (!s || g_strv_length(s) <= publication_token) {
            return FALSE;
        }
        g_checksum_update(sum, (const guchar *)s[publication_token], -1);
    }
    g_checksum_update(sum, (const guchar *)line, -1);
    const char *key = g_checksum_get_string(sum);
    gboolean was = g_key_file_has_key(m->dismissed, "dismissed", key, NULL);
    GtkWidget *toggle =
        action(line_box, was ? "Restore" : "Dismiss", "border", G_CALLBACK(toggle_dismiss), m);
    g_object_set_data_full(G_OBJECT(toggle), "key", g_strdup(key), g_free);
    g_object_set_data(G_OBJECT(toggle), "body", body);
    if (was) {
        gtk_widget_set_opacity(body, .45);
    }
    return TRUE;
}

/* One bookmark per batch lets the inspector seek both ways through the
 * completed findings without retaining the widgets or re-running a tool. */
enum { finding_batch = 24 };

static void read_findings(struct page *p, GtkWidget *list, guint64 offset)
{
    struct manual *m = panel(p);
    FILE *file = g_object_get_data(G_OBJECT(p->box), "inventory");
    GtkWidget *batch = column(NULL, 6);
    GArray *bookmarks;
    if (list) {
        bookmarks = g_object_get_data(G_OBJECT(list), "bookmarks");
    } else {
        long first = 0;
        bookmarks = g_array_new(FALSE, FALSE, sizeof(long));
        g_array_append_val(bookmarks, first);
        g_object_set_data_full(G_OBJECT(batch), "bookmarks", bookmarks,
                               (GDestroyNotify)g_array_unref);
    }
    guint64 index = offset / finding_batch;
    gboolean ok = !g_strcmp0(m->snapshot, p->desk->snapshot) && file &&
                  !(offset % finding_batch) && index < bookmarks->len &&
                  !fseek(file, g_array_index(bookmarks, long, index), SEEK_SET);
    gchar part[4096];
    g_autoptr(GString) line = g_string_new(NULL);
    guint count = 0;
    gboolean more = FALSE;
    while (ok) {
        long pos = ftell(file);
        g_string_truncate(line, 0);
        while (fgets(part, sizeof(part), file)) {
            g_string_append(line, part);
            if (line->len && line->str[line->len - 1] == '\n')
                break;
        }
        if (!line->len || line->str[line->len - 1] != '\n') {
            ok = !ferror(file) && !line->len;
            break;
        }
        if (g_str_has_prefix(line->str, "checkpoint\t") ||
            g_str_has_prefix(line->str, "examined\t") ||
            g_str_has_prefix(line->str, "incomplete\t"))
            break;
        if (count == finding_batch) {
            ok = pos >= 0;
            more = TRUE;
            if (index + 1 == bookmarks->len)
                g_array_append_val(bookmarks, pos);
            break;
        }
        g_string_truncate(line, line->len - 1);
        ok = present(m, batch, line->str);
        ++count;
    }
    if (!ok) {
        const char *why = "Incomplete results or changed scope. Review the current selection.";
        g_object_unref(g_object_ref_sink(batch));
        if (list)
            cc_rows_problem(list, why);
        else
            caption(m->results, "gold", "%s", why);
    } else if (list) {
        cc_rows_extend(list, batch, offset, count, more);
    } else {
        if (count)
            cc_file_scroll(p->scroller);
        cc_rows_stream(p, m->results, batch, count, more, read_findings);
    }
}

static void review_scope(struct manual *m);

#ifdef G_OS_UNIX
struct paused_request {
    GWeakRef page;
    guint serial;
    char *tool, *snapshot, *path;
};

static void free_request(gpointer data)
{
    struct paused_request *req = data;
    g_weak_ref_clear(&req->page);
    g_free(req->tool);
    g_free(req->snapshot);
    g_free(req->path);
    g_free(req);
}

static void load_prefix(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    struct paused_request *req = data;
    struct cc_paused_review *saved = cc_pause_open(req->path, req->snapshot, cancel);
    g_task_return_pointer(task, saved, cc_pause_free);
}

/* The scope is immutable during review. Flatten selections and exclusions
 * into one scrollable list. A run of adjacent paths needs just one range. */
enum saved_kind { saved_paths, saved_query, saved_exclusions };
struct saved_range {
    guint first, count, field;
    enum saved_kind kind;
};

static guint saved_batch(struct manual *m, GtkWidget *batch, GArray *ranges, guint64 first)
{
    struct page *p = m->p;
    const struct saved_range *r = (const struct saved_range *)ranges->data;
    guint low = 0, high = ranges->len;
    while (low + 1 < high) {
        guint mid = low + (high - low) / 2;
        if (r[mid].first <= first)
            low = mid;
        else
            high = mid;
    }
    guint count = 0;
    while (low < ranges->len && count < 32) {
        const struct saved_range *span = &r[low];
        guint at = first + count - span->first;
        guint index = span->field + at * (span->kind == saved_paths ? 2 : 1);
        char *raw = g_ptr_array_index(m->pairs, index);
        if (span->kind == saved_paths) {
            char **s = lookup(p->desk, raw);
            g_autofree char *path = cc_display_path(g_ptr_array_index(m->pairs, index + 1));
            caption(batch, "sub", "%s    /    %s", s ? s[label] : "Unavailable",
                    *path ? path : "Entire source");
        } else {
            GtkWidget *box = column(batch, 3);
            if (!at) {
                if (span->kind == saved_exclusions)
                    caption(box, "sub", "Excluded paths    %u", span->count);
                else
                    caption(box, "sub", "Marked matches");
            }
            g_autofree char *prefix = strlen(raw) > 4096 ? g_strndup(raw, 4096) : NULL;
            g_autofree char *value = cc_display_path(prefix ? prefix : raw);
            caption(box, "sub", "%s%s", value, prefix ? "…" : "");
        }
        ++count;
        if (at + 1 == span->count)
            ++low;
    }
    return count;
}

static void saved_rows(struct page *p, GtkWidget *list, guint64 first)
{
    GArray *ranges = g_object_get_data(G_OBJECT(list), "scope-ranges");
    GtkWidget *batch = column(NULL, 3);
    guint count = saved_batch(panel(p), batch, ranges, first);
    cc_rows_update(list, batch, first, count);
}

static void show_saved_scope(struct manual *m)
{
    clear_box(m->results);
    cc_panel_scroll(m->p->scroller);
    guint start = !strcmp(g_ptr_array_index(m->pairs, 0), "--kind") ? 2 : 0;
    const char *filter = start ? g_ptr_array_index(m->pairs, 1) : "all";
    if (setting(m->pairs, "--checks") || setting(m->pairs, "--samples"))
        start += 2;
    g_autoptr(GArray) ranges = g_array_new(FALSE, FALSE, sizeof(struct saved_range));
    guint rows = 0, selections = 0;
    for (guint i = start; i + 1 < m->pairs->len; i += 2) {
        ++selections;
        if (strcmp(g_ptr_array_index(m->pairs, i), "--matches")) {
            struct saved_range *last = ranges->len ?
                &g_array_index(ranges, struct saved_range, ranges->len - 1) : NULL;
            if (last && last->kind == saved_paths) {
                ++last->count;
            } else {
                struct saved_range span = {rows, 1, i, saved_paths};
                g_array_append_val(ranges, span);
            }
            ++rows;
            continue;
        }
        guint n = (guint)g_ascii_strtoull(g_ptr_array_index(m->pairs, i + 1), NULL, 10);
        char **args = (char **)m->pairs->pdata + i + 2;
        guint64 omitted = 0;
        guint prefix = 0;
        if (n >= 4 && !strcmp(args[0], "--except") &&
            g_ascii_string_to_unsigned(args[1], 10, 1, n - 3, &omitted, NULL))
            prefix = (guint)omitted + 2;
        struct saved_range query = {rows, n - prefix, i + 2 + prefix, saved_query};
        g_array_append_val(ranges, query);
        rows += query.count;
        if (prefix) {
            struct saved_range excluded = {rows, (guint)omitted, i + 4, saved_exclusions};
            g_array_append_val(ranges, excluded);
            rows += excluded.count;
        }
        i += n;
    }
    caption(m->results, "strong", "Paused scope    %u selections    /    type filter    %s",
            selections, filter);
    if (!ranges->len)
        return;
    cc_file_scroll(m->p->scroller);
    GtkWidget *list = column(NULL, 3);
    guint count = saved_batch(m, list, ranges, 0);
    g_object_set_data_full(G_OBJECT(list), "scope-ranges", g_steal_pointer(&ranges),
                           (GDestroyNotify)g_array_unref);
    cc_rows_aux(m->p, m->results, list, rows, 0, count, saved_rows);
}

static void close_prefix(gpointer data)
{
    fclose(data);
}

static void prefix_loaded(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    (void)data;
    GTask *task = G_TASK(result);
    struct paused_request *req = g_task_get_task_data(task);
    g_autoptr(GObject) widget = g_weak_ref_get(&req->page);
    struct page *p = widget ? g_object_get_data(widget, "page") : NULL;
    struct manual *m = panel(p);
    if (!m || p->serial != req->serial || m->reading != g_task_get_cancellable(task)) {
        return;
    }
    g_clear_object(&m->reading);
    cc_manual_busy(p, p->desk->busy != 0);
    clear_box(m->summary);
    if (p->desk->busy || p->desk->loading || g_strcmp0(p->desk->snapshot, req->snapshot)) {
        caption(m->summary, "gold", "Project is busy or changed. Review the current scope again.");
        return;
    }
    struct cc_paused_review *saved = g_task_propagate_pointer(task, NULL);
    if (!saved) {
        caption(m->summary, "gold",
                "Paused review changed or is incomplete. Start a fresh review.");
        return;
    }
    clear_pairs(m);
    m->pairs = g_ptr_array_ref(saved->pairs);
    m->paused_scope = saved->scope;
    saved->scope = (struct cc_scratch){0};
    replace(&m->tool, req->tool);
    replace(&m->checkpoint, saved->checkpoint);
    m->committed = saved->committed;
    g_object_set_data_full(widget, "inventory", g_steal_pointer(&saved->prefix), close_prefix);
    cc_pause_free(saved);
    m->restored = TRUE;
    cc_manual_busy(p, FALSE);
    show_saved_scope(m);
    review_scope(m);
}

static void unfreeze(GtkWidget *button, gpointer data)
{
    (void)button;
    struct manual *m = data;
    stop_directory(m->p);
    ++m->p->serial;
    if (m->reading) {
        g_cancellable_cancel(m->reading);
        g_clear_object(&m->reading);
    }
    m->restored = FALSE;
    clear_pairs(m);
    g_clear_pointer(&m->checkpoint, g_free);
    g_clear_pointer(&m->token, g_free);
    g_object_set_data(G_OBJECT(m->p->box), "inventory", NULL);
    g_object_set_data(G_OBJECT(m->p->box), "manual-scope-fd", NULL);
    clear_box(m->summary);
    clear_box(m->results);
    cc_panel_scroll(m->p->scroller);
    cc_manual_busy(m->p, m->p->desk->busy != 0);
}

static void pause_controls(struct manual *m);

static void read_paused(GtkWidget *button, gpointer data)
{
    struct manual *m = data;
    struct page *p = m->p;
    struct desk *d = p->desk;
    if (d->busy || d->loading || m->reading) {
        message(d, "Wait for the current operation. No analysis was queued.");
        return;
    }
    const char *tool = g_object_get_data(G_OBJECT(button), "tool");
    struct paused_request *req = g_new0(struct paused_request, 1);
    req->tool = g_strdup(tool);
    req->path = cc_pause_path(d->project, tool);
    req->snapshot = g_strdup(d->snapshot);
    g_weak_ref_init(&req->page, p->box);
    stop_directory(p);
    req->serial = ++p->serial;
    clear_box(m->summary);
    clear_box(m->results);
    cc_panel_scroll(m->p->scroller);
    caption(m->summary, "sub", "Checking the saved review. No analysis has started.");
    m->reading = g_cancellable_new();
    cc_manual_busy(p, FALSE);
    g_autoptr(GTask) task = g_task_new(NULL, m->reading, prefix_loaded, NULL);
    g_task_set_task_data(task, req, free_request);
    cc_background(task, load_prefix);
}

static void discard(GtkWidget *button, gpointer data)
{
    struct manual *m = data;
    const char *tool = g_object_get_data(G_OBJECT(button), "tool");
    g_autofree char *path = cc_pause_path(m->p->desk->project, tool);
    if (g_unlink(path) && errno != ENOENT) {
        message(m->p->desk, "Could not discard the paused review.");
        return;
    }
    if (!g_strcmp0(m->tool, tool)) {
        unfreeze(NULL, m);
    }
    pause_controls(m);
}

static void pause_controls(struct manual *m)
{
    struct desk *d = m->p->desk;
    clear_box(m->paused);
    const char *tools[] = {"similarity", "quality"};
    for (guint i = 0; i < G_N_ELEMENTS(tools); ++i) {
        g_autofree char *file = cc_pause_path(d->project, tools[i]);
        if (!g_file_test(file, G_FILE_TEST_IS_REGULAR)) {
            continue;
        }
        GtkWidget *line = row(m->paused, 6);
        if (cc_pause_current(file, d->snapshot)) {
            GtkWidget *load =
                action(line, i ? "Review paused metadata scope" : "Review paused similarity scope",
                       "border", G_CALLBACK(read_paused), m);
            g_object_set_data(G_OBJECT(load), "tool", (gpointer)tools[i]);
        } else {
            caption(line, "gold", "Outdated or damaged %s pause file", tools[i]);
        }
        GtkWidget *remove = action(line, "Discard checkpoint", "link", G_CALLBACK(discard), m);
        g_object_set_data(G_OBJECT(remove), "tool", (gpointer)tools[i]);
    }
}
#endif

static void finished(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    struct manual *m = panel(p);
    if (!m) {
        return;
    }
    m->restored = FALSE;
#ifdef G_OS_UNIX
    pause_controls(m);
#endif
    cc_manual_busy(p, d->busy != 0);
    clear_box(m->summary);
    FILE *file = g_object_get_data(G_OBJECT(p->box), "inventory");
    if (error || g_strcmp0(m->snapshot, d->snapshot)) {
        caption(m->summary, "gold", "Incomplete    /    %s", error ? error : "Scope changed");
        caption(m->summary, "sub",
                "Review the current scope before explicitly starting a new run.");
    }
    if (!file || g_strcmp0(m->snapshot, d->snapshot) || fseek(file, 0, SEEK_END)) {
        return;
    }
    long end = ftell(file);
    if (end <= 0 || fseek(file, MAX(0L, end - 512L), SEEK_SET)) {
        return;
    }
    char tail[513];
    while (fgets(tail, sizeof(tail), file)) {
        if (error && g_str_has_prefix(tail, "checkpoint\t")) {
            g_strchomp(tail);
            g_auto(GStrv) parts = fields(tail, 3);
            guint64 offset;
            if (parts && g_str_has_prefix(parts[1], m->token) &&
                g_ascii_string_to_unsigned(parts[2], 10, 0, (guint64)end, &offset, NULL)) {
                replace(&m->checkpoint, parts[1]);
                m->committed = (long)offset;
                caption(m->summary, "mint",
                        "Checkpoint available. Review the same scope to resume.");
            }
        }
        if (g_str_has_prefix(tail, "examined\t") || g_str_has_prefix(tail, "incomplete\t")) {
            g_strchomp(tail);
            g_auto(GStrv) totals = fields(tail, 6);
            if (totals) {
                caption(m->summary, "strong",
                        "%s   ·   %s examined    /    %s findings    /    %s skipped",
                        !strcmp(m->tool, "quality") ? "Metadata quality" : "Similarity", totals[1],
                        totals[3], totals[5]);
            }
        }
    }
    clear_box(m->results);
    cc_panel_scroll(m->p->scroller);
    read_findings(p, NULL, 0);
}

/* Search keys carry a 36-byte UUID followed by a colon. Never split the
 * rest of the path. A stale page invalidates the complete selection. */
static gboolean open_marks(struct desk *d, GPtrArray *pairs)
{
    g_autofree char *multi = NULL;
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (!p || (p->type != files && p->type != search))
                continue;
            if (cc_whole_marks(p)) {
                if (!cc_whole_valid(p) || !cc_result_applied(p))
                    return FALSE;
                g_auto(GStrv) selection = cc_result_scope(p);
                guint count = g_strv_length(selection) - 1;
                g_ptr_array_add(pairs, g_strdup("--matches"));
                g_ptr_array_add(pairs, g_strdup_printf("%u", count));
                for (guint k = 1; selection[k]; ++k)
                    g_ptr_array_add(pairs, g_strdup(selection[k]));
                continue;
            }
            if (cc_hidden_marks(p) && !cc_include_hidden(p))
                return FALSE;
            if (!g_hash_table_size(p->marks))
                continue;
            if (p->type == search && !multi) {
                multi = search_publication(d);
            }
            char **s = lookup(d, p->id);
            const char *token = p->type == search                           ? multi
                                : s && g_strv_length(s) > publication_token ? s[publication_token]
                                                                            : "";
            if (!token || !*token || g_strcmp0(token, p->publication)) {
                return FALSE;
            }
            GHashTableIter iter;
            gpointer key;
            g_hash_table_iter_init(&iter, p->marks);
            while (g_hash_table_iter_next(&iter, &key, NULL)) {
                const char *path = key;
                if (p->type == search) {
                    if (strlen(path) < 38 || path[36] != ':') {
                        return FALSE;
                    }
                    g_ptr_array_add(pairs, g_strndup(path, 36));
                    path += 37;
                } else {
                    g_ptr_array_add(pairs, g_strdup(p->id));
                }
                g_ptr_array_add(pairs, g_strdup(path));
            }
        }
    }
    return TRUE;
}

static GPtrArray *selection(struct manual *m)
{
    GPtrArray *pairs = g_ptr_array_new_with_free_func(g_free);
    static const char *const kinds[] = {NULL, "image", "video", "pdf"};
    guint index = gtk_drop_down_get_selected(GTK_DROP_DOWN(m->filter));
    if (index && index < G_N_ELEMENTS(kinds)) {
        g_ptr_array_add(pairs, g_strdup("--kind"));
        g_ptr_array_add(pairs, g_strdup(kinds[index]));
    }
    if (!g_strcmp0(m->tool, "similarity")) {
        guint sample = gtk_drop_down_get_selected(GTK_DROP_DOWN(m->depth));
        const char *depths[] = {"1", "3", "5", "9"};
        if (sample < G_N_ELEMENTS(depths) && sample != 1) {
            g_ptr_array_add(pairs, g_strdup("--samples"));
            g_ptr_array_add(pairs, g_strdup(depths[sample]));
        }
    }
    if (!g_strcmp0(m->tool, "quality")) {
        const char *const keys[] = {"dates", "fields", "embedded", "type"};
        g_autoptr(GString) chosen = g_string_new(NULL);
        guint count = 0;
        for (guint i = 0; i < G_N_ELEMENTS(keys); ++i) {
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(m->quality[i]))) {
                if (count++)
                    g_string_append_c(chosen, ',');
                g_string_append(chosen, keys[i]);
            }
        }
        if (!count)
            return pairs;
        if (count != G_N_ELEMENTS(keys)) {
            g_ptr_array_add(pairs, g_strdup("--checks"));
            g_ptr_array_add(pairs, g_strdup(chosen->str));
        }
    }
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(m->marked))) {
        if (!open_marks(m->p->desk, pairs)) {
            g_ptr_array_set_size(pairs, 0);
            message(m->p->desk, "Review catalog or filter changes and explicitly include "
                                "hidden marks first.");
        }
        return pairs;
    }
    for (GtkWidget *line = gtk_widget_get_first_child(m->checks); line;
         line = gtk_widget_get_next_sibling(line)) {
        GtkWidget *check = gtk_widget_get_first_child(line);
        GtkWidget *entry = gtk_widget_get_next_sibling(check);
        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(check))) {
            const char *id = g_object_get_data(G_OBJECT(line), "source");
            const char *path = gtk_editable_get_text(GTK_EDITABLE(entry));
            g_ptr_array_add(pairs, g_strdup(id));
            g_ptr_array_add(pairs, g_strdup(path));
        }
    }
    return pairs;
}

static void launch(GtkWidget *button, gpointer data)
{
    (void)button;
    struct manual *m = data;
    struct desk *d = m->p->desk;
    if (d->busy || d->loading) {
        message(d, "A scan or project operation is running. Nothing was queued.");
        return;
    }
    g_autoptr(GPtrArray) current_scope = m->restored ? g_ptr_array_ref(m->pairs) : selection(m);
    gboolean same = current_scope->len == m->pairs->len && !g_strcmp0(m->snapshot, d->snapshot);
    for (guint i = 0; same && i < current_scope->len; ++i) {
        same = !g_strcmp0(g_ptr_array_index(m->pairs, i), g_ptr_array_index(current_scope, i));
    }
    if (!same || !m->token) {
        message(d, "Scope changed. Review it again before starting.");
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, m->tool);
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, "--review");
    g_ptr_array_add(args, m->token);
#ifdef G_OS_UNIX
    if (g_object_get_data(G_OBJECT(button), "resume") && m->checkpoint) {
        FILE *prior = g_object_get_data(G_OBJECT(m->p->box), "inventory");
        if (!prior || fseek(prior, m->committed, SEEK_SET) || fflush(prior) ||
            ftruncate(fileno(prior), m->committed)) {
            message(d, "Cannot recover the checkpoint. Review the scope and start a fresh run.");
            return;
        }
        g_object_steal_data(G_OBJECT(m->p->box), "inventory");
        g_object_set_data(G_OBJECT(m->p->box), "resume-findings", prior);
        g_ptr_array_add(args, "--resume");
        g_ptr_array_add(args, m->checkpoint);
    }
#endif
    for (guint i = 0; i < m->pairs->len; ++i) {
        g_ptr_array_add(args, g_ptr_array_index(m->pairs, i));
    }
    g_ptr_array_add(args, NULL);
    clear_box(m->summary);
    clear_box(m->results);
    cc_panel_scroll(m->p->scroller);
    caption(m->summary, "sub", "Running the reviewed scope. Stop analysis cancels this run.");
    g_object_set_data(G_OBJECT(m->p->box), "inventory", NULL);
    submit(d, m->p, finished, (const char **)args->pdata);
    g_clear_pointer(&m->checkpoint, g_free);
}

static void reviewed(struct desk *d, struct page *p, char **lines, const char *error)
{
    struct manual *m = panel(p);
    if (!m) {
        return;
    }
    clear_box(m->summary);
    g_auto(GStrv) result = !error && lines && lines[0] ? fields(lines[0], 7) : NULL;
    if (!result || strcmp(result[0], "manual") || g_strcmp0(m->snapshot, d->snapshot)) {
        caption(m->summary, "gold", "%s", error ? error : "Scope changed. Review it again.");
        return;
    }
    replace(&m->token, result[6]);
    if (m->restored && (!m->checkpoint || !g_str_has_prefix(m->checkpoint, m->token))) {
        caption(m->summary, "gold", "Saved scope no longer matches. Start a fresh review.");
        return;
    }
    gboolean quality = !strcmp(m->tool, "quality");
    g_autofree char *amount = size_text(result[2]);
    caption(m->summary, "strong", "%s files   ·   %s   ·   %s unverified   ·   %s offline",
            result[1], amount, result[3], result[4]);
    const char *checks = setting(m->pairs, "--checks");
    const char *samples = setting(m->pairs, "--samples");
    if (!quality)
        caption(m->summary, "sub", "Up to %s samples per video or PDF.", samples ? samples : "3");
    gboolean live = !quality || !checks || strstr(checks, "embedded") || strstr(checks, "type");
    if (quality)
        caption(m->summary, "sub", "Checks    %s", checks ? checks : "dates,fields,embedded,type");
    caption(m->summary, "sub", "%s",
            !live     ? "Only catalog facts are needed. No file contents will be opened."
            : quality ? "Reads up to 256 KiB from each accessible file for the selected checks."
                      : "Reads live images, video frames or PDF pages. Unsupported "
                        "inputs are reported.");
    if (live)
        caption(m->summary, "sub",
                "%s nonempty verified files on connected sources. Live access is checked during "
                "the run.",
                result[5]);
    if (strcmp(result[1], "0") && (quality || strcmp(result[5], "0"))) {
        GtkWidget *buttons = row(m->summary, 8);
        action(buttons, quality ? "Run metadata quality" : "Run similarity", "primary",
               G_CALLBACK(launch), m);
        if (m->checkpoint && g_str_has_prefix(m->checkpoint, m->token)) {
            GtkWidget *resume = action(buttons,
                                       quality ? "Run metadata quality    /    Resume"
                                               : "Run similarity    /    Resume",
                                       "border", G_CALLBACK(launch), m);
            g_object_set_data(G_OBJECT(resume), "resume", GINT_TO_POINTER(1));
            caption(
                m->summary, "sub", "%s",
                quality
                    ? "Resume checks earlier file availability before processing remaining items."
                    : "Resume rebuilds earlier samples to compare remaining items against them.");
        }
    }
}

static void review(GtkWidget *button, gpointer data)
{
    struct manual *m = data;
    struct desk *d = m->p->desk;
    if (d->busy || d->loading) {
        message(d, "Wait for the current scan or project operation. Nothing was queued.");
        return;
    }
    clear_pairs(m);
    replace(&m->tool, g_object_get_data(G_OBJECT(button), "tool"));
    m->pairs = selection(m);
    clear_box(m->summary);
    clear_box(m->results);
    cc_panel_scroll(m->p->scroller);
    guint options = (m->pairs->len && !strcmp(g_ptr_array_index(m->pairs, 0), "--kind")) ? 2 : 0;
    if (setting(m->pairs, "--checks") || setting(m->pairs, "--samples"))
        options += 2;
    if (m->pairs->len <= options) {
        caption(m->summary, "gold", "%s",
                !strcmp(m->tool, "quality")
                    ? "Select at least one check and one source, file or folder."
                    : "Select one or more sources, files or folders.");
        return;
    }
    review_scope(m);
}

static void review_scope(struct manual *m)
{
    struct desk *d = m->p->desk;
    replace(&m->snapshot, d->snapshot);
    g_clear_pointer(&m->token, g_free);
#ifdef G_OS_UNIX
    g_object_set_data(G_OBJECT(m->p->box), "manual-scope-fd", NULL);
    if (m->pairs->len > G_MAXINT - 8) {
        caption(m->summary, "gold", "The selected scope exceeds the system argument range.");
        return;
    }
#endif
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "scope");
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, "--analysis");
    g_ptr_array_add(args, m->tool);
    for (guint i = 0; i < m->pairs->len; ++i) {
        g_ptr_array_add(args, g_ptr_array_index(m->pairs, i));
    }
    g_ptr_array_add(args, NULL);
    caption(m->summary, "sub", "Counting selected catalog entries…");
    submit(d, m->p, reviewed, (const char **)args->pdata);
}

static void scope_row(struct manual *m, char **s, gboolean active);

static void add_path(GtkWidget *button, gpointer data)
{
    struct manual *m = data;
    char **s = lookup(m->p->desk, g_object_get_data(G_OBJECT(button), "source"));
    if (s) {
        scope_row(m, s, TRUE);
    }
}

static void scope_row(struct manual *m, char **s, gboolean active)
{
    GtkWidget *line = row(m->checks, 8);
    g_autofree char *valid = g_utf8_make_valid(s[label], -1);
    GtkWidget *check = put(line, gtk_check_button_new_with_label(valid), NULL);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(check), active);
    stretch(input(line, "Relative file or folder, blank for entire source", ""));
    caption(line, *s[root] ? "sub" : "gold", "%s", connection_label(s));
    GtkWidget *add = action(line, "Add path", "link", G_CALLBACK(add_path), m);
    g_object_set_data_full(G_OBJECT(line), "source", g_strdup(s[uuid]), g_free);
    g_object_set_data_full(G_OBJECT(add), "source", g_strdup(s[uuid]), g_free);
}

#ifdef G_OS_UNIX
static void inspect_current(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "job")) != p->stop_token ||
        !p->stop_token ||
        g_strcmp0(g_object_get_data(G_OBJECT(button), "snapshot"), p->desk->snapshot)) {
        return;
    }
    replace(&p->desk->selected_id, g_object_get_data(G_OBJECT(button), "source"));
    replace(&p->desk->selected, g_object_get_data(G_OBJECT(button), "path"));
    show_details(p->desk, TRUE);
}

void cc_manual_inspect(struct page *p, const struct cc_manual_progress *item)
{
    struct manual *m = panel(p);
    if (!m)
        return;
    char **s = item ? lookup(p->desk, item->uuid) : NULL;
    gtk_widget_set_visible(m->live, s != NULL);
    if (!s)
        return;

    GtkWidget *button = m->inspect;
    /* Freeze the displayed path during a pointer click or keyboard
     * inspection. The next progress tick may identify a different file. */
    if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "job")) == p->stop_token &&
        (gtk_widget_has_focus(button) || (gtk_widget_get_state_flags(button) &
                                          (GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_ACTIVE)))) {
        return;
    }
    g_autofree char *path = cc_display_path(item->path);
    g_autofree char *raw = g_strdup_printf("Current input    %s    /    %s", s[label],
                                           *path ? path : "Long path omitted");
    g_autofree char *text = g_utf8_make_valid(raw, -1);
    gtk_label_set_text(GTK_LABEL(m->input), text);
    gtk_widget_set_tooltip_text(m->input, text);
    gtk_widget_set_sensitive(button, *item->path != 0);
    g_object_set_data(G_OBJECT(button), "job", GUINT_TO_POINTER(p->stop_token));
    g_object_set_data_full(G_OBJECT(button), "snapshot", g_strdup(p->desk->snapshot), g_free);
    g_object_set_data_full(G_OBJECT(button), "source", g_strdup(item->uuid), g_free);
    g_object_set_data_full(G_OBJECT(button), "path", g_strdup(item->path), g_free);
}
#endif

void cc_manual_busy(struct page *p, gboolean busy)
{
    struct manual *m = panel(p);
    if (m) {
        gboolean editable = !busy && !m->reading && !m->restored;
        gtk_widget_set_sensitive(m->controls, editable);
        gtk_widget_set_sensitive(m->paused, editable);
        gtk_widget_set_sensitive(m->filter, editable);
        gtk_widget_set_sensitive(m->depth, editable);
        gtk_widget_set_sensitive(m->options, editable);
        gtk_widget_set_sensitive(m->marked, editable);
        gtk_widget_set_visible(m->back, m->reading || m->restored);
        gtk_widget_set_sensitive(m->back, !busy);
        gtk_widget_set_sensitive(
            m->checks, editable && !gtk_check_button_get_active(GTK_CHECK_BUTTON(m->marked)));
        gtk_widget_set_sensitive(m->summary, !busy);
        gtk_widget_set_visible(m->pending, busy);
    }
}

static void toggle_marks(GtkWidget *button, gpointer data)
{
    (void)button;
    struct manual *m = data;
    cc_manual_busy(m->p, m->p->desk->busy != 0);
}

void cc_manual_review(struct page *p, GtkWidget *box)
{
    cc_panel_scroll(p->scroller);
    struct manual *m = g_new0(struct manual, 1);
    g_object_set_data_full(G_OBJECT(p->box), "manual", m, release);
    g_object_set_data(G_OBJECT(p->box), "inventory", NULL);
    m->p = p;
    m->dismissed = g_key_file_new();
    g_autofree char *project =
        g_compute_checksum_for_string(G_CHECKSUM_SHA256, p->desk->project, -1);
    m->state_path = g_build_filename(g_get_user_state_dir(), "ccurate", "dismissed", project, NULL);
    g_key_file_load_from_file(m->dismissed, m->state_path, G_KEY_FILE_NONE, NULL);
    caption(box, "title", "Review indexed files");
    caption(
        box, "sub",
        "Advisory only. Review a scope, then start one check. No placements or data are changed.");
    m->live = row(box, 6);
    gtk_widget_set_visible(m->live, FALSE);
#ifdef G_OS_UNIX
    m->input = stretch(caption(m->live, "sub", "%s", ""));
    m->inspect = action(m->live, "Inspect current input", "link", G_CALLBACK(inspect_current), p);
#endif
    m->paused = column(box, 4);
    m->back = row(box, 5);
#ifdef G_OS_UNIX
    pause_controls(m);
    action(m->back, "Return to selection", "link", G_CALLBACK(unfreeze), m);
#endif
    GtkWidget *filter = row(box, 8);
    caption(filter, "sub", "Recorded type");
    const char *kinds[] = {"All selected files", "Images", "Video containers", "PDF", NULL};
    m->filter = put(filter, gtk_drop_down_new_from_strings(kinds), NULL);
    caption(filter, "sub", "Similarity samples");
    const char *levels[] = {"1", "3", "5", "9", NULL};
    m->depth = put(filter, gtk_drop_down_new_from_strings(levels), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(m->depth), 1);
    gtk_widget_set_tooltip_text(m->depth, "Maximum video frames or PDF pages per file");
    m->options = row(box, 8);
    caption(m->options, "small", "METADATA QUALITY");
    const char *options[] = {"Modified date", "Missing fields", "Embedded dates", "File type"};
    for (guint i = 0; i < G_N_ELEMENTS(options); ++i) {
        GtkWidget *toggle = gtk_check_button_new_with_label(options[i]);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(toggle), TRUE);
        m->quality[i] = put(m->options, toggle, NULL);
    }
    m->marked =
        put(box, gtk_check_button_new_with_label("Use marks from all open Files and Search tabs"),
            NULL);
    g_signal_connect(m->marked, "toggled", G_CALLBACK(toggle_marks), m);
    m->checks = column(box, 4);
    for (guint i = 0; i < p->desk->sources->len; ++i) {
        scope_row(m, g_ptr_array_index(p->desk->sources, i), FALSE);
    }
    m->pending = caption(box, "gold", "Checks are disabled during scans and other running jobs.");
    GtkWidget *controls = m->controls = row(box, 8);
    GtkWidget *sim = action(controls, "Review similarity scope", "border", G_CALLBACK(review), m);
    GtkWidget *quality = action(controls, "Review metadata scope", "border", G_CALLBACK(review), m);
    g_object_set_data(G_OBJECT(sim), "tool", "similarity");
    g_object_set_data(G_OBJECT(quality), "tool", "quality");
    m->summary = column(box, 6);
    m->results = column(box, 6);
    cc_manual_busy(p, p->desk->busy != 0);
}
