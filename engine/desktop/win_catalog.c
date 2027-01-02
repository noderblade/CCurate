#include "ui.h"
#include "file_evidence.h"
#include "row_window.h"
#include "win_compare.h"
#include "win_media.h"
#include "win_restore.h"
#include "win_relocate.h"
#include "win_copy.h"

#if defined(G_OS_WIN32) || defined(CC_READER_GUI_TEST)
#ifdef G_OS_WIN32
#include <windows.h>
#endif

/* Catalog paths are opaque reader arguments. Keep their wire representation
 * intact so non-UTF-8 POSIX names survive a round trip through GTK. */
enum reader_op {
    reader_info, reader_list, reader_show, reader_locations, reader_verify,
    reader_find, reader_repeats, reader_sources, reader_decisions, reader_scope, reader_scan,
    reader_refresh_review, reader_payload, reader_payloads, reader_draft_review, reader_draft_create,
    reader_issues, reader_approval_review, reader_approval_create, reader_matches,
    reader_replacement_review, reader_replacement_create, reader_link_review, reader_link_create,
    reader_reconcile, reader_reverify, reader_restore_review, reader_restore_create,
    reader_relocate_review, reader_relocate, reader_copy_review, reader_copy_create,
    reader_compare, reader_media
};

struct draft_link {
    GPtrArray *placements, *choices;
};

struct catalog_view {
    struct cc_win_compare *comparison;
    GtkWidget *copy, *relocate;
    GtkWidget *body, *entry, *controls, *summary, *table, *properties;
    GtkWidget *status, *spinner, *cancel, *term;
    GtkWidget *archive_root, *payload_result, *payload_times, *approved_project, *restore;
    char *project_publication;
    gboolean all_placements, compared_live;
    char *reader, *file, *token, *directory, *item, *pattern, *subject;
    guint64 offset;
    enum reader_op op;
    GSubprocess *child;
    gboolean stopped, project, ledger;
    GtkWidget *scan, *root_path, *new_catalog, *name, *comment, *whole, *restricted;
    GtkWidget *tree, *review, *confirm, *open;
    GListStore *scope;
    GtkWidget *refresh, *incremental, *identity_fields, *scope_fields, *tree_scroll;
    GtkWidget *retry_back;
    char *ticket, *retry_path;
    GHashTable *rules, *checks;
    GDataInputStream *progress;
    gboolean changing, reviewed, draft_ready, can_refresh, can_reuse;
    GtkWidget *draft, *draft_name, *draft_file, *draft_attach, *draft_confirm, *draft_open;
    GtkWidget *draft_totals, *draft_list, *draft_folder, *draft_notes, *draft_approval;
    GPtrArray *draft_sources, *draft_edits, *draft_preferences;
    GtkWidget *draft_goal, *draft_change, *draft_update;
    int base_undo, base_redo, draft_steps;
    char *base_file, *base_token, *base_title, *approval_token;
    char *change_token, *change_dest;
};

static char *reader_executable(void)
{
#ifdef G_OS_WIN32
    gunichar2 path[32768];
    DWORD length = GetModuleFileNameW(NULL, (WCHAR *)path, G_N_ELEMENTS(path));
    if (!length || length >= G_N_ELEMENTS(path))
        return NULL;
    g_autofree char *exe = g_utf16_to_utf8(path, length, NULL, NULL, NULL);
    if (!exe)
        return NULL;
    g_autofree char *base = g_path_get_dirname(exe);
    return g_build_filename(base, "ccurate-reader.exe", NULL);
#else
    /* Run the same GTK callbacks with the POSIX build of the reader. */
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    g_autofree char *base = g_path_get_dirname(exe);
    return g_build_filename(base, "ccurate-reader", NULL);
#endif
}

static void free_catalog_view(gpointer data)
{
    struct catalog_view *v = data;
    if (v->child)
        g_subprocess_force_exit(v->child);
    g_clear_object(&v->child);
    g_clear_object(&v->progress);
    g_hash_table_unref(v->rules);
    g_hash_table_unref(v->checks);
    g_object_unref(v->scope);
    g_ptr_array_unref(v->draft_sources);
    g_ptr_array_unref(v->draft_edits);
    g_ptr_array_unref(v->draft_preferences);
    g_free(v->base_file);
    g_free(v->base_token);
    g_free(v->base_title);
    g_free(v->approval_token);
    g_free(v->change_token);
    g_free(v->change_dest);
    g_free(v->project_publication);
    g_free(v->reader);
    g_free(v->file);
    g_free(v->token);
    g_free(v->ticket);
    g_free(v->retry_path);
    g_free(v->directory);
    g_free(v->item);
    g_free(v->pattern);
    g_free(v->subject);
    g_free(v);
}

static void read_catalog(struct catalog_view *v, enum reader_op op, const char *folder, gboolean extending);
static void invalidate_scan(GtkWidget *widget, gpointer data);
static void launch_reader(struct catalog_view *v, const char *const *args, enum reader_op op);

static void launch_media(gpointer data, const char *const *args)
{
    launch_reader(data, args, reader_media);
}

static void launch_compare(gpointer data, const char *const *args)
{
    launch_reader(data, args, reader_compare);
}

static void cancel_reader(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    if (v->child) {
        v->stopped = TRUE;
        gtk_widget_set_sensitive(button, FALSE);
        g_subprocess_force_exit(v->child);
    }
}

static void reset_catalog(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct catalog_view *v = data;
    if (v->child)
        cancel_reader(v->cancel, v);
    cc_win_browser(v->comparison);
    g_clear_pointer(&v->token, g_free);
    v->relocate = v->payload_times = NULL;
    v->can_refresh = v->can_reuse = FALSE;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->incremental), FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->refresh), FALSE);
    gtk_widget_set_sensitive(v->refresh, FALSE);
    gtk_widget_set_sensitive(v->draft_attach, FALSE);
    g_clear_pointer(&v->project_publication, g_free);
    v->archive_root = v->payload_result = v->approved_project = v->restore = v->copy = NULL;
    clear_box(v->summary);
    clear_box(v->table);
    clear_box(v->properties);
    clear_box(v->controls);
    v->term = NULL;
    gtk_widget_set_sensitive(v->controls, FALSE);
    gtk_label_set_text(GTK_LABEL(v->status), "Open a project, catalog or archive ledger to begin.");
}

static void reader_clicked(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    if (v->child)
        return;
    enum reader_op op = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "operation"));
    const char *path = g_object_get_data(G_OBJECT(button), "argument");
    if (op == reader_info) {
        const char *name = gtk_editable_get_text(GTK_EDITABLE(v->entry));
        reset_catalog(NULL, v);
        v->project = g_object_get_data(G_OBJECT(button), "project") != NULL;
        v->ledger = g_object_get_data(G_OBJECT(button), "ledger") != NULL;
        if (!g_path_is_absolute(name)) {
            gtk_label_set_text(GTK_LABEL(v->status), "Choose a file with an absolute path.");
            return;
        }
        replace(&v->file, name);
        replace(&v->directory, ".");
        v->offset = 0;
    } else if (op == reader_reconcile || op == reader_reverify) {
        if (g_object_get_data(G_OBJECT(button), "toggle")) {
            v->all_placements = !v->all_placements;
        } else {
            v->all_placements = FALSE;
            g_clear_pointer(&v->project_publication, g_free);
        }
        v->offset = 0;
    } else if (op == reader_show)
        replace(&v->item, path);
    else if (op == reader_list || op == reader_locations || op == reader_sources ||
             op == reader_decisions || op == reader_find || op == reader_repeats ||
             op == reader_issues || op == reader_matches) {
        if (op == reader_list)
            replace(&v->directory, path);
        if (op == reader_find) {
            const char *term = gtk_editable_get_text(GTK_EDITABLE(v->term));
            if (!*term) {
                gtk_label_set_text(GTK_LABEL(v->status), "Type part of a path to find.");
                return;
            }
            replace(&v->pattern, term);
        }
        v->offset = 0;
    }
    read_catalog(v, op, op == reader_payloads ? path : NULL, FALSE);
}

static GtkWidget *reader_button(struct catalog_view *v, GtkWidget *box, const char *name,
                                enum reader_op op, const char *arg)
{
    GtkWidget *b =
        action(box, name, op == reader_info ? "primary" : "link", G_CALLBACK(reader_clicked), v);
    g_object_set_data(G_OBJECT(b), "operation", GINT_TO_POINTER(op));
    g_object_set_data_full(G_OBJECT(b), "argument", g_strdup(arg), g_free);
    return b;
}

/* A selected file changes the inspector operation but the table must
 * continue with the query that produced it, even when seeking to zero. */
static void extend_rows(struct page *p, GtkWidget *list, guint64 first)
{
    (void)p;
    struct catalog_view *v = g_object_get_data(G_OBJECT(list), "catalog");
    enum reader_op op = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(list), "operation"));
    if (v->child) {
        cc_rows_finished(list);
        return;
    }
    v->offset = first;
    read_catalog(v, op, NULL, TRUE);
    if (v->child)
        g_object_set_data_full(G_OBJECT(v->child), "reader-list", g_object_ref(list), g_object_unref);
    else
        cc_rows_problem(list, NULL);
}

static void catalog_rows(struct catalog_view *v, GtkWidget *list, GtkWidget *rows,
                         guint64 total, cc_fetch_rows fetch)
{
    guint count = 0;
    for (GtkWidget *w = gtk_widget_get_first_child(rows); w; w = gtk_widget_get_next_sibling(w))
        ++count;
    if (list) {
        cc_rows_update(list, rows, v->offset, count);
    } else {
        g_object_set_data(G_OBJECT(rows), "operation", GINT_TO_POINTER(v->op));
        g_object_set_data(G_OBJECT(rows), "catalog", v);
        cc_rows_aux(NULL, v->table, rows, total, 0, count, fetch);
    }
}

static void property(GtkWidget *box, const char *key, const char *value)
{
    GtkWidget *line = row(box, 12);
    caption(line, "small", "%s", key);
    g_autofree char *display = cc_display_path(value);
    GtkWidget *text = stretch(caption(line, "mono", "%s", display));
    gtk_label_set_max_width_chars(GTK_LABEL(text), 46);
    gtk_label_set_selectable(GTK_LABEL(text), TRUE);
}

static void invalidate_comparison(GtkEditable *entry, gpointer data)
{
    struct catalog_view *v = data;
    if (GTK_WIDGET(entry) == v->archive_root && !v->compared_live)
        return;
    if (v->child && (v->op == reader_reconcile || v->op == reader_reverify))
        cancel_reader(v->cancel, v);
    if (v->project_publication) {
        g_clear_pointer(&v->project_publication, g_free);
        clear_box(v->table);
        clear_box(v->properties);
        gtk_label_set_text(GTK_LABEL(v->status), "The selection changed. Compare the project again.");
    }
}

static gboolean audit_times(const struct catalog_view *v)
{
    return v->payload_times && gtk_check_button_get_active(GTK_CHECK_BUTTON(v->payload_times));
}

static void invalidate_payload(GtkWidget *entry, gpointer data)
{
    struct catalog_view *v = data;
    if (v->payload_result)
        clear_box(v->payload_result);
    if (v->op == reader_payload || v->op == reader_payloads) {
        if (v->child)
            cancel_reader(v->cancel, v);
        gtk_label_set_text(GTK_LABEL(v->status), entry == v->archive_root
            ? "Root changed. Check the file bytes again."
            : "Time check changed. Run a fresh check.");
    }
}

