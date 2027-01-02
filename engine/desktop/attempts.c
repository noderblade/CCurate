#include "row_window.h"
#include "attempts.h"
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* Attempt markers describe desktop requests. They never authorize a retry
 * or contribute evidence about a project, catalog or destination. Each
 * invocation owns a distinct file so that independent processes cannot
 * overwrite each other's pending notices. */
struct cc_attempt {
    GKeyFile *fields;
    char *dir, *file;
    gint64 checkpoint;
    gboolean saved;
};

enum { CC_ATTEMPT_PAGE_SIZE = 12, CC_ATTEMPT_RECORD_LIMIT = 1024 * 1024 };

static enum view route(const char *verb)
{
    if (!g_strcmp0(verb, "scan") || !g_strcmp0(verb, "scan-resume")) {
        return add_source;
    }
    if (!g_strcmp0(verb, "move-catalog") || !g_strcmp0(verb, "refresh") ||
        !g_strcmp0(verb, "incremental") || !g_strcmp0(verb, "refresh-confirmed") ||
        !g_strcmp0(verb, "retry")) {
        return scan;
    }
    if (!g_strcmp0(verb, "execute") || !g_strcmp0(verb, "verify-migration")) {
        return jobs;
    }
    if (!g_strcmp0(verb, "audit-run") || !g_strcmp0(verb, "audit-plan")) {
        return integrity;
    }
    if (!g_strcmp0(verb, "restore") || !g_strcmp0(verb, "audit") ||
        !g_strcmp0(verb, "archive-inspect") || !g_strcmp0(verb, "archive-activate")) {
        return archive;
    }
    return view_count;
}

static void field(GKeyFile *key, const char *name, const char *value)
{
    g_autofree char *clean = g_utf8_make_valid(value, -1);
    g_strchomp(clean);
    g_strdelimit(clean, "\t\r\n", ' ');
    g_key_file_set_string(key, "attempt", name, clean);
}

static char *get(GKeyFile *key, const char *name)
{
    char *s = g_key_file_get_string(key, "attempt", name, NULL);
    return s ? s : g_strdup("");
}

struct cc_attempt *cc_attempt_new(struct desk *d, char **args)
{
    enum view type = route(args[1]);
    if (type == view_count || !d->log_path || !d->project || !*d->project) {
        return NULL;
    }
    struct cc_attempt *attempt = g_new0(struct cc_attempt, 1);
    attempt->dir = g_strconcat(d->log_path, ".attempts", NULL);
    g_autofree char *id = g_uuid_string_random();
    g_autofree char *name = g_strdup_printf("%016" G_GINT64_FORMAT "-%s", g_get_real_time(), id);
    attempt->file = g_build_filename(attempt->dir, name, NULL);
    attempt->fields = g_key_file_new();
    GKeyFile *key = attempt->fields;
    g_autoptr(GDateTime) now = g_date_time_new_now_local();
    g_autofree char *date = g_date_time_format(now, "%F %T%z");
    field(key, "started", date);
    field(key, "action", args[1]);
    if (type == scan) {
        field(key, "uuid", args[3]);
        char **s = lookup(d, args[3]);
        g_autofree char *path = args[4] ? cc_display_path(args[4]) : NULL;
        g_autofree char *subject = g_strdup_printf("%s    /    %s    %s", s ? s[label] : args[3],
                                                   args[3], path ? path : "");
        field(key, "subject", subject);
    } else if (type == add_source) {
        g_autofree char *subject = g_strdup_printf("%s    /    %s", args[5], args[4]);
        field(key, "subject", subject);
        g_key_file_set_string(key, "attempt", "catalog", args[3]);
        g_key_file_set_string(key, "attempt", "folder", args[4]);
        g_key_file_set_string(key, "attempt", "name", args[5]);
        g_key_file_set_string(key, "attempt", "comment", args[6]);
        for (guint i = 7; args[i]; ++i) {
            g_autofree char *item = g_strdup_printf("omit-%u", i - 7);
            g_autofree char *encoded = g_base64_encode((const guchar *)args[i], strlen(args[i]));
            field(key, item, encoded);
        }
    } else {
        const char *subject = type == archive ? args[2] : args[3];
        field(key, "subject", subject ? subject : "");
    }
    return attempt;
}

#ifdef G_OS_UNIX
static gboolean private_folder(const char *dir)
{
    struct stat st;
    return !g_lstat(dir, &st) && S_ISDIR(st.st_mode) && st.st_uid == geteuid() &&
           !(st.st_mode & 0077);
}
#else
static gboolean private_folder(const char *dir)
{
    (void)dir;
    return FALSE;
}
#endif

