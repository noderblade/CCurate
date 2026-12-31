#include "ui.h"
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#endif

/* The tab retains the precise review request. A result stream is private to
 * one run. Neither paging nor dismissal can submit a new analysis job. */
struct manual {
    struct page *p;
    GtkWidget *checks, *summary, *results, *controls, *pending, *marked;
    GPtrArray *pairs;
    GArray *pages;
    char *tool, *token, *snapshot;
    char *state_path, *checkpoint;
    long committed;
    GKeyFile *dismissed;
    long next;
};

static void release(gpointer data)
{
    struct manual *m = data;
    g_clear_pointer(&m->pairs, g_ptr_array_unref);
    g_array_unref(m->pages);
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

static void present(struct manual *m, const char *line)
{
    g_auto(GStrv) entry = fields(line, 4);
    if (!entry) {
        return;
    }
    gboolean pair = !strcmp(entry[0], "candidate");
    gboolean skipped = !strcmp(entry[0], "skipped");
    if ((!pair && !skipped && strcmp(entry[0], "review")) || (pair && (!entry[4] || !entry[5]))) {
        return;
    }
    GtkWidget *line_box = row(m->results, 10);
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
            return;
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
}

static void render_page(struct manual *m);

static void turn_page(GtkWidget *button, gpointer data)
{
    struct manual *m = data;
    if (g_object_get_data(G_OBJECT(button), "next")) {
        g_array_append_val(m->pages, m->next);
    } else if (m->pages->len > 1) {
        g_array_set_size(m->pages, m->pages->len - 1);
    }
    render_page(m);
}

static void render_page(struct manual *m)
{
    clear_box(m->results);
    FILE *file = g_object_get_data(G_OBJECT(m->p->box), "inventory");
    long pos = g_array_index(m->pages, long, m->pages->len - 1);
    if (g_strcmp0(m->snapshot, m->p->desk->snapshot) || !file || pos < 0 ||
        fseek(file, pos, SEEK_SET)) {
        caption(m->results, "gold", "Review unavailable. Inspect the current scope to run again.");
        return;
    }
    GtkWidget *nav = row(m->results, 10);
    GtkWidget *prev = action(nav, "Previous findings", "border", G_CALLBACK(turn_page), m);
    gtk_widget_set_sensitive(prev, m->pages->len > 1);
    stretch(caption(nav, "sub", "Page %u", m->pages->len));
    GtkWidget *next = action(nav, "Next findings", "border", G_CALLBACK(turn_page), m);
    g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
    gtk_widget_set_sensitive(next, FALSE);
    gchar part[4096];
    g_autoptr(GString) line = g_string_new(NULL);
    for (unsigned i = 0; i <= 24; ++i) {
        m->next = ftell(file);
        g_string_truncate(line, 0);
        while (fgets(part, sizeof(part), file)) {
            g_string_append(line, part);
            if (line->len && line->str[line->len - 1] == '\n') {
                break;
            }
        }
        if (!line->len || line->str[line->len - 1] != '\n') {
            if (ferror(file) || line->len) {
                caption(m->results, "gold", "Incomplete result stream");
            }
            break;
        }
        g_string_truncate(line, line->len - 1);
        if (g_str_has_prefix(line->str, "checkpoint\t") ||
            g_str_has_prefix(line->str, "examined\t") ||
            g_str_has_prefix(line->str, "incomplete\t")) {
            break;
        }
        if (i == 24) {
            gtk_widget_set_sensitive(next, m->next >= 0);
        } else {
            present(m, line->str);
        }
    }
}

static void finished(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    struct manual *m = panel(p);
    if (!m) {
        return;
    }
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
    g_array_set_size(m->pages, 0);
    long start = 0;
    g_array_append_val(m->pages, start);
    render_page(m);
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
            if (!p || (p->type != files && p->type != search) || !g_hash_table_size(p->marks)) {
                continue;
            }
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
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(m->marked))) {
        if (!open_marks(m->p->desk, pairs)) {
            g_ptr_array_set_size(pairs, 0);
            message(m->p->desk, "Catalogs changed. Review the marked paths again.");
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
    g_autoptr(GPtrArray) current_scope = selection(m);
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
    gboolean quality = !strcmp(m->tool, "quality");
    g_autofree char *amount = size_text(result[2]);
    caption(m->summary, "strong", "%s files   ·   %s   ·   %s unverified   ·   %s offline",
            result[1], amount, result[3], result[4]);
    caption(m->summary, "sub", "%s",
            quality ? "Uses catalog dates and up to 256 KiB of each accessible file for types and "
                      "embedded dates."
                    : "Reads live images, up to three video frames or PDF pages. Unsupported "
                      "inputs are reported.");
    caption(
        m->summary, "sub",
        "%s nonempty verified files on connected sources. Live access is checked during the run.",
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
    g_clear_pointer(&m->pairs, g_ptr_array_unref);
    m->pairs = selection(m);
    clear_box(m->summary);
    clear_box(m->results);
    if (!m->pairs->len) {
        caption(m->summary, "gold", "Select one or more sources, files or folders.");
        return;
    }
    replace(&m->tool, g_object_get_data(G_OBJECT(button), "tool"));
    replace(&m->snapshot, d->snapshot);
    g_clear_pointer(&m->token, g_free);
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
    caption(line, *s[root] ? "sub" : "gold", "%s", *s[root] ? "Online" : "Offline");
    GtkWidget *add = action(line, "Add path", "link", G_CALLBACK(add_path), m);
    g_object_set_data_full(G_OBJECT(line), "source", g_strdup(s[uuid]), g_free);
    g_object_set_data_full(G_OBJECT(add), "source", g_strdup(s[uuid]), g_free);
}

void cc_manual_busy(struct page *p, gboolean busy)
{
    struct manual *m = panel(p);
    if (m) {
        gtk_widget_set_sensitive(m->controls, !busy);
        gtk_widget_set_sensitive(m->marked, !busy);
        gtk_widget_set_sensitive(
            m->checks, !busy && !gtk_check_button_get_active(GTK_CHECK_BUTTON(m->marked)));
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
    struct manual *m = g_new0(struct manual, 1);
    g_object_set_data_full(G_OBJECT(p->box), "manual", m, release);
    g_object_set_data(G_OBJECT(p->box), "inventory", NULL);
    m->p = p;
    m->pages = g_array_new(FALSE, FALSE, sizeof(long));
    m->dismissed = g_key_file_new();
    g_autofree char *project =
        g_compute_checksum_for_string(G_CHECKSUM_SHA256, p->desk->project, -1);
    m->state_path = g_build_filename(g_get_user_state_dir(), "ccurate", "dismissed", project, NULL);
    g_key_file_load_from_file(m->dismissed, m->state_path, G_KEY_FILE_NONE, NULL);
    caption(box, "title", "Review indexed files");
    caption(
        box, "sub",
        "Advisory only. Review a scope, then start one check. No placements or data are changed.");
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