static void payload_hint(GtkWidget *box, const char *text)
{
    GtkLabel *hint = GTK_LABEL(caption(box, "sub", "%s", text));
    gtk_label_set_ellipsize(hint, PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(hint, TRUE);
    gtk_label_set_max_width_chars(hint, 40);
}

static void payload_report(struct catalog_view *v, const char *response, gboolean success)
{
    if (!v->payload_result || !response || !*response)
        return;
    GtkWidget *box = v->payload_result;
    gboolean folder = FALSE;
    const char *heading = audit_times(v)
        ? (success ? "Last byte and time check" : "Last byte and time check needs attention")
        : (success ? "Last byte check" : "Last byte check needs attention");
    caption(box, success ? "strong" : "gold", "%s", heading);
    g_auto(GStrv) lines = g_strsplit(response, "\n", -1);
    for (guint i = 0; lines[i]; ++i) {
        size_t n = strlen(lines[i]);
        if (n && lines[i][n - 1] == '\r')
            lines[i][n - 1] = 0;
        g_auto(GStrv) part = fields(lines[i], 2);
        if (!part)
            continue;
        if (!strcmp(part[0], "folder")) {
            folder = TRUE;
            property(box, "Folder and subfolders", part[1]);
            continue;
        }
        property(box, part[0], part[1]);
        if (!strcmp(part[0], "first_failure")) {
            const char *raw = strchr(lines[i], '\t');
            if (raw)
                reader_button(v, box, "Inspect first failure", reader_show, raw + 1);
        }
    }
    if (v->op == reader_payloads && !folder)
        property(box, "Scope", "Entire archive");
}

static void draft_continue(GtkWidget *button, gpointer data);

static gboolean active_base(const struct catalog_view *v)
{
    return v->project && v->base_file && !g_strcmp0(v->file, v->base_file) &&
           !g_strcmp0(v->token, v->base_token);
}

static void launch_copy(gpointer data, const char *const *args, gboolean reviewed)
{
    struct catalog_view *v = data;
    if (v->project && v->token && !v->child)
        launch_reader(v, args, reviewed ? reader_copy_create : reader_copy_review);
}

static void launch_relocate(gpointer data, const char *archive_path, const char *from, const char *to,
                            const char *ticket)
{
    struct catalog_view *v = data;
    if (!v->ledger || !v->token || v->child)
        return;
    const char *args[] = {v->reader, ticket ? "relocate" : "review-relocate", archive_path, v->token,
                          from, to, ticket, NULL};
    launch_reader(v, args, ticket ? reader_relocate : reader_relocate_review);
    if (!v->child)
        cc_win_relocate_result(v->relocate, NULL, !ticket, FALSE);
}

static void relocate_selected(GtkWidget *button, gpointer data)
{
    (void)button;
    struct catalog_view *v = data;
    cc_win_relocate_prefill(v->relocate, v->item);
}

static void launch_restore(gpointer data, const char *archive_path, const char *id,
                           const char *target, const char *scope, const char *ticket)
{
    struct catalog_view *v = data;
    if (!v->ledger || !v->token || v->child)
        return;
    const char *args[12] = {v->reader, "--publication", v->token,
                            ticket ? "archive-restore" : "archive-restore-check",
                            v->file, archive_path, id, target};
    size_t i = 8;
    if (ticket)
        args[i++] = ticket;
    if (*scope)
        args[i++] = scope;
    launch_reader(v, args, ticket ? reader_restore_create : reader_restore_review);
}

static void show_summary(struct catalog_view *v, char **lines)
{
    GtkWidget *box = v->summary;
    gboolean draft = FALSE, unbound = FALSE;
    int undo = 0, redo = 0;
    g_autofree char *title = NULL;
    if (v->ledger) {
        caption(box, "strong", "Optional live check");
        GtkWidget *line = row(box, 6);
        v->archive_root = input(line, "Local archive root", "");
        choose(line, v->archive_root, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        v->payload_times = put(box, gtk_check_button_new_with_label("Also check file times"), NULL);
        g_signal_connect(v->payload_times, "toggled", G_CALLBACK(invalidate_payload), v);
        reader_button(v, box, "Check all file bytes", reader_payloads, NULL);
        payload_hint(box, "Requires this exact active ledger. Optional time checks compare "
                          "modification and recorded creation times at 100 ns precision "
                          "for a file, folder or the entire archive.");
        v->payload_result = column(box, 4);
        g_signal_connect(v->archive_root, "changed", G_CALLBACK(invalidate_payload), v);
        v->restore = cc_win_restore_form(box, v->archive_root, launch_restore, v);
        v->relocate = cc_win_relocate_form(box, v->archive_root, launch_relocate, v);
        caption(box, "strong", "Compare an approved project");
        GtkWidget *plan = row(box, 6);
        v->approved_project = input(plan, "Project bound to this archive", "");
        choose(plan, v->approved_project, GTK_FILE_CHOOSER_ACTION_OPEN);
        reader_button(v, box, "Compare saved plan", reader_reconcile, NULL);
        reader_button(v, box, "Recheck plan bytes", reader_reverify, NULL);
        caption(box, "sub", "Saved records are offline. Live checks use the chosen root above.");
        g_signal_connect(v->approved_project, "changed", G_CALLBACK(invalidate_comparison), v);
        g_signal_connect(v->archive_root, "changed", G_CALLBACK(invalidate_comparison), v);
    }
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 2);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "publication"))
            replace(&v->token, entry[1]);
        if (!strcmp(entry[0], "undo"))
            undo = atoi(entry[1]);
        if (!strcmp(entry[0], "redo"))
            redo = atoi(entry[1]);
        if (!strcmp(entry[0], "state"))
            draft = !strcmp(entry[1], "draft");
        if (!strcmp(entry[0], "archive"))
            unbound = !*entry[1];
        if (!strcmp(entry[0], "windows_refresh")) {
            v->can_reuse = !strcmp(entry[1], "incremental or rehash");
            v->can_refresh = v->can_reuse || !strcmp(entry[1], "rehash");
        }
        if (!strcmp(entry[0], "label")) {
            g_autofree char *display = cc_display_path(entry[1]);
            caption(box, "title", "%s", display);
            replace(&title, display);
        } else if (!strcmp(entry[0], "logical_bytes") || !strcmp(entry[0], "distinct_bytes") ||
                   !strcmp(entry[0], "planned_bytes")) {
            g_autofree char *size = size_text(entry[1]);
            property(box, v->project ? "PLANNED" :
                     !strcmp(entry[0], "logical_bytes") ? "LOGICAL" : "DISTINCT", size);
        } else
            property(box, entry[0], entry[1]);
    }
    if (v->token && !v->ledger)
        cc_win_compare_offer(v->comparison, box, v->file, v->token, title, v->project);
    if (v->project && !draft && v->token) {
        v->copy = cc_win_copy_form(box, v->reader, v->file, v->token, unbound, launch_copy, v);
        for (guint i = 0; i < v->draft_sources->len; ++i) {
            struct draft_link *link = g_ptr_array_index(v->draft_sources, i);
            cc_win_copy_source(v->copy, link->placements->pdata[0], link->placements->pdata[1]);
        }
    }
    if (v->project && draft && unbound) {
        GtkWidget *use = action(box, "Continue open draft", "border", G_CALLBACK(draft_continue), v);
        g_object_set_data_full(G_OBJECT(use), "title", g_steal_pointer(&title), g_free);
        g_object_set_data(G_OBJECT(use), "undo", GINT_TO_POINTER(undo));
        g_object_set_data(G_OBJECT(use), "redo", GINT_TO_POINTER(redo));
    }
}

/* Each group owns the selected filename and publication, followed by
 * original/destination pairs in the lossless reader representation.
 * Opening a different file never silently retargets these choices. */
static void free_draft_link(gpointer data)
{
    struct draft_link *link = data;
    g_ptr_array_unref(link->placements);
    g_ptr_array_unref(link->choices);
    g_free(link);
}

static void invalidate_draft(GtkWidget *widget, gpointer data)
{
    struct catalog_view *v = data;
    if (v->child && (v->op == reader_draft_review || v->op == reader_approval_review ||
                     v->op == reader_replacement_review || v->op == reader_link_review))
        cancel_reader(v->cancel, v);
    v->draft_ready = FALSE;
    g_clear_pointer(&v->approval_token, g_free);
    g_clear_pointer(&v->change_token, g_free);
    g_clear_pointer(&v->change_dest, g_free);
    gtk_widget_set_visible(v->draft_change, FALSE);
    gtk_button_set_label(GTK_BUTTON(v->draft_approval), "Validate for approval");
    gtk_button_set_label(GTK_BUTTON(v->draft_confirm), "Review draft");
    gtk_label_set_text(GTK_LABEL(v->draft_totals), "");
    if (widget && g_object_get_data(G_OBJECT(widget), "group")) {
        GPtrArray *group = g_object_get_data(G_OBJECT(widget), "group");
        guint item = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(widget), "item"));
        g_free(group->pdata[item]);
        group->pdata[item] = g_strdup(gtk_editable_get_text(GTK_EDITABLE(widget)));
    }
}

static void draft_rows(struct catalog_view *v);

static void draft_continue(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    if (v->base_file && !active_base(v)) {
        gtk_label_set_text(GTK_LABEL(v->status),
                           "Remove the previous base from the draft before switching projects.");
        return;
    }
    replace(&v->base_file, v->file);
    replace(&v->base_token, v->token);
    replace(&v->base_title, g_object_get_data(G_OBJECT(button), "title"));
    v->base_undo = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "undo"));
    v->base_redo = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "redo"));
    gtk_expander_set_expanded(GTK_EXPANDER(v->scan), FALSE);
    gtk_expander_set_expanded(GTK_EXPANDER(v->draft), TRUE);
    if (!*gtk_editable_get_text(GTK_EDITABLE(v->draft_name)))
        gtk_editable_set_text(GTK_EDITABLE(v->draft_name), v->base_title);
    draft_rows(v);
    v->offset = 0;
    read_catalog(v, reader_sources, NULL, FALSE);
}

static void draft_edit(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    if (!active_base(v))
        return;
    GtkWidget *entry = g_object_get_data(G_OBJECT(button), "move");
    const char *to = entry ? gtk_editable_get_text(GTK_EDITABLE(entry)) : NULL;
    if (to && (!*to || !strcmp(to, v->item))) {
        gtk_label_set_text(GTK_LABEL(v->status), "Type a different virtual destination first.");
        return;
    }
    g_ptr_array_add(v->draft_edits, g_strdup(v->item));
    g_ptr_array_add(v->draft_edits, g_strdup(to));
    draft_rows(v);
    gtk_expander_set_expanded(GTK_EXPANDER(v->draft), TRUE);
    gtk_label_set_text(GTK_LABEL(v->status), "Queued for the new version. Review the draft before saving.");
}

static void draft_new_folder(GtkWidget *button, gpointer data)
{
    (void)button;
    struct catalog_view *v = data;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(v->draft_folder));
    if (!*path) {
        gtk_label_set_text(GTK_LABEL(v->status), "Type a relative virtual folder path first.");
        return;
    }
    g_ptr_array_add(v->draft_edits, NULL);
    g_ptr_array_add(v->draft_edits, g_strdup(path));
    gtk_editable_set_text(GTK_EDITABLE(v->draft_folder), "");
    draft_rows(v);
}

static void draft_clear_base(struct catalog_view *v)
{
    g_clear_pointer(&v->base_file, g_free);
    g_clear_pointer(&v->base_token, g_free);
    g_clear_pointer(&v->base_title, g_free);
    g_ptr_array_set_size(v->draft_edits, 0);
    g_ptr_array_set_size(v->draft_preferences, 0);
    v->draft_steps = 0;
}

static void draft_remove(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    GPtrArray *group = g_object_get_data(G_OBJECT(button), "group");
    guint item = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "item"));
    struct draft_link *link = g_object_get_data(G_OBJECT(button), "link");
    if (link && !group)
        g_ptr_array_remove_index(link->choices, item);
    else if (group == v->draft_preferences)
        g_ptr_array_remove_index(group, item);
    else if (!group)
        draft_clear_base(v);
    else if (item || group == v->draft_edits)
        g_ptr_array_remove_range(group, item, 2);
    else
        g_ptr_array_remove(v->draft_sources, link);
    draft_rows(v);
}

static void draft_step(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    int step = g_object_get_data(G_OBJECT(button), "redo") ? 1 : -1;
    v->draft_steps = CLAMP(v->draft_steps + step, -v->base_undo, v->base_redo);
    draft_rows(v);
}

static void draft_goal_changed(GObject *owner, GParamSpec *param, gpointer data)
{
    (void)owner;
    (void)param;
    invalidate_draft(NULL, data);
}

static void draft_rows(struct catalog_view *v)
{
    invalidate_draft(NULL, v);
    clear_box(v->draft_list);
    gtk_widget_set_visible(v->draft_approval, v->base_file != NULL);
    gtk_widget_set_visible(v->draft_update, v->base_file != NULL);
    if (v->base_file) {
        GtkWidget *base = row(v->draft_list, 6);
        stretch(caption(base, "strong", "Continue    %s", v->base_file));
        action(base, "Remove base and edits", "link", G_CALLBACK(draft_remove), v);
        if (v->base_undo || v->base_redo) {
            GtkWidget *line = row(v->draft_list, 6);
            GtkWidget *undo = action(line, "Undo saved edit", "link", G_CALLBACK(draft_step), v);
            GtkWidget *redo = action(line, "Redo saved edit", "link", G_CALLBACK(draft_step), v);
            g_object_set_data(G_OBJECT(redo), "redo", GINT_TO_POINTER(1));
            gtk_widget_set_sensitive(undo, v->draft_steps > -v->base_undo);
            gtk_widget_set_sensitive(redo, v->draft_steps < v->base_redo);
            if (v->draft_steps)
                caption(line, "strong", "%s %d before new edits",
                        v->draft_steps > 0 ? "Redo" : "Undo", ABS(v->draft_steps));
            else
                caption(line, "sub", "%d undo    /    %d redo", v->base_undo, v->base_redo);
        }
        caption(v->draft_list, "sub", "Confirm every original catalog under Source contributions, "
                                     "or open the matching catalog and attach it here.");
    }
    for (guint i = 0; i < v->draft_edits->len; i += 2) {
        const char *from = v->draft_edits->pdata[i];
        const char *to = v->draft_edits->pdata[i + 1];
        GtkWidget *line = row(v->draft_list, 6);
        stretch(caption(line, "mono", "%s    →    %s", from ? from : "New folder",
                        to ? to : "Omit from new draft"));
        GtkWidget *undo = action(line, "Undo choice", "link", G_CALLBACK(draft_remove), v);
        g_object_set_data(G_OBJECT(undo), "group", v->draft_edits);
        g_object_set_data(G_OBJECT(undo), "item", GUINT_TO_POINTER(i));
    }
    for (guint i = 0; i < v->draft_preferences->len; ++i) {
        char **pick = v->draft_preferences->pdata[i];
        GtkWidget *line = row(v->draft_list, 6);
        stretch(caption(line, "mono", "Metadata for %s    ←    %s    /    %s",
                        pick[0], pick[1], pick[2]));
        GtkWidget *drop = action(line, "Remove preference", "link", G_CALLBACK(draft_remove), v);
        g_object_set_data(G_OBJECT(drop), "group", v->draft_preferences);
        g_object_set_data(G_OBJECT(drop), "item", GUINT_TO_POINTER(i));
    }
    for (guint i = 0; i < v->draft_sources->len; ++i) {
        struct draft_link *link = v->draft_sources->pdata[i];
        GPtrArray *group = link->placements;
        for (guint j = 0; j < group->len; j += 2) {
            GtkWidget *line = row(v->draft_list, 6);
            const char *path = group->pdata[j];
            GtkWidget *name = caption(line, j ? "mono" : "strong", "%s", path);
            gtk_label_set_selectable(GTK_LABEL(name), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(name), 45);
            if (j) {
                GtkWidget *dest = input(line, "Virtual output path", group->pdata[j + 1]);
                g_object_set_data(G_OBJECT(dest), "group", group);
                g_object_set_data(G_OBJECT(dest), "item", GUINT_TO_POINTER(j + 1));
                g_signal_connect(dest, "changed", G_CALLBACK(invalidate_draft), v);
            } else {
                stretch(name);
            }
            GtkWidget *drop = action(line, j ? "Remove choice" : "Detach from draft", "link",
                                     G_CALLBACK(draft_remove), v);
            g_object_set_data(G_OBJECT(drop), "link", link);
            g_object_set_data(G_OBJECT(drop), "group", group);
            g_object_set_data(G_OBJECT(drop), "item", GUINT_TO_POINTER(j));
        }
        for (guint j = 0; j < link->choices->len; ++j) {
            GtkWidget *line = row(v->draft_list, 6);
            char **entry = link->choices->pdata[j];
            g_autofree char *description = g_strjoinv("    /    ", entry + 1);
            stretch(caption(line, "mono", "%s    /    %s", entry[0] + 2, description));
            GtkWidget *drop = action(line, "Remove decision", "link", G_CALLBACK(draft_remove), v);
            g_object_set_data(G_OBJECT(drop), "link", link);
            g_object_set_data(G_OBJECT(drop), "item", GUINT_TO_POINTER(j));
        }
    }
    if (!v->base_file && !v->draft_sources->len)
        caption(v->draft_list, "sub", "Attach an open catalog, or select a file or folder in "
                                      "Recorded details. You can also create an empty draft.");
}