static gboolean save(struct cc_attempt *attempt, gboolean sync)
{
    gsize length = 0;
    g_autofree char *record = g_key_file_to_data(attempt->fields, &length, NULL);
    GFileSetContentsFlags flags = G_FILE_SET_CONTENTS_CONSISTENT;
    if (sync) {
        flags |= G_FILE_SET_CONTENTS_DURABLE;
    }
    return length <= CC_ATTEMPT_RECORD_LIMIT && private_folder(attempt->dir) &&
           g_file_set_contents_full(attempt->file, record, length, flags, 0600, NULL);
}

void cc_attempt_start(struct cc_attempt *attempt)
{
    if (!attempt) {
        return;
    }
    attempt->saved = (!g_mkdir(attempt->dir, 0700) || errno == EEXIST) && save(attempt, TRUE);
}

void cc_attempt_progress(struct cc_attempt *attempt, const char *line)
{
    if (!attempt || !attempt->saved) {
        return;
    }
    gint64 now = g_get_monotonic_time();
    if (now - attempt->checkpoint < 5 * G_TIME_SPAN_SECOND) {
        return;
    }
    attempt->checkpoint = now;
    field(attempt->fields, "last", line);
    save(attempt, FALSE);
}

void cc_attempt_finish(struct cc_attempt *attempt, const char *failure, gboolean stopped)
{
    if (!attempt || !attempt->saved) {
        return;
    }
    if (!failure) {
        attempt->saved =
            private_folder(attempt->dir) && (!g_unlink(attempt->file) || errno == ENOENT);
        return;
    }
    field(attempt->fields, "status", stopped ? "Stopped" : "Needs review");
    field(attempt->fields, "cause", failure);
    attempt->saved = save(attempt, TRUE);
}

gboolean cc_attempt_saved(struct cc_attempt *attempt)
{
    return !attempt || attempt->saved;
}

void cc_attempt_release(struct cc_attempt *attempt)
{
    if (attempt) {
        g_key_file_unref(attempt->fields);
        g_free(attempt->file);
        g_free(attempt->dir);
        g_free(attempt);
    }
}

static GKeyFile *read_attempt(const char *file)
{
#ifdef G_OS_UNIX
    int fd = g_open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0);
    if (fd < 0) {
        return NULL;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_nlink != 1 ||
        (st.st_mode & 0077) || st.st_size <= 0 || st.st_size > CC_ATTEMPT_RECORD_LIMIT) {
        close(fd);
        return NULL;
    }
    g_autofree char *data = g_malloc(st.st_size);
    ssize_t length = read(fd, data, st.st_size);
    close(fd);
    g_autoptr(GKeyFile) key = g_key_file_new();
    if (length != st.st_size ||
        !g_key_file_load_from_data(key, data, length, G_KEY_FILE_NONE, NULL)) {
        return NULL;
    }
    return g_steal_pointer(&key);
#else
    (void)file;
    return NULL;
#endif
}

static void reopen(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    GKeyFile *key = g_object_get_data(G_OBJECT(button), "record");
    struct page *form = cc_new_tab(d, add_source, NULL, main_group);
    g_object_set_data_full(G_OBJECT(form->box), "attempt", g_key_file_ref(key),
                           (GDestroyNotify)g_key_file_unref);
    render(form);
}

/* Borrowed only after the worker has finished updating its notice. */
GKeyFile *cc_attempt_record(struct cc_attempt *attempt)
{
    return attempt ? attempt->fields : NULL;
}

void cc_review_attempt(struct desk *d, GtkWidget *buttons, GKeyFile *record)
{
    GtkWidget *review = action(buttons, "Review scan setup", "link", G_CALLBACK(reopen), d);
    g_object_set_data_full(G_OBJECT(review), "record", g_key_file_ref(record),
                           (GDestroyNotify)g_key_file_unref);
}

static void dismiss(GtkWidget *button, gpointer data)
{
    GtkWidget *card = data;
    const char *file = g_object_get_data(G_OBJECT(button), "file");
    g_autofree char *dir = g_path_get_dirname(file);
    if (private_folder(dir) && (!g_unlink(file) || errno == ENOENT)) {
        gtk_widget_set_visible(card, FALSE);
    } else {
        gtk_button_set_label(GTK_BUTTON(button), "Cannot dismiss notice");
    }
}