static void draft_add(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    const char *recorded = g_object_get_data(G_OBJECT(button), "saved-file");
    const char *file = recorded ? recorded : v->file;
    const char *token = recorded ? g_object_get_data(G_OBJECT(button), "saved-token") : v->token;
    if (!token || (recorded ? !active_base(v) : v->project) || v->ledger || v->child)
        return;
    gtk_expander_set_expanded(GTK_EXPANDER(v->scan), FALSE);
    gtk_expander_set_expanded(GTK_EXPANDER(v->draft), TRUE);
    GtkWidget *choice = g_object_get_data(G_OBJECT(button), "decision");
    guint action_index = choice ? gtk_drop_down_get_selected(GTK_DROP_DOWN(choice)) : 0;
    GtkWidget *label_input = g_object_get_data(G_OBJECT(button), "label-entry");
    const char *name = label_input ? gtk_editable_get_text(GTK_EDITABLE(label_input)) : NULL;
    if (choice && action_index >= 2 && (!name || !*name)) {
        gtk_label_set_text(GTK_LABEL(v->status), "Enter a tag or collection name first.");
        return;
    }
    struct draft_link *link = NULL;
    for (guint i = 0; i < v->draft_sources->len; ++i) {
        struct draft_link *candidate = v->draft_sources->pdata[i];
        GPtrArray *current = candidate->placements;
        if (!strcmp(current->pdata[0], file)) {
            if (strcmp(current->pdata[1], token)) {
                gtk_label_set_text(GTK_LABEL(v->status),
                                   "Catalog changed. Detach the prior selection before adding it again.");
                return;
            }
            link = candidate;
            break;
        }
    }
    if (!link) {
        link = g_new0(struct draft_link, 1);
        link->placements = g_ptr_array_new_with_free_func(g_free);
        link->choices = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
        g_ptr_array_add(link->placements, g_strdup(file));
        g_ptr_array_add(link->placements, g_strdup(token));
        g_ptr_array_add(v->draft_sources, link);
    }
    GPtrArray *group = link->placements;
    if (choice) {
        const char *op = action_index == 0 ? "--review" : action_index == 1 ? "--reject" :
                         action_index % 2 ? "--collection" : "--tag";
        char **entry = g_new0(char *, 6);
        entry[0] = g_strdup(op);
        entry[1] = g_strdup(v->item);
        if (action_index >= 2) {
            entry[2] = g_strdup(action_index >= 4 ? "content" : "path");
            entry[3] = g_strdup(name);
        }
        entry[action_index >= 2 ? 4 : 2] = g_strdup(g_object_get_data(G_OBJECT(button), "state"));
        g_ptr_array_add(link->choices, entry);
    } else if (!recorded && button != v->draft_attach) {
        for (guint j = 2; j < group->len; j += 2) {
            if (!strcmp(group->pdata[j], v->item)) {
                gtk_label_set_text(GTK_LABEL(v->status), "This path is already in your selection.");
                return;
            }
        }
        g_ptr_array_add(group, g_strdup(v->item));
        g_ptr_array_add(group, g_strdup(v->item));
    }
    draft_rows(v);
    gtk_label_set_text(GTK_LABEL(v->status), "Draft selection updated. Review before creating a project.");
}

static void draft_result(struct catalog_view *v, char **lines)
{
    g_autoptr(GString) result = g_string_new(NULL);
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) entry = g_strsplit(lines[i], "\t", -1);
        guint count = g_strv_length(entry);
        if (count == 5 && !strcmp(entry[0], "draft")) {
            g_autofree char *size = size_text(entry[3]);
            g_string_append_printf(result, "%s sources    /    %s placements    /    %s\n"
                                   "%s repeated selections already covered (up to 20 shown)",
                                   entry[1], entry[2], size, entry[4]);
            v->draft_ready = TRUE;
        } else if (count == 2 && !strcmp(entry[0], "decisions")) {
            g_string_append_printf(result, "\n%s saved review decisions and labels", entry[1]);
        } else if (count == 5 && !strcmp(entry[0], "history")) {
            g_string_append_printf(result, "%s    %s    /    %s placements    /    %s\n",
                                   entry[1], entry[2], entry[3], entry[4]);
        } else if (count == 6 && !strcmp(entry[0], "result")) {
            g_autofree char *size = size_text(entry[5]);
            g_string_append_printf(result, "\n%s files    /    %s folders    /    %s empty files"
                                   "\n%s omitted    /    %s newly selected before deduplication",
                                   entry[1], entry[2], entry[3], entry[4], size);
        } else if (count == 3 && !strcmp(entry[0], "omitted")) {
            g_string_append_printf(result, "\nOmitted    %s    %s", entry[1], entry[2]);
        } else if (count == 3 && !strcmp(entry[0], "covered")) {
            g_string_append_printf(result, "\n%s   →   %s", entry[1], entry[2]);
        }
    }
    if (v->draft_ready) {
        gtk_label_set_text(GTK_LABEL(v->draft_totals), result->str);
        gtk_button_set_label(GTK_BUTTON(v->draft_confirm), "Create draft");
        gtk_label_set_text(GTK_LABEL(v->status),
                           "Review the selections. Create draft writes only a new project file.");
    } else {
        gtk_label_set_text(GTK_LABEL(v->status), "The reader did not confirm the draft.");
    }
}

static void approval_result(struct catalog_view *v, const char *response, gboolean success)
{
    if (!response)
        return;
    g_auto(GStrv) lines = g_strsplit(response, "\n", -1);
    g_autoptr(GString) result = g_string_new("Offline validation");
    for (guint i = 0; lines[i]; ++i) {
        size_t n = strlen(lines[i]);
        if (n && lines[i][n - 1] == '\r')
            lines[i][n - 1] = 0;
        g_auto(GStrv) entry = g_strsplit(lines[i], "\t", -1);
        guint count = g_strv_length(entry);
        if (count == 11 && !strcmp(entry[0], "validation")) {
            g_string_append_printf(result, "\n%s ready    /    %s blocked    /    %s folders"
                                   " (%s virtual)    /    %s empty files"
                                   "\n%s recorded paths    /    %s metadata bytes    /    %s partial"
                                   "\n%s need a live source    /    %s have alternate sources",
                                   entry[1], entry[2], entry[3], entry[4], entry[5],
                                   entry[6], entry[7], entry[8], entry[9], entry[10]);
        } else if (count == 5 && !strcmp(entry[0], "dependency")) {
            g_string_append_printf(result, "\n%s    /    %s chosen    /    %s available in catalog",
                                   entry[1], entry[2], entry[3]);
        } else if (count == 6 && !strcmp(entry[0], "invalid")) {
            g_string_append_printf(result, "\nBlocked    %s    /    %s    /    %s",
                                   entry[1], entry[3], entry[4]);
        } else if (count == 2 && !strcmp(entry[0], "planned_bytes")) {
            g_autofree char *size = size_text(entry[1]);
            g_string_append_printf(result, "\nPlanned size    %s", size);
        } else if (success && count == 2 && !strcmp(entry[0], "review") && strlen(entry[1]) == 64) {
            replace(&v->approval_token, entry[1]);
        }
    }
    gtk_label_set_text(GTK_LABEL(v->draft_totals), result->str);
    if (v->approval_token) {
        gtk_button_set_label(GTK_BUTTON(v->draft_approval), "Approve as new file");
        gtk_label_set_text(GTK_LABEL(v->status),
                           "Review this plan. Approval saves a new project only. "
                           "Source and destination files were not checked.");
    } else if (success) {
        gtk_label_set_text(GTK_LABEL(v->status), "The reader did not confirm the approval review.");
    }
}

static void change_result(struct catalog_view *v, char **lines)
{
    gboolean update = v->op == reader_link_review;
    g_autoptr(GString) result = g_string_new(update ? "Review catalog change" : "Review changed file");
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) entry = g_strsplit(lines[i], "\t", -1);
        if (g_strv_length(entry) != 2)
            continue;
        if (!strcmp(entry[0], "review") && strlen(entry[1]) == 64) {
            replace(&v->change_token, entry[1]);
            continue;
        }
        for (char *ch = entry[0]; *ch; ++ch)
            if (*ch == '_')
                *ch = ' ';
        g_string_append_printf(result, "\n%s    %s", entry[0], entry[1]);
    }
    gtk_label_set_text(GTK_LABEL(v->draft_totals), result->str);
    if (v->change_token) {
        gtk_button_set_label(GTK_BUTTON(v->draft_change),
                             update ? "Save new catalog link" : "Replace in new draft");
        gtk_widget_set_visible(v->draft_change, TRUE);
        gtk_label_set_text(GTK_LABEL(v->status), update
                ? "Review this source and up to 100 affected paths. The new draft clears "
                  "its live binding and keeps the existing planned content."
                : "Review the new hash, metadata and byte totals. A replacement needs new approval.");
    } else {
        gtk_label_set_text(GTK_LABEL(v->status),
                           "The plan already includes the current content. Review the outdated placement.");
    }
}

static void review_saved_draft(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    const char *file = gtk_editable_get_text(GTK_EDITABLE(v->draft_file));
    if (!v->base_file || !g_path_is_absolute(file)) {
        gtk_label_set_text(GTK_LABEL(v->status), "Continue a saved draft and choose a new project path.");
        return;
    }
    gboolean edited = v->draft_edits->len || v->draft_steps || v->draft_preferences->len ||
                      gtk_drop_down_get_selected(GTK_DROP_DOWN(v->draft_goal)) ||
                      g_strcmp0(v->base_title, gtk_editable_get_text(GTK_EDITABLE(v->draft_name))) ||
                      *gtk_editable_get_text(GTK_EDITABLE(v->draft_notes)) ||
                      *gtk_editable_get_text(GTK_EDITABLE(v->draft_folder));
    gboolean change = button != v->draft_approval;
    gboolean confirm = change ? button == v->draft_change : v->approval_token != NULL;
    gboolean update = button == v->draft_update || (change && confirm && !v->change_dest);
    if (change && !update && !confirm && (!active_base(v) || !v->item))
        return;
    if (change && confirm && !v->change_token)
        return;
    if (!confirm) {
        invalidate_draft(NULL, v);
        if (change && !update)
            replace(&v->change_dest, v->item);
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, v->reader);
    if (update)
        g_ptr_array_add(args, confirm ? "change-draft-catalog" : "review-catalog-change");
    else if (change)
        g_ptr_array_add(args, confirm ? "replace-draft" : "review-replacement");
    else
        g_ptr_array_add(args, confirm ? "approve-draft" : "review-approval");
    g_ptr_array_add(args, v->base_file);
    g_ptr_array_add(args, v->base_token);
    g_ptr_array_add(args, (gpointer)file);
    if (change && !update)
        g_ptr_array_add(args, v->change_dest);
    if (confirm)
        g_ptr_array_add(args, change ? v->change_token : v->approval_token);
    for (guint i = 0; i < v->draft_sources->len; ++i) {
        struct draft_link *link = v->draft_sources->pdata[i];
        GPtrArray *group = link->placements;
        edited |= group->len != 2 || link->choices->len;
        g_ptr_array_add(args, "--catalog");
        g_ptr_array_add(args, group->pdata[0]);
        g_ptr_array_add(args, group->pdata[1]);
    }
    if (edited) {
        gtk_label_set_text(GTK_LABEL(v->status),
                           "Save the changes as a draft before validating for approval.");
        return;
    }
    g_ptr_array_add(args, NULL);
    gtk_expander_set_expanded(GTK_EXPANDER(v->draft), TRUE);
    enum reader_op op = update ? (confirm ? reader_link_create : reader_link_review)
                        : change ? (confirm ? reader_replacement_create : reader_replacement_review)
                                 : (confirm ? reader_approval_create : reader_approval_review);
    launch_reader(v, (const char *const *)args->pdata, op);
    if (confirm)
        invalidate_draft(NULL, v);
}

static void review_draft(GtkWidget *button, gpointer data)
{
    (void)button;
    struct catalog_view *v = data;
    const char *file = gtk_editable_get_text(GTK_EDITABLE(v->draft_file));
    const char *name = gtk_editable_get_text(GTK_EDITABLE(v->draft_name));
    if (v->approval_token || v->change_token)
        invalidate_draft(NULL, v);
    if (!*name || !g_path_is_absolute(file)) {
        gtk_label_set_text(GTK_LABEL(v->status), "Choose a project title and an unused absolute filename.");
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, v->reader);
    g_ptr_array_add(args, v->draft_ready ? "new-draft" : "preview-draft");
    g_ptr_array_add(args, (gpointer)file);
    g_ptr_array_add(args, (gpointer)name);
    if (v->base_file) {
        g_ptr_array_add(args, "--from");
        g_ptr_array_add(args, v->base_file);
        g_ptr_array_add(args, v->base_token);
    }
    g_autofree char *steps = g_strdup_printf("%d", ABS(v->draft_steps));
    if (v->draft_steps) {
        g_ptr_array_add(args, v->draft_steps > 0 ? "--redo" : "--undo");
        g_ptr_array_add(args, steps);
    }
    static char *const goals[] = {NULL, "all", "subset", "decide"};
    guint goal = gtk_drop_down_get_selected(GTK_DROP_DOWN(v->draft_goal));
    if (goal && goal < G_N_ELEMENTS(goals)) {
        g_ptr_array_add(args, "--goal");
        g_ptr_array_add(args, goals[goal]);
    }
    const char *notes = gtk_editable_get_text(GTK_EDITABLE(v->draft_notes));
    if (*notes) {
        g_ptr_array_add(args, "--notes");
        g_ptr_array_add(args, (gpointer)notes);
    }
    for (guint i = 0; i < v->draft_edits->len; i += 2) {
        char *from = v->draft_edits->pdata[i];
        char *to = v->draft_edits->pdata[i + 1];
        g_ptr_array_add(args, !from ? "--folder" : to ? "--move" : "--remove");
        if (from)
            g_ptr_array_add(args, from);
        if (to)
            g_ptr_array_add(args, to);
    }
    for (guint i = 0; i < v->draft_preferences->len; ++i) {
        char **pick = v->draft_preferences->pdata[i];
        g_ptr_array_add(args, "--prefer");
        for (guint j = 0; pick[j]; ++j)
            g_ptr_array_add(args, pick[j]);
    }
    for (guint i = 0; i < v->draft_sources->len; ++i) {
        struct draft_link *link = v->draft_sources->pdata[i];
        GPtrArray *group = link->placements;
        for (guint j = 0; j < group->len; j += 2) {
            g_ptr_array_add(args, j ? "--place" : "--catalog");
            g_ptr_array_add(args, group->pdata[j]);
            g_ptr_array_add(args, group->pdata[j + 1]);
        }
        for (guint j = 0; j < link->choices->len; ++j) {
            char **entry = link->choices->pdata[j];
            for (guint k = 0; entry[k]; ++k)
                g_ptr_array_add(args, entry[k]);
        }
    }
    g_ptr_array_add(args, NULL);
    launch_reader(v, (const char *const *)args->pdata,
                  v->draft_ready ? reader_draft_create : reader_draft_review);
    if (v->draft_ready)
        invalidate_draft(NULL, v);
}

static void draft_form(struct catalog_view *v)
{
    v->draft_sources = g_ptr_array_new_with_free_func(free_draft_link);
    v->draft_edits = g_ptr_array_new_with_free_func(g_free);
    v->draft_preferences = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    v->draft = put(v->body, gtk_expander_new("New project and virtual output"), NULL);
    GtkWidget *form = column(NULL, 5);
    gtk_expander_set_child(GTK_EXPANDER(v->draft), form);
    GtkWidget *line = row(form, 6);
    v->draft_name = input(line, "Project title", "");
    v->draft_file = input(line, "Unused .ccp outside the sources", "");
    choose(line, v->draft_file, GTK_FILE_CHOOSER_ACTION_SAVE);
    v->draft_attach = action(line, "Attach open catalog", "border", G_CALLBACK(draft_add), v);
    gtk_widget_set_sensitive(v->draft_attach, FALSE);
    v->draft_confirm = action(line, "Review draft", "primary", G_CALLBACK(review_draft), v);
    GtkWidget *extras = row(form, 6);
    v->draft_notes = input(extras, "Project notes (blank keeps existing notes)", "");
    v->draft_folder = input(extras, "New virtual folder path", "");
    action(extras, "Add virtual folder", "border", G_CALLBACK(draft_new_folder), v);
    v->draft_approval = action(extras, "Validate for approval", "border", G_CALLBACK(review_saved_draft), v);
    GtkWidget *policy = row(form, 6);
    static const char *const goals[] = {"Keep goal", "All content", "Selected subset", "Decide later", NULL};
    v->draft_update = action(policy, "Review catalog change", "border", G_CALLBACK(review_saved_draft), v);
    v->draft_change = action(policy, "Replace in new draft", "primary", G_CALLBACK(review_saved_draft), v);
    caption(policy, "sub", "Project goal");
    v->draft_goal = put(policy, gtk_drop_down_new_from_strings(goals), NULL);
    g_signal_connect(v->draft_goal, "notify::selected", G_CALLBACK(draft_goal_changed), v);
    caption(policy, "sub", "Choose files and decisions in Recorded details. "
                           "Use / between folders and %%25 for a percent sign.");
    GtkWidget *columns = row(form, 8);
    v->draft_list = column(NULL, 4);
    gtk_widget_set_size_request(cc_file_scroll(scroll(columns, v->draft_list)), 350, 115);
    v->draft_totals = caption(NULL, "mono", "%s", "");
    gtk_label_set_selectable(GTK_LABEL(v->draft_totals), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(v->draft_totals), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(v->draft_totals), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(v->draft_totals), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(scroll(columns, v->draft_totals), 200, 115);
    g_signal_connect(v->draft_file, "changed", G_CALLBACK(invalidate_draft), v);
    g_signal_connect(v->draft_name, "changed", G_CALLBACK(invalidate_draft), v);
    g_signal_connect(v->draft_notes, "changed", G_CALLBACK(invalidate_draft), v);
    g_signal_connect(v->draft_folder, "changed", G_CALLBACK(invalidate_draft), v);
    draft_rows(v);
}

static void decision_controls(GtkWidget *box, struct catalog_view *v, gboolean content)
{
    GtkWidget *panel = put(box, gtk_expander_new("Project decisions"), NULL);
    GtkWidget *form = column(NULL, 5);
    gtk_expander_set_child(GTK_EXPANDER(panel), form);
    const char *kinds[] = {"Reviewed", "Reject path and descendants", "Tag this path",
                           "Collect this path", content ? "Tag matching content" : NULL,
                           "Collect matching content", NULL};
    GtkWidget *choice = put(form, gtk_drop_down_new_from_strings(kinds), NULL);
    GtkWidget *label_input = input(form, "Tag or collection name", "");
    for (int i = 0; i < 2; ++i) {
        GtkWidget *button = action(form, i ? "Clear in draft" : "Apply to draft", "border",
                                   G_CALLBACK(draft_add), v);
        g_object_set_data(G_OBJECT(button), "decision", choice);
        g_object_set_data(G_OBJECT(button), "label-entry", label_input);
        g_object_set_data(G_OBJECT(button), "state", i ? "off" : "on");
    }
    caption(form, "sub", "Applies to the new project file only. Rejecting a path can block "
                         "its placements at approval.");
}

static void show_file(struct catalog_view *v, char **lines)
{
    GtkWidget *box = v->properties;
    clear_box(box);
    if (v->project || v->ledger) {
        caption(box, "strong", v->ledger ? "Recorded archive placement" : "Planned placement");
        gboolean file = FALSE, complete = FALSE, nonempty = FALSE;
        for (guint i = 0; lines[i]; ++i) {
            g_auto(GStrv) part = fields(lines[i], 2);
            if (!part)
                continue;
            if (!strcmp(part[0], "SHA-512")) {
                cc_checksum_value(box, part[0], part[1]);
            } else {
                property(box, part[0], part[1]);
            }
            file |= !strcmp(part[0], "kind") && !strcmp(part[1], "file");
            nonempty |= !strcmp(part[0], "bytes") && strcmp(part[1], "0");
            complete |= !strcmp(part[0], "state") && !strcmp(part[1], "complete");
            if (!strcmp(part[0], "recorded_origins") && strcmp(part[1], "0"))
                reader_button(v, box, "Recorded originals", reader_locations, NULL);
        }
        if (active_base(v)) {
            if (file && nonempty)
                reader_button(v, box, "Compare metadata origins", reader_matches, NULL);
            if (file)
                action(box, "Review changed file", "border", G_CALLBACK(review_saved_draft), v);
            GtkWidget *dest = input(box, "Move to virtual path", "");
            GtkWidget *move = action(box, "Move in new draft", "border", G_CALLBACK(draft_edit), v);
            g_object_set_data(G_OBJECT(move), "move", dest);
            action(box, "Omit from new draft", "border", G_CALLBACK(draft_edit), v);
        }
        if (v->ledger && file && complete)
            reader_button(v, box, "Check this file's bytes", reader_payload, NULL);
        if (v->ledger && file && complete && nonempty)
            action(box, "Relocate this file", "border", G_CALLBACK(relocate_selected), v);
        caption(box, "sub", v->ledger
                ? "Recorded metadata. Byte checks appear separately under Optional live check."
                : "Saved project data only. Current source and archive contents are unknown.");
        return;
    }
    g_auto(GStrv) f = lines[0] ? fields(lines[0], 9) : NULL;
    if (!f)
        return;
    caption(box, "strong", "Recorded details");
    property(box, "Path", f[1]);
    property(box, "Reader path", v->item);
    if (!strcmp(f[0], "dir") || (!strcmp(f[0], "file") && atoi(f[3])))
        action(box, "Add to new draft", "border", G_CALLBACK(draft_add), v);
    decision_controls(box, v, atoi(f[3]) && strcmp(f[2], "0"));
    property(box, "Kind", f[0]);
    property(box, "Bytes", f[2]);
    gboolean windows_source = FALSE;
    for (guint i = 1; lines[i]; ++i) {
        windows_source |= g_str_has_prefix(lines[i], "windows_attributes\t");
    }
    property(box, windows_source ? "Projected mode" : "Mode", f[5]);
    if (windows_source) {
        property(box, "Ownership", "Local owner. Windows ACLs and alternate streams excluded.");
    } else {
        property(box, "UID", f[6]);
        property(box, "GID", f[7]);
    }
    property(box, "Modified (ns)", f[8]);
    if (atoi(f[3])) {
        cc_checksum_value(box, "SHA-512", f[4]);
        reader_button(v, box, "Known locations", reader_locations, NULL);
    } else if (!strcmp(f[0], "file"))
        caption(box, "gold", "Content unverified");
    if (!strcmp(f[0], "file"))
        cc_win_media_offer(box, v->reader, v->file, v->token, v->item,
                           atoi(f[3]) && strcmp(f[2], "0"), launch_media, v);
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 2);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "metadata_hex")) {
            caption(box, "sub", "%zu bytes of recorded attributes", strlen(entry[1]) / 2);
            continue;
        }
        property(box, entry[0],
                 !strcmp(entry[0], "btime_ns") && !strcmp(entry[1], "0") ? "Unknown" : entry[1]);
    }
}

static void show_ledger_rows(struct catalog_view *v, GtkWidget *list, GtkWidget *rows, char **lines)
{
    GtkWidget *box = rows;
    if (!list && v->op != reader_locations) {
        clear_box(v->properties);
        caption(v->properties, "strong", v->op == reader_sources ? "Recorded suppliers"
                                                                 : "Recorded changes");
        caption(v->properties, "sub", v->op == reader_sources
                ? "Supplied bytes count the original used for each recorded copy."
                : "Moves update the current mapping. Removed paths remain in the history.");
        caption(v->properties, "gold", "Current availability and payload integrity are unknown.");
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 4);
        if (!f)
            continue;
        GtkWidget *item = column(box, 4);
        gtk_widget_add_css_class(item, "pad");
        if (v->op == reader_sources && g_strv_length(f) >= 7) {
            property(item, "Source", *f[2] ? f[2] : f[1]);
            property(item, "ID", f[1]);
            property(item, "Root at scan", f[3]);
            property(item, "Original paths", f[4]);
            property(item, "Supplied", f[5]);
            property(item, "Supplied bytes", f[6]);
        } else if (v->op == reader_decisions) {
            property(item, "Action", f[0]);
            property(item, "From", f[1]);
            if (*f[2])
                property(item, "To", f[2]);
            property(item, "Time (Unix seconds)", f[3]);
        }
    }
}

static void draft_preference(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    char **choice = g_object_get_data(G_OBJECT(button), "preference");
    if (!active_base(v) || !choice || g_strcmp0(v->item, choice[0]))
        return;
    for (guint i = 0; i < v->draft_preferences->len; ++i) {
        char **other = v->draft_preferences->pdata[i];
        if (!strcmp(other[0], choice[0])) {
            g_ptr_array_remove_index(v->draft_preferences, i);
            break;
        }
    }
    g_ptr_array_add(v->draft_preferences, g_strdupv(choice));
    gtk_expander_set_expanded(GTK_EXPANDER(v->draft), TRUE);
    draft_rows(v);
    gtk_label_set_text(GTK_LABEL(v->status),
                       "Review the new metadata source. The virtual destination stays unchanged.");
}

static void show_matches(struct catalog_view *v, GtkWidget *rows, char **lines)
{
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 10);
        if (!entry)
            continue;
        g_auto(GStrv) raw = g_strsplit(lines[i], "\t", -1);
        GtkWidget *item = column(rows, 3);
        gtk_widget_add_css_class(item, "pad");
        property(item, "Source", *entry[2] ? entry[2] : entry[1]);
        property(item, "ID", entry[1]);
        property(item, "Path", entry[3]);
        property(item, "Mode", entry[4]);
        if (!strcmp(entry[9], "local"))
            property(item, "Owner", "Local owner");
        else {
            property(item, "UID", entry[5]);
            property(item, "GID", entry[6]);
        }
        property(item, "Modified (ns)", entry[7]);
        property(item, "Attribute bytes", entry[8]);
        if (!strcmp(entry[0], "eligible")) {
            GtkWidget *use = action(item, "Use this metadata", "border", G_CALLBACK(draft_preference), v);
            char *choice[] = {v->subject, entry[1], raw[3], NULL};
            g_object_set_data_full(G_OBJECT(use), "preference", g_strdupv(choice),
                                   (GDestroyNotify)g_strfreev);
        } else {
            property(item, "Status", !strcmp(entry[0], "incomplete") ? "Missing required metadata"
                                                                      : entry[0]);
        }
    }
}