static void notice(GtkWidget *box, const char *style, const char *text)
{
    if (!text || !*text) {
        return;
    }
    GtkWidget *line = caption(box, style, "%s", text);
    gtk_label_set_selectable(GTK_LABEL(line), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(line), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_max_width_chars(GTK_LABEL(line), 92);
    gtk_label_set_wrap_mode(GTK_LABEL(line), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_wrap(GTK_LABEL(line), TRUE);
}

static void historical(struct page *p, GtkWidget *box, const char *file, GKeyFile *key)
{
    struct desk *d = p->desk;
    g_autofree char *action_name = get(key, "action");
    g_autofree char *date = get(key, "started");
    g_autofree char *status = get(key, "status");
    g_autofree char *id = get(key, "uuid");
    g_autofree char *subject = get(key, "subject");
    g_autofree char *cause = get(key, "cause");
    g_autofree char *line = get(key, "last");
    enum view type = route(action_name);
    if (type == view_count) {
        return;
    }
    GtkWidget *card = column(box, 4);
    gtk_widget_add_css_class(card, "card");
    GtkWidget *buttons = row(card, 6);
    stretch(caption(buttons, "strong", "%s    /    %s    /    %s", date, action_name,
                    *status ? status : "No completion recorded"));
    if (type == add_source) {
        cc_review_attempt(d, buttons, key);
    } else if (type == scan) {
        if (lookup(d, id)) {
            link_view(buttons, d, scan, id, "Review source", "link");
        } else {
            caption(buttons, "sub", "Source no longer linked");
        }
    } else if (type == jobs) {
        link_view(buttons, d, output, NULL, "Review the plan", "link");
    } else {
        link_view(buttons, d, type, NULL, type == archive ? "Open archive" : "Check integrity",
                  "link");
    }
    GtkWidget *ack = action(buttons, "Dismiss notice", "border", G_CALLBACK(dismiss), card);
    gtk_widget_set_tooltip_text(ack, "Hide this attempt only. No project or disk changes.");
    g_object_set_data_full(G_OBJECT(ack), "file", g_strdup(file), g_free);
    notice(card, "mono", subject);
    notice(card, "gold",
           *cause ? cause : "Check other windows and review the current state before retrying.");
    if (*line) {
        g_autofree char *text = g_strdup_printf("Progress sample    /    %s", line);
        notice(card, "sub", text);
    }
}

static gint newest(gconstpointer a, gconstpointer b)
{
    return strcmp(*(const char *const *)b, *(const char *const *)a);
}

static void earlier_attempts(struct page *p, GtkWidget *list, guint64 first)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "attempt-list");
    if (!box || list != g_object_get_data(G_OBJECT(box), "attempt-rows")) {
        cc_rows_problem(list, "Open Activity again to load project history.");
        return;
    }
    g_object_set_data(G_OBJECT(box), "offset", GUINT_TO_POINTER((guint)first));
    cc_attempt_list(p, box);
}

const char *cc_attempt_file(const struct cc_attempt *attempt)
{
    return attempt ? attempt->file : NULL;
}

/* Copy the active paths before dispatch. The worker enumerates only local
 * notice files, retains one page of records and never dereferences GTK.
 * A project switch, redraw or changed offset invalidates its reply. */
struct notice_page {
    GWeakRef page, box;
    char *dir;
    guint generation, offset, total;
    GHashTable *active;
    GPtrArray *items;
    char *files[CC_ATTEMPT_PAGE_SIZE];
    GKeyFile *records[CC_ATTEMPT_PAGE_SIZE];
};

static void free_notice_page(gpointer data)
{
    struct notice_page *history = data;
    for (guint i = 0; i < CC_ATTEMPT_PAGE_SIZE; ++i) {
        g_free(history->files[i]);
        g_clear_pointer(&history->records[i], g_key_file_unref);
    }
    g_weak_ref_clear(&history->page);
    g_weak_ref_clear(&history->box);
    g_hash_table_unref(history->active);
    g_ptr_array_unref(history->items);
    g_free(history->dir);
    g_free(history);
}