static void show_project_rows(struct catalog_view *v, GtkWidget *list, GtkWidget *rows, char **lines)
{
    if (v->ledger && v->op != reader_locations) {
        show_ledger_rows(v, list, rows, lines);
        return;
    }
    GtkWidget *box = rows;
    if (!list && v->op == reader_sources) {
        clear_box(v->properties);
        caption(v->properties, "strong", "Reading these totals");
        caption(v->properties, "sub", "Selected counts preferred placements in the saved plan.");
        caption(v->properties, "sub", "Represented counts each payload once per source with "
                "recorded origins. Sole counts bytes recorded on only one source.");
        caption(v->properties, "gold", "These totals cannot establish current availability "
                "or eligibility to supply a copy.");
    } else if (!list && v->op == reader_decisions) {
        clear_box(v->properties);
        caption(v->properties, "sub", "Path decisions belong to one source. Content labels "
                "refer to a SHA-512 and byte count.");
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 5);
        if (!f)
            continue;
        GtkWidget *item = column(box, 4);
        gtk_widget_add_css_class(item, "pad");
        if (v->op == reader_sources && g_strv_length(f) >= 10) {
            property(item, "Source", *f[2] ? f[2] : f[1]);
            property(item, "ID", f[1]);
            property(item, "Catalog", f[4]);
            property(item, "Publication", f[3]);
            if (active_base(v)) {
                const char *path = f[4];
#ifdef G_OS_WIN32
                if (*path == '/' && g_ascii_isalpha(path[1]) && path[2] == ':')
                    ++path;
#endif
                if (g_path_is_absolute(path) && g_utf8_validate(path, -1, NULL)) {
                    GtkWidget *use = action(item, "Use this catalog path", "border",
                                            G_CALLBACK(draft_add), v);
                    g_object_set_data_full(G_OBJECT(use), "saved-file", g_strdup(path), g_free);
                    g_object_set_data_full(G_OBJECT(use), "saved-token", g_strdup(f[3]), g_free);
                }
            }
            property(item, "Selected", f[5]);
            g_autofree char *chosen = size_text(f[6]);
            g_autofree char *represented = size_text(f[8]);
            g_autofree char *sole = size_text(f[9]);
            property(item, "Planned", chosen);
            property(item, "Original paths", f[7]);
            property(item, "Represented", represented);
            property(item, "Sole", sole);
        } else if (v->op == reader_decisions) {
            property(item, "Decision", f[0]);
            if (*f[3])
                property(item, "Label", f[3]);
            if (!strcmp(f[1], "content")) {
                property(item, "SHA-512", f[2]);
                property(item, "Bytes", f[4]);
            } else {
                property(item, "Source", f[1]);
                property(item, "Path", f[2]);
            }
        } else if (v->op == reader_locations && g_strv_length(f) >= 9) {
            property(item, "Role", f[0]);
            property(item, "Source", f[2]);
            property(item, "ID", f[1]);
            property(item, "Original", f[3]);
            if (v->ledger) {
                if (*f[4])
                    property(item, "Supplier", f[4]);
            } else {
                property(item, "Publication", f[4]);
            }
            property(item, "Mode", f[5]);
            property(item, "UID", f[6]);
            property(item, "GID", f[7]);
            property(item, "Modified (ns)", f[8]);
        }
    }
}

static void retry_issues(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    const char *selected = g_object_get_data(G_OBJECT(button), "retry-path");
    gtk_expander_set_expanded(GTK_EXPANDER(v->draft), FALSE);
    gtk_expander_set_expanded(GTK_EXPANDER(v->scan), TRUE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->refresh), TRUE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(v->incremental), v->can_reuse);
    g_free(v->retry_path);
    v->retry_path = g_strdup(selected);
    invalidate_scan(NULL, v);
    gtk_widget_grab_focus(v->root_path);
    gtk_label_set_text(GTK_LABEL(v->status), selected
        ? "Close the writer. Choose the current source root and an unused catalog path."
        : "Choose the current root and a new catalog path. Review the saved scope before retrying.");
}

static void issue_page(struct catalog_view *v, GtkWidget *list, GtkWidget *rows, char **lines, guint64 count)
{
    GtkWidget *box = v->table;
    if (!list)
        clear_box(v->properties);
    if (!count) {
        caption(box, "sub", "No unverified files or incomplete metadata recorded.");
        return;
    }
    if (!list)
        caption(v->properties, "sub", "Select a path to inspect the recorded details. A metadata "
                                       "issue alone does not invalidate a verified SHA-512.");
    if (!list && v->can_refresh) {
        action(box, "Prepare retry by refresh", "border", G_CALLBACK(retry_issues), v);
        caption(box, "sub", "Recheck the source after closing writers or restoring access. "
                            "A refresh visits the full saved scope.");
        if (!v->can_reuse)
            caption(box, "sub", "Without volume evidence, retry requires a full rehash.");
    } else if (!list) {
        caption(box, "sub", "Refresh on the original platform. This catalog has no Windows root evidence.");
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 6);
        if (!entry || strcmp(entry[0], "issue"))
            continue;
        g_auto(GStrv) raw = g_strsplit(lines[i], "\t", 3);
        g_autofree char *name = cc_display_path(entry[1]);
        g_autofree char *bytes = size_text(entry[2]);
        GtkWidget *item = column(rows, 4);
        GtkWidget *line = row(item, 6);
        stretch(reader_button(v, line, name, reader_show, raw[1]));
        caption(line, "sub", "%s", bytes);
        if (*entry[3] && v->can_reuse) {
            GtkWidget *retry = action(line, "Retry this file", "border", G_CALLBACK(retry_issues), v);
            g_object_set_data_full(G_OBJECT(retry), "retry-path", g_strdup(raw[1]), g_free);
        }
        if (*entry[3])
            property(item, "Content", entry[3]);
        if (*entry[4])
            property(item, "Attributes", entry[4]);
        if (*entry[5])
            property(item, "Embedded", entry[5]);
    }
}

static void comparison_page(struct catalog_view *v, GtkWidget *list, char **lines,
                            cc_fetch_rows fetch, GtkWidget *rows)
{
    g_auto(GStrv) h = lines[0] ? fields(lines[0], 3) : NULL;
    if (!h || strcmp(h[0], "page")) {
        g_object_unref(g_object_ref_sink(rows));
        if (list)
            cc_rows_problem(list, NULL);
        return;
    }
    GtkWidget *box = v->table;
    if (!list) {
        caption(box, "strong", v->compared_live ? "Live comparison" : "Recorded comparison");
        GtkWidget *nav = row(box, 6);
        GtkWidget *toggle = reader_button(v, nav, v->all_placements ? "Only issues" : "All placements",
                                          v->op, NULL);
        g_object_set_data(G_OBJECT(toggle), "toggle", GINT_TO_POINTER(1));
        stretch(caption(nav, "sub", "%s results", h[1]));
        if (v->compared_live)
            caption(box, "sub", "Scrolling uses this check. Changing the filter repeats the live check.");
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) part = fields(lines[i], 2);
        if (!part)
            continue;
        guint width = g_strv_length(part);
        if (list && strcmp(part[0], "entry"))
            continue;
        if (!strcmp(part[0], "publication")) {
            replace(&v->project_publication, part[1]);
        } else if (!strcmp(part[0], "evidence")) {
            caption(v->properties, "gold", "%s", part[1]);
        } else if (!strcmp(part[0], "result")) {
            caption(box, "strong", "%s", part[1]);
            gtk_label_set_text(GTK_LABEL(v->status), part[1]);
        } else if (width == 9 && !strcmp(part[0], "entry")) {
            g_auto(GStrv) raw = g_strsplit(lines[i], "\t", -1);
            GtkWidget *item = column(rows, 3);
            gtk_widget_add_css_class(item, "pad");
            g_autofree char *name = cc_display_path(part[2]);
            if (atoi(part[7]))
                reader_button(v, item, name, reader_show, raw[2]);
            else
                property(item, "Path", part[2]);
            g_autofree char *size = size_text(part[3]);
            caption(item, "strong", "%s    /    %s    /    %s", part[4], part[5], size);
            if (strcmp(part[6], "none"))
                property(item, "Supplier", part[6]);
            if (*part[8])
                property(item, "Executed", part[8]);
        } else {
            for (char *ch = part[0]; *ch; ++ch)
                if (*ch == '_')
                    *ch = ' ';
            if (width == 3) {
                g_autofree char *size = size_text(part[2]);
                g_autofree char *value = g_strdup_printf("%s    /    %s", part[1], size);
                property(v->properties, part[0], value);
            } else {
                property(v->properties, part[0], part[1]);
            }
        }
    }
    catalog_rows(v, list, rows, g_ascii_strtoull(h[1], NULL, 10), fetch);
}

/* One live comparison is a single observation. Store byte positions for
 * each hundredth entry so revisiting rows never touches live files. */
struct live_results {
    char *text, *header;
    GPtrArray *starts;
};

static void free_live_results(gpointer data)
{
    struct live_results *results = data;
    g_free(results->text);
    g_free(results->header);
    g_ptr_array_unref(results->starts);
    g_free(results);
}

static void live_rows(struct page *p, GtkWidget *list, guint64 first)
{
    (void)p;
    struct catalog_view *v = g_object_get_data(G_OBJECT(list), "catalog");
    struct live_results *results = g_object_get_data(G_OBJECT(list), "live-results");
    guint64 n = first / 100;
    while (n + 1 >= results->starts->len) {
        char *line = results->starts->pdata[results->starts->len - 1];
        if (!*line) {
            cc_rows_problem(list, NULL);
            return;
        }
        guint records = 0;
        while (*line) {
            if (g_str_has_prefix(line, "entry\t") && ++records > 100)
                break;
            char *end = strchr(line, '\n');
            line = end ? end + 1 : line + strlen(line);
        }
        g_ptr_array_add(results->starts, line);
    }
    char *begin = results->starts->pdata[n], *end = results->starts->pdata[n + 1];
    g_autofree char *block = g_strndup(begin, end - begin);
    g_autofree char *prefixed = n ? g_strconcat(results->header, "\n", block, NULL) : NULL;
    g_auto(GStrv) lines = g_strsplit(n ? prefixed : block, "\n", -1);
    for (guint i = 0; lines[i]; ++i) {
        size_t len = strlen(lines[i]);
        if (len && lines[i][len - 1] == '\r')
            lines[i][len - 1] = 0;
    }
    gboolean initial = !gtk_widget_get_parent(list);
    v->offset = first;
    comparison_page(v, initial ? NULL : list, lines, live_rows, initial ? list : column(NULL, 5));
}

static void show_live_results(struct catalog_view *v, char *response)
{
    struct live_results *results = g_new0(struct live_results, 1);
    results->text = response;
    if (!response || !*response) {
        g_free(response);
        g_free(results);
        gtk_label_set_text(GTK_LABEL(v->status), "The live check did not return a comparison.");
        return;
    }
    results->header = g_strndup(response, strcspn(response, "\r\n"));
    results->starts = g_ptr_array_new();
    g_ptr_array_add(results->starts, response);
    GtkWidget *list = column(NULL, 5);
    g_object_set_data(G_OBJECT(list), "catalog", v);
    g_object_set_data_full(G_OBJECT(list), "live-results", results, free_live_results);
    live_rows(NULL, list, 0);
}

static void show_page(struct catalog_view *v, GtkWidget *list, char **lines)
{
    GtkWidget *box = v->table;
    if (!list) {
        g_clear_pointer(&v->project_publication, g_free);
        clear_box(box);
    }
    g_auto(GStrv) h = lines[0] ? fields(lines[0], 3) : NULL;
    if (!h || strcmp(h[0], "page")) {
        if (list)
            cc_rows_problem(list, NULL);
        return;
    }
    guint64 count = g_ascii_strtoull(h[1], NULL, 10);
    gboolean locations = v->op == reader_locations;
    gboolean filtered = v->op == reader_find || v->op == reader_repeats;
    if (list)
        goto append;
    if (filtered) {
        clear_box(v->properties);
        caption(box, "strong", "%s", v->op == reader_find ? v->pattern : "Repeated files");
        caption(v->properties, "sub", v->ledger
                ? "Select an archive record to inspect the recorded originals and supplier."
                : v->project ? "Select an output to inspect its origins at approval."
                : "Select a file, then choose Known locations to inspect matching names.");
    } else if (v->op == reader_matches) {
        caption(box, "strong", "Saved plan    /    %s", v->item);
        caption(box, "sub", "%s matching paths on %s sources. Choices affect the new draft only.",
                h[1], h[3] ? h[3] : "unknown");
    } else if (v->op == reader_issues)
        caption(box, "strong", "Unverified files and incomplete metadata");
    else if (v->op == reader_sources)
        caption(box, "strong", v->ledger ? "Recorded sources" : "Source contributions");
    else if (v->op == reader_decisions)
        caption(box, "strong", v->ledger ? "Mapping history" : "Saved decisions");
    else if (locations)
        caption(box, "strong", "Recorded locations    /    %s", v->item);
    else {
        g_auto(GStrv) folder = fields(v->directory, 1);
        g_autofree char *name = cc_display_path(folder[0]);
        caption(box, "strong", "%s", !strcmp(v->directory, ".")
                ? (v->ledger ? "Archive index" : v->project ? "Virtual output" : "Catalog root") : name);
        clear_box(v->properties);
        caption(v->properties, "sub", "Select an entry to inspect its recorded details.");
    }
    GtkWidget *nav = row(box, 8);
    if (v->op != reader_list)
        reader_button(v, nav, "Back to folder", reader_list, v->directory);
    else if (strcmp(v->directory, ".")) {
        g_autofree char *parent = g_strdup(v->directory);
        char *slash = strrchr(parent, '/');
        if (slash)
            *slash = 0;
        reader_button(v, nav, "Up", reader_list, slash ? parent : ".");
        if (v->ledger && count) {
            reader_button(v, box, "Check folder bytes", reader_payloads, v->directory);
            payload_hint(box, "Includes every entry and subfolder. Choose the archive root "
                              "under Optional live check.");
        }
    }
    stretch(caption(nav, "sub", "%s entries", h[1]));
append:
    box = column(NULL, 5);
    if (v->op == reader_matches) {
        show_matches(v, box, lines);
        catalog_rows(v, list, box, count, extend_rows);
        return;
    }
    if (v->op == reader_issues) {
        issue_page(v, list, box, lines, count);
        catalog_rows(v, list, box, count, extend_rows);
        return;
    }
    if ((v->project || v->ledger) && v->op != reader_list && !filtered) {
        show_project_rows(v, list, box, lines);
        catalog_rows(v, list, box, count, extend_rows);
        return;
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], v->project || v->ledger ? 5 : 9);
        if (!entry)
            continue;
        g_auto(GStrv) raw = g_strsplit(lines[i], "\t", 3);
        gboolean directory = !strcmp(entry[0], "dir");
        const char *leaf = strrchr(entry[1], '/');
        const char *name = !locations && !filtered && leaf ? leaf + 1 : entry[1];
        if (!g_utf8_validate(name, -1, NULL) || strpbrk(name, "\r\n\t"))
            name = raw[1];
        gboolean origin = (v->project || v->ledger) && filtered &&
                          entry[5] && strcmp(entry[5], entry[1]);
        GtkWidget *item = origin ? column(box, 4) : box;
        GtkWidget *line = row(item, 6);
        if (directory)
            reader_button(v, line, "Open folder", reader_list, raw[1]);
        gboolean implicit = (v->project || v->ledger) && !strcmp(entry[4], "implicit");
        stretch(reader_button(v, line, name, implicit ? reader_list : reader_show, raw[1]));
        caption(line, "sub", "%s", entry[0]);
        if (v->project || v->ledger) {
            g_autofree char *bytes = size_text(entry[2]);
            if (v->ledger)
                caption(line, "sub", "%s    /    %s    /    %s origins", bytes, entry[4], entry[3]);
            else
                caption(line, "sub", "%s    /    %s %s", bytes, entry[3],
                        filtered ? "recorded origins" : "planned");
            if (origin)
                property(item, "Original", entry[5]);
        } else if (!strcmp(entry[0], "file")) {
            g_autofree char *bytes = size_text(entry[2]);
            if (v->op == reader_repeats && entry[9])
                caption(line, "sub", "%s    /    %s occurrences", bytes, entry[9]);
            else
                caption(line, atoi(entry[3]) ? "mint" : "gold", "%s    /    %s", bytes,
                        atoi(entry[3]) ? "Hashed" : "Unverified");
        }
    }
    catalog_rows(v, list, box, count, extend_rows);
}

static void show_scope(struct catalog_view *v, GtkTreeListRow *parent, char **lines);

static void show_refresh(struct catalog_view *v, char **lines)
{
    g_autoptr(GString) summary = g_string_new(NULL);
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 2);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "review")) {
            replace(&v->ticket, entry[1]);
            continue;
        }
        g_autofree char *display = cc_display_path(entry[1]);
        g_string_append_printf(summary, "%s    %s\n", entry[0], display);
    }
    if (!v->ticket || !*v->ticket) {
        g_clear_pointer(&v->ticket, g_free);
        gtk_label_set_text(GTK_LABEL(v->status), "The reader did not confirm the refresh scope.");
        return;
    }
    g_string_append(summary, "The old catalog and linked projects will stay unchanged. "
                             "Use Locate in each project after inspecting the new catalog.");
    gtk_label_set_text(GTK_LABEL(v->review), summary->str);
    gtk_button_set_label(GTK_BUTTON(v->confirm),
                         v->retry_path ? "Confirm file retry" : "Confirm refresh");
    gtk_label_set_text(GTK_LABEL(v->status), "Review the root, scope and destination before scanning.");
}

static void reader_complete(GObject *source, GAsyncResult *result, gpointer data)
{
    GWeakRef *ref = data;
    g_autoptr(GObject) home = g_weak_ref_get(ref);
    g_weak_ref_clear(ref);
    g_free(ref);
    g_autoptr(GError) error = NULL;
    g_autofree char *response = NULL, *diagnostic_text = NULL;
    GSubprocess *child = G_SUBPROCESS(source);
    struct catalog_view *v = home ? g_object_get_data(home, "catalog-view") : NULL;
    if (!v || child != v->child) {
        return;
    }
    gboolean ok = v->op == reader_scan
                      ? g_subprocess_wait_finish(child, result, &error)
                      : g_subprocess_communicate_utf8_finish(child, result, &response,
                                                             &diagnostic_text, &error);
    GtkWidget *list = g_object_get_data(G_OBJECT(child), "reader-list");
    if (list && (!ok || v->stopped || !g_subprocess_get_successful(child)))
        cc_rows_problem(list, NULL);
    g_clear_object(&v->progress);
    g_clear_object(&v->child);
    gtk_spinner_stop(GTK_SPINNER(v->spinner));
    gtk_widget_set_sensitive(v->body, TRUE);
    gtk_widget_set_sensitive(v->cancel, FALSE);
    if (v->op == reader_relocate_review || v->op == reader_relocate) {
        gboolean success = ok && !v->stopped && g_subprocess_get_successful(child);
        gboolean checking = v->op == reader_relocate_review;
        gboolean ready = cc_win_relocate_result(v->relocate, response, checking, success);
        if (success) {
            if (!checking)
                reset_catalog(NULL, v);
            gtk_label_set_text(GTK_LABEL(v->status),
                               !checking ? "Location updated. Reopen the current archive ledger."
                               : ready ? "Review the relocation and confirm the indicated action."
                                       : "Review the archive and both locations again.");
            return;
        }
    }
    if (v->op == reader_copy_review || v->op == reader_copy_create) {
        gboolean success = ok && !v->stopped && g_subprocess_get_successful(child);
        gboolean checking = v->op == reader_copy_review;
        cc_win_copy_result(v->copy, response, checking, success);
        if (success) {
            gtk_label_set_text(GTK_LABEL(v->status),
                               checking ? "Review the source roots, target and planned bytes."
                                        : "Approved outputs verified. Keep the bound project.");
            return;
        }
    }
    if (v->op == reader_restore_review || v->op == reader_restore_create) {
        gboolean success = ok && !v->stopped && g_subprocess_get_successful(child);
        gboolean preview_restore = v->op == reader_restore_review;
        cc_win_restore_result(v->restore, response, preview_restore, success);
        if (success) {
            gtk_label_set_text(GTK_LABEL(v->status),
                               preview_restore ? "Review the original names and space requirements."
                                               : "Restored files verified. Review metadata limits.");
            return;
        }
    }
    if (!ok || v->stopped || !g_subprocess_get_successful(child)) {
        if (v->op == reader_compare)
            cc_win_compare_result(v->comparison, NULL);
        if (v->op == reader_scan && !v->stopped && !error) {
            return;
        }
        if (!v->stopped && !error && (v->op == reader_payload || v->op == reader_payloads))
            payload_report(v, response, FALSE);
        if (!v->stopped && !error && v->op == reader_approval_review)
            approval_result(v, response, FALSE);
        const char *failure = v->stopped                            ? "Cancelled"
                              : error                               ? error->message
                              : diagnostic_text && *diagnostic_text ? diagnostic_text
                                                                    : "Reader failed";
        gtk_label_set_text(GTK_LABEL(v->status), failure);
        return;
    }
    if (v->op == reader_payload || v->op == reader_payloads) {
        payload_report(v, response, TRUE);
        gtk_label_set_text(GTK_LABEL(v->status), audit_times(v)
            ? "File bytes and recorded times matched. Original files were not checked."
            : "File bytes matched. Metadata and originals were not checked.");
        return;
    }
    if (v->op == reader_approval_review) {
        approval_result(v, response, TRUE);
        return;
    }
    if (v->op == reader_draft_create || v->op == reader_approval_create ||
        v->op == reader_replacement_create || v->op == reader_link_create) {
        gtk_expander_set_expanded(GTK_EXPANDER(v->draft), FALSE);
        gtk_editable_set_text(GTK_EDITABLE(v->entry), gtk_editable_get_text(GTK_EDITABLE(v->draft_file)));
        g_ptr_array_set_size(v->draft_sources, 0);
        draft_clear_base(v);
        draft_rows(v);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(v->draft_goal), 0);
        gtk_editable_set_text(GTK_EDITABLE(v->draft_name), "");
        gtk_editable_set_text(GTK_EDITABLE(v->draft_notes), "");
        gtk_editable_set_text(GTK_EDITABLE(v->draft_folder), "");
        gtk_editable_set_text(GTK_EDITABLE(v->draft_file), "");
        g_signal_emit_by_name(v->draft_open, "clicked");
        return;
    }
    if (v->op == reader_scan) {
        gtk_expander_set_expanded(GTK_EXPANDER(v->scan), FALSE);
        gtk_editable_set_text(GTK_EDITABLE(v->entry), gtk_editable_get_text(GTK_EDITABLE(v->new_catalog)));
        g_signal_emit_by_name(v->open, "clicked");
        return;
    }
    if (v->op == reader_reverify) {
        show_live_results(v, g_steal_pointer(&response));
        return;
    }
    g_auto(GStrv) lines = g_strsplit(response, "\n", -1);
    for (guint i = 0; lines[i]; ++i) {
        size_t n = strlen(lines[i]);
        if (n && lines[i][n - 1] == '\r')
            lines[i][n - 1] = 0;
    }
    if (v->op == reader_media) {
        cc_win_media_result(v->properties, lines);
        gtk_label_set_text(GTK_LABEL(v->status), "Results for this selection. No decisions changed.");
        return;
    }
    if (v->op == reader_compare) {
        cc_win_compare_result(v->comparison, lines);
        return;
    }
    if (v->op == reader_reconcile) {
        comparison_page(v, list, lines, extend_rows, column(NULL, 5));
        return;
    }
    if (v->op == reader_replacement_review || v->op == reader_link_review) {
        change_result(v, lines);
        return;
    }
    if (v->op == reader_draft_review) {
        draft_result(v, lines);
        return;
    }
    if (v->op == reader_scope) {
        show_scope(v, g_object_get_data(G_OBJECT(child), "scope-parent"), lines);
        return;
    }
    if (v->op == reader_refresh_review) {
        show_refresh(v, lines);
        return;
    }
    if (v->op == reader_info) {
        show_summary(v, lines);
        if (!v->token || !*v->token) {
            gtk_label_set_text(GTK_LABEL(v->status), "This file did not supply a publication.");
            return;
        }
        gtk_widget_set_sensitive(v->refresh, v->can_refresh);
        gtk_widget_set_sensitive(v->incremental, v->can_reuse);
        gtk_widget_set_sensitive(v->draft_attach, !v->project && !v->ledger);
        GtkWidget *nav = row(v->controls, 6);
        reader_button(v, nav, v->ledger ? "Archive index" : v->project ? "Virtual output" : "Root",
                      reader_list, ".");
        reader_button(v, nav, v->ledger ? "Verify ledger" : v->project ? "Verify project" : "Verify catalog",
                      reader_verify, NULL);
        if (v->ledger) {
            reader_button(v, nav, "Recorded sources", reader_sources, NULL);
            reader_button(v, nav, "Mapping history", reader_decisions, NULL);
        } else if (v->project) {
            reader_button(v, nav, "Source contributions", reader_sources, NULL);
            reader_button(v, nav, "Decisions", reader_decisions, NULL);
        } else {
            reader_button(v, nav, "Needs attention", reader_issues, NULL);
        }
        GtkWidget *filter = row(v->controls, 8);
        v->term = input(filter, "Part of a path, case sensitive", "");
        GtkWidget *find = reader_button(v, filter, "Find paths", reader_find, NULL);
        reader_button(v, filter, "Repeated files", reader_repeats, NULL);
        g_signal_connect_swapped(v->term, "activate", G_CALLBACK(gtk_widget_activate), find);
        gtk_widget_set_sensitive(v->controls, TRUE);
        read_catalog(v, reader_list, NULL, FALSE);
        return;
    }
    if (v->op == reader_show)
        show_file(v, lines);
    else if (v->op != reader_verify)
        show_page(v, list, lines);
    const char *status = v->ledger ? "Browsing ledger    /    Recorded details"
                         : v->project ? "Browsing project    /    Saved decisions"
                                      : "Browsing catalog    /    Recorded details";
    if (v->op == reader_verify)
        status = v->ledger ? "Ledger verified. Archived files were not checked."
                 : v->project ? "Project verified. External catalogs and files were not checked."
                            : "Catalog verified. Original files were not checked.";
    gtk_label_set_text(GTK_LABEL(v->status), status);
}

static void scan_line(GObject *source, GAsyncResult *result, gpointer data)
{
    GWeakRef *ref = data;
    g_autoptr(GObject) home = g_weak_ref_get(ref);
    struct catalog_view *v = home ? g_object_get_data(home, "catalog-view") : NULL;
    GDataInputStream *stream = G_DATA_INPUT_STREAM(source);
    g_autofree char *line = g_data_input_stream_read_line_finish(stream, result, NULL, NULL);
    if (!v || stream != v->progress) {
        g_weak_ref_clear(ref);
        g_free(ref);
        return;
    }
    if (!line) {
        g_subprocess_wait_async(v->child, NULL, reader_complete, ref);
        return;
    }
    g_autofree char *text = g_utf8_make_valid(g_strchomp(line), -1);
    gtk_label_set_text(GTK_LABEL(v->status), text);
    g_data_input_stream_read_line_async(stream, G_PRIORITY_DEFAULT, NULL, scan_line, ref);
}

static void launch_reader(struct catalog_view *v, const char *const *args, enum reader_op op)
{
    /* A read-only chart continuation may be superseded by navigation.
     * reader_complete ignores replies whose process is no longer current. */
    if (v->child) {
        if (!g_object_get_data(G_OBJECT(v->child), "usage-continuation"))
            return;
        g_subprocess_force_exit(v->child);
        g_clear_object(&v->child);
    }
    gboolean extend = op == reader_compare && !strcmp(args[1], "disk-usage") &&
                      strcmp(args[!strcmp(args[2], "--plan") ? 7 : 4], "-");
    v->op = op;
    v->stopped = FALSE;
    g_autoptr(GError) error = NULL;
    if (v->reader)
        v->child = g_subprocess_newv(args, G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                         (op == reader_scan ? G_SUBPROCESS_FLAGS_STDERR_MERGE
                                                            : G_SUBPROCESS_FLAGS_STDERR_PIPE), &error);
    if (!v->child) {
        if (op == reader_compare)
            cc_win_compare_result(v->comparison, NULL);
        gtk_label_set_text(GTK_LABEL(v->status),
                           error ? error->message : "Cannot locate the CCurate reader.");
        return;
    }
    gtk_widget_set_sensitive(v->cancel, TRUE);
    if (extend) {
        g_object_set_data(G_OBJECT(v->child), "usage-continuation", GINT_TO_POINTER(1));
    } else {
        gtk_widget_grab_focus(v->cancel);
        gtk_widget_set_sensitive(v->body, FALSE);
    }
    gtk_spinner_start(GTK_SPINNER(v->spinner));
    gtk_label_set_text(GTK_LABEL(v->status),
                       op == reader_relocate_review ? "Verifying the recorded and new locations…"
                       : op == reader_relocate ? "Applying the reviewed archive relocation…"
                       : op == reader_copy_review ? "Checking the approved project and selected target…"
                       : op == reader_copy_create ? "Copying approved outputs and verifying bytes…"
                       : op == reader_restore_review ? "Checking restore paths and live bytes…"
                       : op == reader_restore_create ? "Restoring original names and verifying bytes…"
                       : op == reader_reverify ? "Comparing approved paths and checking live bytes…"
                       : op == reader_payload || op == reader_payloads ? "Checking live file bytes…"
                       : op == reader_verify ? "Checking the file…" : "Reading…");
    GWeakRef *ref = g_new(GWeakRef, 1);
    g_weak_ref_init(ref, G_OBJECT(gtk_widget_get_parent(v->body)));
    if (op == reader_scan) {
        v->progress = g_data_input_stream_new(g_subprocess_get_stdout_pipe(v->child));
        gtk_label_set_text(GTK_LABEL(v->status), v->retry_path ? "Retrying the selected file…"
                                                               : "Scanning the reviewed scope…");
        g_data_input_stream_read_line_async(v->progress, G_PRIORITY_DEFAULT, NULL, scan_line, ref);
    } else {
        g_subprocess_communicate_utf8_async(v->child, NULL, NULL, reader_complete, ref);
    }
}