static void load_notices(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    (void)cancel;
    struct notice_page *history = data;
    if (!history->items) {
        GPtrArray *items = history->items = g_ptr_array_new_with_free_func(g_free);
        g_autoptr(GDir) listing =
            private_folder(history->dir) ? g_dir_open(history->dir, 0, NULL) : NULL;
        const char *name;
        while (listing && (name = g_dir_read_name(listing))) {
            if (strlen(name) != 53 || name[16] != '-' || !g_uuid_string_is_valid(name + 17)) {
                continue;
            }
            g_autofree char *file = g_build_filename(history->dir, name, NULL);
            if (!g_hash_table_contains(history->active, file)) {
                g_ptr_array_add(items, g_steal_pointer(&file));
            }
        }
        g_ptr_array_sort(items, newest);
    }
    history->total = history->items->len;
    if (history->offset >= history->total) {
        history->offset = 0;
    }
    for (guint i = 0; i < MIN(history->total - history->offset, CC_ATTEMPT_PAGE_SIZE); ++i) {
        const char *file = g_ptr_array_index(history->items, history->offset + i);
        history->files[i] = g_strdup(file);
        history->records[i] = read_attempt(file);
    }
    g_task_return_boolean(task, TRUE);
}

static void display_notices(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    (void)data;
    GTask *task = G_TASK(result);
    struct notice_page *history = g_task_get_task_data(task);
    g_autoptr(GObject) page = g_weak_ref_get(&history->page);
    g_autoptr(GObject) container = g_weak_ref_get(&history->box);
    if (!page || !container || !gtk_widget_get_root(GTK_WIDGET(container)) ||
        g_object_get_data(page, "attempt-list") != container ||
        g_object_get_data(container, "load") != history) {
        return;
    }
    g_object_set_data(container, "load", NULL);
    struct page *p = g_object_get_data(page, "page");
    if (!p || p->desk->generation != history->generation || !history->total) {
        return;
    }
    guint offset = history->offset;
    GtkWidget *box = GTK_WIDGET(container);
    guint count = MIN(history->total - offset, CC_ATTEMPT_PAGE_SIZE);
    GtkWidget *title = g_object_get_data(container, "title");
    GtkWidget *list = g_object_get_data(container, "attempt-rows");
    if (!list) {
        title = caption(box, "small", "%s", "");
        g_object_set_data(container, "title", title);
        g_object_set_data_full(container, "notices", g_ptr_array_ref(history->items),
                               (GDestroyNotify)g_ptr_array_unref);
        notice(box, "sub",
               "Local notices can include earlier failures since resolved. "
               "The current project and live verification determine what remains.");
    }
    GtkWidget *batch = column(NULL, 4);
    g_autoptr(GHashTable) active = cc_active_attempts(p->desk);
    for (guint i = 0; i < count; ++i) {
        GtkWidget *item = column(batch, 4);
        if (g_hash_table_contains(active, history->files[i]))
            notice(item, "sub", "Current job. See active operations.");
        else if (history->records[i])
            historical(p, item, history->files[i], history->records[i]);
        if (!gtk_widget_get_first_child(item))
            notice(item, "gold", "An earlier job notice could not be read.");
    }
    if (list) {
        cc_rows_update(list, batch, offset, count);
    } else {
        list = batch;
        g_object_set_data(container, "attempt-rows", list);
        cc_rows_aux(p, box, list, history->total, 0, count, earlier_attempts);
    }
    guint64 first, end;
    cc_rows_span(list, &first, &end);
    g_autofree char *text = g_strdup_printf("PAST ATTEMPTS    /    %" G_GUINT64_FORMAT
                                            "–%" G_GUINT64_FORMAT " of %u",
                                            first + 1, end, history->total);
    gtk_label_set_text(GTK_LABEL(title), text);
    gtk_widget_set_tooltip_text(title, text);
}

void cc_attempt_list(struct page *p, GtkWidget *box)
{
    struct desk *d = p->desk;
    g_object_set_data(G_OBJECT(p->box), "attempt-list", box);
    if (!d->log_path || !*d->project) {
        return;
    }
    struct notice_page *history = g_new0(struct notice_page, 1);
    g_weak_ref_init(&history->page, G_OBJECT(p->box));
    g_weak_ref_init(&history->box, G_OBJECT(box));
    GPtrArray *items = g_object_get_data(G_OBJECT(box), "notices");
    if (items) {
        history->items = g_ptr_array_ref(items);
        history->offset = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(box), "offset"));
    }
    history->generation = d->generation;
    history->dir = g_strconcat(d->log_path, ".attempts", NULL);
    history->active = cc_active_attempts(d);
    g_object_set_data(G_OBJECT(box), "load", history);
    g_autoptr(GTask) task = g_task_new(NULL, NULL, display_notices, NULL);
    g_task_set_task_data(task, history, free_notice_page);
    cc_background(task, load_notices);
}