static void read_catalog(struct catalog_view *v, enum reader_op op, const char *folder, gboolean extending)
{
    if (!extending && (op == reader_locations || op == reader_matches))
        replace(&v->subject, v->item);
    if (op == reader_matches) {
        if (!active_base(v) || !v->subject)
            return;
        g_autoptr(GPtrArray) request = g_ptr_array_new();
        g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, v->offset);
        g_ptr_array_add(request, v->reader);
        g_ptr_array_add(request, "draft-origins");
        g_ptr_array_add(request, v->base_file);
        g_ptr_array_add(request, v->base_token);
        g_ptr_array_add(request, v->subject);
        g_ptr_array_add(request, start);
        g_ptr_array_add(request, "100");
        for (guint i = 0; i < v->draft_sources->len; ++i) {
            struct draft_link *link = v->draft_sources->pdata[i];
            g_ptr_array_add(request, "--catalog");
            g_ptr_array_add(request, link->placements->pdata[0]);
            g_ptr_array_add(request, link->placements->pdata[1]);
        }
        g_ptr_array_add(request, NULL);
        launch_reader(v, (const char *const *)request->pdata, op);
        return;
    }
    static const char *verbs[] = {"info", "list", "show", "locations", "verify",
                                  "find", "repeats", [reader_issues] = "issues"};
    static const char *project_verbs[] = {"project-info", "project-plan", "project-show",
                                          "project-origins", "project-verify",
                                          "project-find", "project-repeats",
                                          "project-sources", "project-decisions"};
    static const char *ledger_verbs[] = {"archive-info", "archive-list", "archive-show",
                                         "archive-origins", "archive-verify", "archive-find",
                                         "archive-repeats", "archive-sources", "archive-events"};
    const char *args[15] = {v->reader};
    guint i = 1;
    if (op != reader_info) {
        args[i++] = "--publication";
        args[i++] = v->token;
    }
    if (op == reader_reconcile || op == reader_reverify) {
        if (!v->ledger || !v->approved_project || !v->token)
            return;
        const char *project = gtk_editable_get_text(GTK_EDITABLE(v->approved_project));
        const char *live_root = gtk_editable_get_text(GTK_EDITABLE(v->archive_root));
        v->compared_live = op == reader_reverify;
        if (!extending) {
            clear_box(v->table);
            clear_box(v->properties);
        }
        if (!g_path_is_absolute(project) || (v->compared_live && !g_path_is_absolute(live_root))) {
            gtk_label_set_text(GTK_LABEL(v->status), v->compared_live
                    ? "Choose an approved project and an absolute live archive root."
                    : "Choose the approved project for this archive.");
            return;
        }
        args[i++] = "archive-reconcile";
        args[i++] = v->file;
        args[i++] = project;
        if (v->project_publication) {
            args[i++] = "--project-publication";
            args[i++] = v->project_publication;
        }
        if (v->compared_live) {
            args[i++] = "--live";
            args[i++] = live_root;
        }
        if (v->all_placements)
            args[i++] = "--all";
        g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, v->offset);
        if (v->compared_live) {
            args[i++] = "--stream";
        } else {
            args[i++] = start;
            args[i++] = "100";
        }
        launch_reader(v, args, op);
        return;
    }
    if (op == reader_payload || op == reader_payloads) {
        if (!v->ledger || !v->archive_root || !v->token)
            return;
        clear_box(v->payload_result);
        const char *base = gtk_editable_get_text(GTK_EDITABLE(v->archive_root));
        if (!g_path_is_absolute(base)) {
            gtk_widget_grab_focus(v->archive_root);
            gtk_label_set_text(GTK_LABEL(v->status), "Choose the local archive root first.");
            return;
        }
        args[i++] = op == reader_payload ? "archive-payload" : "archive-payloads";
        args[i++] = v->file;
        if (op == reader_payload)
            args[i++] = v->item;
        args[i++] = base;
        if (folder) {
            /* The listing owns the escaped path. Never derive it from a
             * displayed label or the last file selected in Properties. */
            args[i++] = "--folder";
            args[i++] = folder;
        }
        if (audit_times(v))
            args[i++] = "--times";
        launch_reader(v, args, op);
        return;
    }
    args[i++] = v->ledger ? ledger_verbs[op] : v->project ? project_verbs[op] : verbs[op];
    args[i++] = v->file;
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, v->offset);
    if (op == reader_list || op == reader_locations || op == reader_show)
        args[i++] = op == reader_list ? v->directory : op == reader_locations ? v->subject : v->item;
    if (op == reader_find)
        args[i++] = v->pattern;
    gboolean paged = op != reader_info && op != reader_show && op != reader_verify;
    if (paged) {
        args[i++] = offset;
        args[i++] = "100";
    }
    if (paged && !extending)
        clear_box(v->table);
    if ((op == reader_list && !extending) || op == reader_show)
        clear_box(v->properties);
    launch_reader(v, args, op);
}

static void invalidate_scan(GtkWidget *widget, gpointer data)
{
    struct catalog_view *v = data;
    if (v->child && v->op == reader_refresh_review)
        cancel_reader(v->cancel, v);
    v->reviewed = FALSE;
    g_clear_pointer(&v->ticket, g_free);
    gboolean refresh = gtk_check_button_get_active(GTK_CHECK_BUTTON(v->refresh));
    gtk_widget_set_visible(v->identity_fields, !refresh);
    gtk_widget_set_visible(v->scope_fields, !refresh);
    gtk_widget_set_visible(v->tree_scroll, !refresh);
    if (!refresh)
        g_clear_pointer(&v->retry_path, g_free);
    gtk_widget_set_visible(v->incremental, refresh && !v->retry_path);
    gtk_widget_set_visible(v->retry_back, v->retry_path != NULL);
    gtk_button_set_label(GTK_BUTTON(v->confirm), v->retry_path ? "Review file retry"
                                                 : refresh ? "Review refresh" : "Review scan");
    if (v->retry_path) {
        g_autofree char *path = g_uri_unescape_string(v->retry_path, NULL);
        g_autofree char *display = cc_display_path(path ? path : v->retry_path);
        g_autofree char *message = g_strdup_printf(
            "Retry only    %s\nOther files will not be checked. The full scan date stays unchanged.",
            display);
        gtk_label_set_text(GTK_LABEL(v->review), message);
    } else {
        gtk_label_set_text(GTK_LABEL(v->review), "");
    }
    if (widget == v->root_path) {
        if (v->child && v->op == reader_scope) {
            cancel_reader(v->cancel, v);
        }
        g_hash_table_remove_all(v->checks);
        g_hash_table_remove_all(v->rules);
        g_list_store_remove_all(v->scope);
        g_object_set_data(G_OBJECT(v->scope), "seen", NULL);
        gtk_widget_set_visible(v->tree, TRUE);
        GtkWidget *expand = g_object_get_data(G_OBJECT(v->tree), "expand");
        gtk_button_set_label(GTK_BUTTON(expand), "Browse scope");
        gtk_check_button_set_active(GTK_CHECK_BUTTON(v->whole), FALSE);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(v->restricted), FALSE);
    }
}

static gboolean descendant(const char *parent, const char *path)
{
    return g_str_has_prefix(path, parent) && path[strlen(parent)] == '/';
}

static void paint_entry(struct catalog_view *v, const char *path, GtkWidget *widget)
{
    GHashTableIter rules;
    gpointer rule;
    gboolean inherited = FALSE, mixed = FALSE;
    g_hash_table_iter_init(&rules, v->rules);
    while (g_hash_table_iter_next(&rules, &rule, NULL)) {
        inherited |= descendant(rule, path);
        mixed |= descendant(path, rule);
    }
    gboolean included = !inherited && !g_hash_table_contains(v->rules, path);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(widget), included);
    gtk_check_button_set_inconsistent(GTK_CHECK_BUTTON(widget), included && mixed);
    gtk_widget_set_sensitive(widget, !inherited);
    gtk_widget_set_tooltip_text(widget, inherited ? "Excluded by parent"
                                     : mixed ? "Contains excluded entries" : path);
    GtkWidget *expand = g_object_get_data(G_OBJECT(widget), "expand");
    if (expand)
        gtk_widget_set_sensitive(expand, included);
}

static void paint_scope(struct catalog_view *v)
{
    GHashTableIter entries;
    gpointer key, widget;
    v->changing = TRUE;
    g_hash_table_iter_init(&entries, v->checks);
    while (g_hash_table_iter_next(&entries, &key, &widget))
        paint_entry(v, key, widget);
    v->changing = FALSE;
}

static void scope_toggle(GtkCheckButton *button, gpointer data)
{
    struct catalog_view *v = data;
    if (v->changing) {
        return;
    }
    invalidate_scan(NULL, v);
    if (GTK_WIDGET(button) == v->whole) {
        if (gtk_check_button_get_active(button)) {
            g_hash_table_remove_all(v->rules);
        }
    } else if (GTK_WIDGET(button) != v->restricted) {
        const char *path = g_object_get_data(G_OBJECT(button), "relative");
        GHashTableIter rules;
        gpointer rule;
        g_hash_table_iter_init(&rules, v->rules);
        while (g_hash_table_iter_next(&rules, &rule, NULL)) {
            if (!strcmp(path, rule) || descendant(path, rule)) {
                g_hash_table_iter_remove(&rules);
            }
        }
        if (!gtk_check_button_get_active(button)) {
            g_hash_table_add(v->rules, g_strdup(path));
        }
        gtk_check_button_set_active(GTK_CHECK_BUTTON(v->restricted), TRUE);
    }
    paint_scope(v);
}

/* Keep the names of visited children in the model. Only bound GTK rows
 * own check buttons. Exclusions live independently in v->rules. */
static GListModel *scope_children(gpointer item, gpointer data)
{
    (void)data;
    GListStore *children = g_object_get_data(item, "children");
    return children ? G_LIST_MODEL(g_object_ref(children)) : NULL;
}

static void expand_scope(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    if (v->child)
        return;
    const char *base = gtk_editable_get_text(GTK_EDITABLE(v->root_path));
    if (!g_path_is_absolute(base)) {
        gtk_label_set_text(GTK_LABEL(v->status), "Choose a source folder first.");
        return;
    }
    GtkTreeListRow *parent = g_object_get_data(G_OBJECT(button), "branch");
    g_autoptr(GObject) item = parent ? gtk_tree_list_row_get_item(parent) : NULL;
    if (parent && !item)
        return;
    const char *offset = g_object_get_data(G_OBJECT(button), "offset");
    GListStore *children = item ? g_object_get_data(item, "children") : v->scope;
    if (!offset && g_list_model_get_n_items(G_LIST_MODEL(children))) {
        gboolean reveal = parent ? !gtk_tree_list_row_get_expanded(parent)
                                 : !gtk_widget_get_visible(v->tree);
        gtk_button_set_label(GTK_BUTTON(button), reveal ? "Collapse" : "Expand");
        if (parent)
            gtk_tree_list_row_set_expanded(parent, reveal);
        else
            gtk_widget_set_visible(v->tree, reveal);
        return;
    }
    const char *path = item ? g_object_get_data(item, "path") : ".";
    const char *args[] = {v->reader, "scope", base, path, offset ? offset : "0", NULL};
    launch_reader(v, args, reader_scope);
    if (parent && v->child)
        g_object_set_data_full(G_OBJECT(v->child), "scope-parent", g_object_ref(parent), g_object_unref);
}

static void bind_scope(GtkSignalListItemFactory *factory, GtkListItem *slot, gpointer data)
{
    (void)factory;
    struct catalog_view *v = data;
    GtkTreeListRow *node = gtk_list_item_get_item(slot);
    g_autoptr(GObject) item = gtk_tree_list_row_get_item(node);
    const char *text = gtk_string_object_get_string(GTK_STRING_OBJECT(item));
    GtkWidget *line = row(NULL, 6);
    gtk_widget_set_margin_start(line, 18 * gtk_tree_list_row_get_depth(node));
    gtk_list_item_set_child(slot, line);
    const char *path = g_object_get_data(item, "path");
    if (!path) {
        if (*text) {
            gtk_widget_set_size_request(line, -1, 1);
            GtkTreeListRow *parent = gtk_tree_list_row_get_parent(node);
            if (parent)
                g_object_set_data_full(G_OBJECT(line), "branch", parent, g_object_unref);
            g_object_set_data_full(G_OBJECT(line), "offset", g_strdup(text), g_free);
            cc_watch_tail(line, expand_scope, v);
        } else {
            caption(line, "sub", "Empty folder");
        }
        return;
    }
    GtkWidget *toggle = stretch(put(line, gtk_check_button_new_with_label(text), NULL));
    g_hash_table_insert(v->checks, g_strdup(path), toggle);
    g_object_set_data(G_OBJECT(slot), "scope-toggle", toggle);
    g_object_set_data_full(G_OBJECT(toggle), "relative", g_strdup(path), g_free);
    if (g_object_get_data(item, "hidden"))
        caption(line, "small", "Hidden");
    if (g_object_get_data(item, "children")) {
        const char *title = gtk_tree_list_row_get_expanded(node) ? "Collapse" : "Expand";
        GtkWidget *open = action(line, title, "link", G_CALLBACK(expand_scope), v);
        g_object_set_data(G_OBJECT(toggle), "expand", open);
        g_object_set_data(G_OBJECT(open), "branch", node);
    } else if (g_object_get_data(item, "special")) {
        caption(line, "gold", "Metadata only");
    }
    paint_entry(v, path, toggle);
    g_signal_connect(toggle, "toggled", G_CALLBACK(scope_toggle), v);
}

static void unbind_scope(GtkSignalListItemFactory *factory, GtkListItem *slot, gpointer data)
{
    (void)factory;
    struct catalog_view *v = data;
    GtkWidget *toggle = g_object_steal_data(G_OBJECT(slot), "scope-toggle");
    if (toggle) {
        const char *path = g_object_get_data(G_OBJECT(toggle), "relative");
        if (g_hash_table_lookup(v->checks, path) == toggle)
            g_hash_table_remove(v->checks, path);
    }
    gtk_list_item_set_child(slot, NULL);
}

static void show_scope(struct catalog_view *v, GtkTreeListRow *parent, char **lines)
{
    g_autoptr(GObject) item = parent ? gtk_tree_list_row_get_item(parent) : NULL;
    if (parent && !item)
        return;
    const char *base = item ? g_object_get_data(item, "path") : NULL;
    GListStore *children = item ? g_object_get_data(item, "children") : v->scope;
    guint n = g_list_model_get_n_items(G_LIST_MODEL(children));
    GHashTable *seen = g_object_get_data(G_OBJECT(children), "seen");
    if (!seen) {
        seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        g_object_set_data_full(G_OBJECT(children), "seen", seen, (GDestroyNotify)g_hash_table_unref);
    }
    g_autoptr(GPtrArray) rows = g_ptr_array_new_with_free_func(g_object_unref);
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 2);
        if (!entry || !*entry[1])
            continue;
        if (!strcmp(entry[0], "next")) {
            g_ptr_array_add(rows, gtk_string_object_new(entry[1]));
            continue;
        }
        if (!g_hash_table_add(seen, g_strdup(entry[1])))
            continue;
        GtkStringObject *name = gtk_string_object_new(entry[1]);
        char *path = base ? g_strconcat(base, "/", entry[1], NULL) : g_strdup(entry[1]);
        g_object_set_data_full(G_OBJECT(name), "path", path, g_free);
        if (entry[2] && !strcmp(entry[2], "hidden"))
            g_object_set_data(G_OBJECT(name), "hidden", GINT_TO_POINTER(1));
        if (!strcmp(entry[0], "folder"))
            g_object_set_data_full(G_OBJECT(name), "children", g_list_store_new(GTK_TYPE_STRING_OBJECT),
                                   g_object_unref);
        else if (!strcmp(entry[0], "special"))
            g_object_set_data(G_OBJECT(name), "special", GINT_TO_POINTER(1));
        g_ptr_array_add(rows, name);
    }
    if (!n && !rows->len)
        g_ptr_array_add(rows, gtk_string_object_new(""));
    g_list_store_splice(children, n ? n - 1 : 0, !!n, rows->pdata, rows->len);
    if (parent) {
        GtkWidget *toggle = g_hash_table_lookup(v->checks, base);
        GtkWidget *button = toggle ? g_object_get_data(G_OBJECT(toggle), "expand") : NULL;
        if (button)
            gtk_button_set_label(GTK_BUTTON(button), "Collapse");
        gtk_tree_list_row_set_expanded(parent, TRUE);
    } else {
        GtkButton *button = g_object_get_data(G_OBJECT(v->tree), "expand");
        gtk_button_set_label(button, "Collapse");
    }
    gtk_label_set_text(GTK_LABEL(v->status), "Unchecked paths and their descendants are excluded.");
}

static void review_scan(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    const char *base = gtk_editable_get_text(GTK_EDITABLE(v->root_path));
    const char *target = gtk_editable_get_text(GTK_EDITABLE(v->new_catalog));
    const char *title = gtk_editable_get_text(GTK_EDITABLE(v->name));
    const char *comment = gtk_editable_get_text(GTK_EDITABLE(v->comment));
    gboolean whole = gtk_check_button_get_active(GTK_CHECK_BUTTON(v->whole));
    gboolean restricted = gtk_check_button_get_active(GTK_CHECK_BUTTON(v->restricted));
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(v->refresh))) {
        if (!v->file || !v->token || v->project || v->ledger ||
            !g_path_is_absolute(base) || !g_path_is_absolute(target)) {
            gtk_label_set_text(GTK_LABEL(v->status),
                               "Open a catalog and choose the source root and a new catalog path.");
            return;
        }
        const char *mode = gtk_check_button_get_active(GTK_CHECK_BUTTON(v->incremental))
                               ? "--incremental" : "--rehash";
        gboolean approved = v->ticket != NULL;
        const char *args[] = {v->reader, "--publication", v->token,
                              approved ? "refresh" : "review-refresh", v->file, base, target,
                              v->retry_path ? "--retry" : mode,
                              v->retry_path ? v->retry_path : v->ticket,
                              v->retry_path ? v->ticket : NULL, NULL};
        launch_reader(v, args, approved ? reader_scan : reader_refresh_review);
        if (approved)
            invalidate_scan(NULL, v);
        return;
    }
    if (!g_path_is_absolute(base) || !g_path_is_absolute(target) || !*title ||
        (!whole && (!restricted || !g_hash_table_size(v->rules)))) {
        gtk_label_set_text(GTK_LABEL(v->status),
                           "Choose both paths, a source name and either the whole root or exclusions.");
        return;
    }
    g_autoptr(GList) paths = g_list_sort(g_hash_table_get_keys(v->rules), (GCompareFunc)g_strcmp0);
    if (!v->reviewed) {
        g_autoptr(GString) summary = g_string_new(NULL);
        g_string_append_printf(summary, "%s    /    %s\n%s    →    %s\n%s", title, comment,
                               base, target, whole ? "Whole root" : "Exclude");
        for (GList *p = paths; p; p = p->next) {
            g_string_append_printf(summary, "\n%s", (char *)p->data);
        }
        gtk_label_set_text(GTK_LABEL(v->review), summary->str);
        gtk_button_set_label(GTK_BUTTON(button), "Confirm scan");
        v->reviewed = TRUE;
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    const char *prefix[] = {v->reader, "scan", target, base, title, comment,
                            whole ? "--whole" : "--exclude"};
    for (size_t i = 0; i < G_N_ELEMENTS(prefix); ++i) {
        g_ptr_array_add(args, (gpointer)prefix[i]);
    }
    for (GList *p = paths; p; p = p->next) {
        g_ptr_array_add(args, p->data);
    }
    g_ptr_array_add(args, NULL);
    invalidate_scan(NULL, v);
    launch_reader(v, (const char *const *)args->pdata, reader_scan);
}

static void scan_form(struct catalog_view *v)
{
    v->rules = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    v->checks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    v->scan = put(v->body, gtk_expander_new("Scan or refresh a source into a new catalog"), NULL);
    GtkWidget *form = column(NULL, 5);
    gtk_expander_set_child(GTK_EXPANDER(v->scan), form);
    GtkWidget *mode = row(form, 8);
    v->refresh = put(mode, gtk_check_button_new_with_label("Refresh open catalog"), NULL);
    gtk_widget_set_sensitive(v->refresh, FALSE);
    v->incremental = put(mode, gtk_check_button_new_with_label(
        "Reuse unchanged verified hashes instead of rehashing all files"), NULL);
    v->retry_back = action(mode, "Check full scope instead", "border", G_CALLBACK(retry_issues), v);
    GtkWidget *file_row = row(form, 6);
    v->root_path = input(file_row, "Source folder", "");
    choose(file_row, v->root_path, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    v->new_catalog = input(file_row, "Unused .cci outside the source", "");
    choose(file_row, v->new_catalog, GTK_FILE_CHOOSER_ACTION_SAVE);
    GtkWidget *names = v->identity_fields = row(form, 6);
    v->name = input(names, "Source name", "");
    v->comment = input(names, "Comment (optional)", "");
    GtkWidget *controls = row(form, 8);
    GtkWidget *scope = v->scope_fields = row(controls, 8);
    v->whole = put(scope, gtk_check_button_new_with_label("Whole root"), NULL);
    v->restricted = put(scope, gtk_check_button_new_with_label("Exclude selected paths"), NULL);
    gtk_check_button_set_group(GTK_CHECK_BUTTON(v->restricted), GTK_CHECK_BUTTON(v->whole));
    GtkWidget *expand = action(scope, "Browse scope", "link", G_CALLBACK(expand_scope), v);
    v->confirm = action(controls, "Review scan", "primary", G_CALLBACK(review_scan), v);
    GtkWidget *columns = row(form, 8);
    v->scope = g_list_store_new(GTK_TYPE_STRING_OBJECT);
    GtkTreeListModel *model = gtk_tree_list_model_new(G_LIST_MODEL(g_object_ref(v->scope)), FALSE,
                                                      FALSE, scope_children, NULL, NULL);
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "bind", G_CALLBACK(bind_scope), v);
    g_signal_connect(factory, "unbind", G_CALLBACK(unbind_scope), v);
    GtkNoSelection *selection = gtk_no_selection_new(G_LIST_MODEL(model));
    v->tree = gtk_list_view_new(GTK_SELECTION_MODEL(selection), factory);
    g_object_set_data(G_OBJECT(v->tree), "expand", expand);
    v->tree_scroll = cc_file_scroll(scroll(columns, v->tree));
    gtk_widget_set_size_request(v->tree_scroll, 270, 125);
    v->review = caption(NULL, "mono", "%s", "");
    gtk_label_set_ellipsize(GTK_LABEL(v->review), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(v->review), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(v->review), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(v->review), TRUE);
    gtk_widget_set_size_request(scroll(columns, v->review), 270, 125);
    caption(form, "sub", "Primary data only. Reparse points are recorded without traversal. "
                         "Windows ACLs and alternate streams are excluded. Modes are projected.");
    GtkWidget *edits[] = {v->root_path, v->new_catalog, v->name, v->comment};
    for (guint i = 0; i < G_N_ELEMENTS(edits); ++i) {
        g_signal_connect(edits[i], "changed", G_CALLBACK(invalidate_scan), v);
    }
    g_signal_connect(v->whole, "toggled", G_CALLBACK(scope_toggle), v);
    g_signal_connect(v->restricted, "toggled", G_CALLBACK(scope_toggle), v);
    g_signal_connect(v->refresh, "toggled", G_CALLBACK(invalidate_scan), v);
    g_signal_connect(v->incremental, "toggled", G_CALLBACK(invalidate_scan), v);
    invalidate_scan(NULL, v);
}

void win_catalog_home(struct desk *d)
{
    struct catalog_view *v = g_new0(struct catalog_view, 1);
    v->reader = reader_executable();
    g_object_set_data_full(G_OBJECT(d->home), "catalog-view", v, free_catalog_view);
    v->body = column(d->home, 12);
    gtk_widget_set_vexpand(v->body, TRUE);
    gtk_widget_add_css_class(v->body, "pad");
    caption(v->body, "title", "CCurate    /    Catalogs, projects and archives");
    caption(v->body, "sub",
            "Create catalogs and project drafts, or inspect a saved project or portable ledger. "
            "Review the selected paths before copying, restoring or relocating files.");
    GtkWidget *line = row(v->body, 8);
    v->entry = input(line, "Project (.ccp), catalog (.cci) or ledger (.ccr)", "");
    choose(line, v->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    GtkWidget *open = v->open = reader_button(v, line, "Open catalog", reader_info, NULL);
    GtkWidget *open_project = v->draft_open =
        reader_button(v, line, "Open project", reader_info, NULL);
    g_object_set_data(G_OBJECT(open_project), "project", GINT_TO_POINTER(1));
    GtkWidget *open_ledger = reader_button(v, line, "Open ledger", reader_info, NULL);
    g_object_set_data(G_OBJECT(open_ledger), "ledger", GINT_TO_POINTER(1));
    scan_form(v);
    draft_form(v);
    GtkWidget *browser = column(NULL, 8);
    v->controls = row(browser, 6);
    GtkWidget *columns = row(browser, 12);
    gtk_widget_set_vexpand(columns, TRUE);
    v->summary = column(NULL, 8);
    v->table = column(NULL, 5);
    v->properties = column(NULL, 8);
    scroll(columns, v->summary);
    cc_file_scroll(scroll(columns, v->table));
    scroll(columns, v->properties);
    GtkWidget *bar = row(d->home, 10);
    gtk_widget_add_css_class(bar, "status");
    v->spinner = put(bar, gtk_spinner_new(), NULL);
    v->status = stretch(caption(bar, "sub", "Open a project, catalog or archive ledger to begin."));
    v->cancel = action(bar, "Cancel", "border", G_CALLBACK(cancel_reader), v);
    gtk_widget_set_sensitive(v->cancel, FALSE);
    gtk_widget_set_sensitive(v->controls, FALSE);
    v->comparison = cc_win_compare_new(v->body, browser, v->status, v->reader, launch_compare, v);
    g_signal_connect(v->entry, "changed", G_CALLBACK(reset_catalog), v);
    if (d->project && *d->project && strcmp(d->project, "--smoke")) {
        gtk_editable_set_text(GTK_EDITABLE(v->entry), d->project);
        const char *ext = strrchr(d->project, '.');
        GtkWidget *launch = ext && !g_ascii_strcasecmp(ext, ".ccp") ? open_project
                            : ext && !g_ascii_strcasecmp(ext, ".ccr") ? open_ledger : open;
        g_signal_emit_by_name(launch, "clicked");
    }
}
#endif
