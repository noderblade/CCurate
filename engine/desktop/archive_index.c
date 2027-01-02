#include "row_window.h"
#include "ccurate/inspection.h"
#include "confirmation.h"
#include "context.h"
#include "file_evidence.h"
#include "folder_picker.h"
#include "preview.h"

static void load_names(GtkWidget *button, gpointer data);

static GtkWidget *link_folder(GtkWidget *parent, const char *title, struct page *p,
                              const char *source, const char *folder, guint64 offset)
{
    GtkWidget *b = action(parent, title, "link", G_CALLBACK(load_names), p);
    g_object_set_data_full(G_OBJECT(b), "uuid", g_strdup(source), g_free);
    g_object_set_data_full(G_OBJECT(b), "folder", g_strdup(folder), g_free);
    g_object_set_data_full(G_OBJECT(b), "offset",
                           g_strdup_printf("%" G_GUINT64_FORMAT, offset), g_free);
    return b;
}

static void choose_physical(GtkWidget *button, gpointer data)
{
    cc_select_archive_item(data, g_object_get_data(G_OBJECT(button), "physical-path"), NULL);
}

static void choose_restore(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GObject *obj = G_OBJECT(p->box);
    const char *source = g_object_get_data(G_OBJECT(button), "source");
    const char *path = g_object_get_data(G_OBJECT(button), "original");
    GtkEditable *entry = g_object_get_data(obj, "subtree");
    gtk_editable_set_text(g_object_get_data(obj, "source"), source);
    gboolean raw = !g_utf8_validate(path, -1, NULL) || strpbrk(path, "\r\n\t");
    g_autofree char *escaped = raw ? g_uri_escape_string(path, "/", FALSE) : NULL;
    gtk_editable_set_text(entry, raw ? escaped : path);
    g_object_set_data_full(G_OBJECT(entry), "raw-path", raw ? g_strdup(path) : NULL, g_free);
    gtk_editable_set_editable(entry, !raw);
    gtk_widget_set_visible(g_object_get_data(obj, "raw-notice"), raw);
    clear_box(g_object_get_data(obj, "report"));
    gtk_widget_grab_focus(g_object_get_data(obj, "to"));
    message(p->desk, "Choose a separate restore folder, then check the selected paths.");
}

static void open_copy(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_preview_archive(data, TRUE);
}

static void file_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    GObject *obj = G_OBJECT(p->box);
    GtkWidget *area = g_object_get_data(obj, "archive-preview");
    clear_box(area);
    g_object_set_data(obj, "archive-verified", NULL);
    const char *path = g_object_get_data(obj, "archive-file");
    (void)lines;
    if (error || !path || !d->inspection_reply || !d->inspection_reply->live_path) {
        cc_preview_problem(area, error ? error : "Choose the recorded file again.");
        return;
    }
    gboolean external = g_object_get_data(obj, "archive-open") != NULL;
    g_autofree char *display = cc_display_path(path);
    GtkWidget *bar = row(area, 6);
    stretch(caption(bar, "strong", "Verified archived copy    /    %s", display));
    GtkWidget *open = action(bar, "Open archived copy", "border",
                             G_CALLBACK(open_copy), p);
    cc_shortcut_hint(p->desk, open, "Open archived copy", "Ctrl+Enter", CC_HINT_SUFFIX);
    g_object_set_data(obj, "archive-verified", open);
    cc_file_checksum(area, d->inspection_reply, TRUE);
    caption(area, "gold", "Opening in another application may change the archived file.");
    g_object_set_data(obj, "preview-panel", column(area, 4));
    cc_decode_file(d, p, external);
}

void cc_preview_archive(struct page *p, gboolean open_external)
{
    GObject *obj = G_OBJECT(p->box);
    const char *path = g_object_get_data(obj, "archive-file");
    const char *identity = g_object_get_data(obj, "archive-uuid");
    const char *target = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    GtkWidget *area = g_object_get_data(obj, "archive-preview");
    if (!path || !identity || p->desk->busy || !g_path_is_absolute(target)) {
        message(p->desk, "Wait for the current job and select a recorded archive file.");
        return;
    }
    g_object_set_data(obj, "archive-verified", NULL);
    clear_box(area);
    caption(area, "sub", "Verifying archived content and metadata…");
    g_object_set_data(obj, "archive-open", GINT_TO_POINTER(open_external));
    request(p->desk, p, file_ready, "archive-file", target, identity, path, NULL);
}

static void preview_copy(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(button), "physical-path");
    g_object_set_data_full(G_OBJECT(p->box), "archive-file", g_strdup(path), g_free);
    p->media_position = 0;
    cc_preview_archive(p, FALSE);
}

static const char *check_label(const char *state)
{
    if (!strcmp(state, "matched"))
        return "Matches recorded facts";
    if (!strcmp(state, "inaccessible"))
        return "Missing or inaccessible copy";
    if (!strcmp(state, "type"))
        return "Expected a folder";
    if (!strcmp(state, "content"))
        return "Content check failed";
    if (!strcmp(state, "metadata"))
        return "Metadata differs";
    if (!strcmp(state, "pending"))
        return "Copy pending";
    return "Changed during check";
}

/* A checked range owns its verification controls and result together.
 * Locate only attached blocks. Re-reading an evicted range is always a
 * metadata query, never an implicit verification of archived payloads. */
static GtkWidget *find_block(GtkWidget *parent, const char *offset)
{
    for (GtkWidget *w = gtk_widget_get_first_child(parent); w; w = gtk_widget_get_next_sibling(w)) {
        const char *start = g_object_get_data(G_OBJECT(w), "name-start");
        if (start) {
            if (!strcmp(start, offset))
                return w;
        } else if (GTK_IS_BOX(w)) {
            GtkWidget *match = find_block(w, offset);
            if (match)
                return match;
        }
    }
    return NULL;
}

static GtkWidget *name_block(struct page *p, const char *offset)
{
    GtkWidget *list = g_object_get_data(G_OBJECT(p->box), "archive-list");
    GtkWidget *block = find_block(list, offset);
    if (!block) {
        block = column(list, 6);
        g_object_set_data_full(G_OBJECT(block), "name-start", g_strdup(offset), g_free);
    }
    return block;
}

static void cancel_name_check(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    stop_directory(p);
    ++p->serial;
    char **scope = g_object_get_data(G_OBJECT(p->box), "archive-scope");
    if (!scope)
        return;
    GtkWidget *list = name_block(p, scope[3]);
    clear_box(list);
    caption(list, "sub", "Name check cancelled. No mappings changed.");
    link_folder(list, "Show original names", p, scope[1], scope[2],
                g_ascii_strtoull(scope[3], NULL, 10));
}

static void open_archive(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    cc_browse_folder(p->entry);
}

static void read_folder(struct page *p, const char *source, const char *path, const char *offset,
                        const char *identity);

static void names_ready(struct desk *d, struct page *p, char **lines, const char *error);

static void more_names(struct page *p, GtkWidget *list, guint64 first)
{
    char **scope = g_object_get_data(G_OBJECT(p->box), "archive-scope");
    if (!scope || strcmp(scope[0], gtk_editable_get_text(GTK_EDITABLE(p->entry)))) {
        cc_rows_problem(list, "The archive changed. Browse the original names again.");
        return;
    }
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first * 100);
    replace(&scope[3], offset);
    request(p->desk, p, names_ready, "archive-names", scope[0], scope[1], scope[2], offset,
            "100", NULL);
}

static void names_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    GObject *obj = G_OBJECT(p->box);
    char **scope = g_object_get_data(obj, "archive-scope");
    (void)d;
    if (!scope) {
        return;
    }
    GtkWidget *root_list = g_object_get_data(obj, "archive-list");
    GtkWidget *mounted = cc_rows_fetched(p);
    GtkWidget *list = name_block(p, scope[3]);
    gboolean fresh = gtk_widget_get_parent(list) == root_list;
    clear_box(list);
    gboolean complete = FALSE, mappings = FALSE, folders = FALSE;
    for (size_t i = 0; lines && lines[i]; ++i) {
        complete |= g_str_has_prefix(lines[i], "page\t");
    }
    if (!complete) {
        if (mounted)
            cc_rows_problem(mounted, error);
        caption(list, "gold", "%s", error ? error : "Read the original names again.");
        action(list, "Open archive", "border", G_CALLBACK(open_archive), p);
        return;
    }
    GtkWidget *nav = row(list, 6);
    GtkWidget *summary = column(list, 4);
    guint64 total = 0;
    guint64 offset = g_ascii_strtoull(scope[3], NULL, 10);
    if (!offset && *scope[1]) {
        link_folder(nav, "Sources", p, "", "", 0);
    }
    if (!offset && *scope[2]) {
        g_autofree char *parent = g_path_get_dirname(scope[2]);
        link_folder(nav, "Up", p, scope[1], !strcmp(parent, ".") ? "" : parent, 0);
        g_autofree char *folder = cc_display_path(scope[2]);
        stretch(caption(nav, "strong", "%s", folder));
    }
    for (size_t i = 0; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 3);
        if (!entry) {
            continue;
        }
        if (!strcmp(entry[0], "page")) {
            total = g_ascii_strtoull(entry[1], NULL, 10);
            if (!offset) {
                caption(nav, "sub", "%s entries", entry[1]);
                caption(summary, "mono", "Archive    %s", entry[2]);
            }
            if (!mounted && fresh && !offset) {
                g_object_set_data_full(obj, "archive-uuid", g_strdup(entry[2]), g_free);
                g_object_set_data_full(obj, "archive-count", g_strdup(entry[1]), g_free);
            } else if (g_strcmp0(entry[2], g_object_get_data(obj, "archive-uuid")) ||
                       g_strcmp0(entry[1], g_object_get_data(obj, "archive-count"))) {
                clear_box(root_list);
                caption(root_list, "gold", "The archive changed. Browse the original names again.");
                return;
            }
            if (!total && *scope[1] && !*scope[2]) {
                caption(summary, "gold", "No original names are recorded here for this source.");
                action(summary, "Open another archive", "border", G_CALLBACK(open_archive), p);
            }
            if (mappings) {
                g_autofree char *title = g_strdup_printf("Verify names %" G_GUINT64_FORMAT
                                                        "–%" G_GUINT64_FORMAT,
                                                        offset + 1, MIN(total, offset + 100));
                GtkWidget *verify = link_folder(nav, title, p, scope[1], scope[2], offset);
                g_object_set_data_full(G_OBJECT(verify), "verify", g_strdup(entry[2]), g_free);
            }
            if (g_strv_length(entry) >= 5) {
                caption(summary, error ? "gold" : "mint",
                        "%s    /    %s checked    /    %s need attention",
                        folders ? "Visible mappings" : "Visible file mappings", entry[3], entry[4]);
                caption(summary, "sub", "Only the selected range is checked, once per distinct "
                                        "output. Implied parents are excluded. Imports stay inactive.");
            }
            continue;
        }
        if (strcmp(entry[0], "name") || g_strv_length(entry) < 9) {
            continue;
        }
        mappings |= *entry[5] != 0;
        GtkWidget *line = row(list, 8);
        cc_row_context(line, p);
        g_autofree char *name = cc_display_path(entry[3]);
        g_object_set_data_full(G_OBJECT(line), "archive-row", g_strdup(name), g_free);
        if (!strcmp(entry[1], "source")) {
            g_autofree char *source = cc_display_path(entry[4]);
            link_folder(line, source, p, entry[2], "", 0);
            stretch(caption(line, "mono", "%s", entry[2]));
        } else if (!strcmp(entry[1], "dir")) {
            g_autofree char *path = g_strconcat(scope[2], *scope[2] ? "/" : "", entry[3], NULL);
            link_folder(line, name, p, entry[2], path, 0);
            if (*entry[5]) {
                folders = TRUE;
                g_autofree char *target_path = cc_display_path(entry[5]);
                stretch(caption(line, "mono", "→ %s", target_path));
                if (entry[9])
                    caption(line, !strcmp(entry[9], "matched") ? "mint" : "gold",
                            "%s", check_label(entry[9]));
            }
        } else {
            g_autofree char *path = cc_display_path(entry[5]);
            g_autofree char *bytes = size_text(entry[7]);
            GtkWidget *file = stretch(caption(line, "mono", "%s → %s", name, path));
            gtk_label_set_selectable(GTK_LABEL(file), TRUE);
            gtk_widget_set_tooltip_text(file, gtk_label_get_text(GTK_LABEL(file)));
            caption(line, "sub", "%s", bytes);
            gboolean checked = entry[9] != NULL;
            gboolean match = checked && !strcmp(entry[9], "matched");
            if (checked)
                caption(line, match ? "mint" : "gold", "%s", check_label(entry[9]));
            if ((!checked || match) && !strcmp(entry[6], "recorded")) {
                GtkWidget *preview_btn = action(line, "Preview copy", "link",
                                                G_CALLBACK(preview_copy), p);
                g_object_set_data_full(G_OBJECT(preview_btn), "physical-path",
                                       g_strdup(entry[5]), g_free);
            }
            if (d->project && *d->project && !strcmp(entry[6], "recorded") && *entry[5]) {
                GtkWidget *pick = action(line, "Select in Manage files", "link",
                                         G_CALLBACK(choose_physical), p);
                g_object_set_data_full(G_OBJECT(pick), "physical-path", g_strdup(entry[5]), g_free);
            }
            g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(
                g_ascii_strtoll(entry[8], NULL, 10));
            if (stamp && strcmp(entry[8], "0")) {
                g_autofree char *date = g_date_time_format(stamp, "%F %T");
                caption(line, "mono", "%s", date);
            }
        }
        gboolean recorded = !strcmp(entry[6], "recorded");
        caption(line, recorded ? "sub" : "gold", "%s", entry[6]);
        if (recorded) {
            GtkWidget *pick = action(line, "Select for restore", "link",
                                     G_CALLBACK(choose_restore), p);
            char *path = !strcmp(entry[1], "source") ? g_strdup("") :
                         g_strconcat(scope[2], *scope[2] ? "/" : "", entry[3], NULL);
            g_object_set_data_full(G_OBJECT(pick), "source", g_strdup(entry[2]), g_free);
            g_object_set_data_full(G_OBJECT(pick), "original", path, g_free);
        }
    }
    if (fresh && total > 100) {
        GtkWidget *batch = column(NULL, 6);
        g_object_ref(list);
        gtk_box_remove(GTK_BOX(root_list), list);
        gtk_box_append(GTK_BOX(batch), list);
        g_object_unref(list);
        cc_rows_present(p, root_list, batch, 1 + (total - 1) / 100, more_names);
    }
}

static void read_folder(struct page *p, const char *source, const char *path, const char *offset,
                        const char *identity)
{
    const char *target = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!g_path_is_absolute(target) || p->desk->busy) {
        message(p->desk, "Wait for pending writes and select an archive or a detached index.");
        return;
    }
    GObject *obj = G_OBJECT(p->box);
    if (identity || !strcmp(offset, "0")) {
        g_object_set_data(obj, "archive-verified", NULL);
        g_object_set_data(obj, "archive-file", NULL);
        clear_box(g_object_get_data(obj, "archive-preview"));
    }
    stop_directory(p);
    char *args[] = {(char *)target, (char *)source, (char *)path, (char *)offset, NULL};
    char **scope = g_strdupv(args);
    g_autofree char *verify = g_strdup(identity);
    g_object_set_data_full(G_OBJECT(p->box), "archive-scope", scope, (GDestroyNotify)g_strfreev);
    if (!verify && !strcmp(scope[3], "0"))
        clear_box(g_object_get_data(obj, "archive-list"));
    GtkWidget *list = name_block(p, scope[3]);
    clear_box(list);
    if (verify) {
        GtkWidget *bar = row(list, 6);
        caption(bar, "sub", "Checking visible mappings against the archive…");
        action(bar, "Cancel name check", "border", G_CALLBACK(cancel_name_check), p);
    } else {
        caption(list, "sub", "Reading original names…");
    }
    request(p->desk, p, names_ready, "archive-names", scope[0], scope[1], scope[2], scope[3],
            "100", verify ? "--verify" : NULL, verify, NULL);
}

static void load_names(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (p->action_owner && button == g_object_get_data(G_OBJECT(p->box), "archive-browse")) {
        struct page *source = cc_subject(p, FALSE);
        if (source && source->type == files) {
            read_folder(p, source->id, "", "0", NULL);
            return;
        }
    }
    read_folder(p, g_object_get_data(G_OBJECT(button), "uuid"),
                g_object_get_data(G_OBJECT(button), "folder"),
                g_object_get_data(G_OBJECT(button), "offset"),
                g_object_get_data(G_OBJECT(button), "verify"));
}

static void clear_names(GtkWidget *field, gpointer data)
{
    struct page *p = data;
    (void)field;
    g_object_set_data(G_OBJECT(p->box), "archive-scope", NULL);
    g_object_set_data(G_OBJECT(p->box), "archive-verified", NULL);
    g_object_set_data(G_OBJECT(p->box), "archive-file", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "archive-preview"));
    clear_box(g_object_get_data(G_OBJECT(p->box), "archive-list"));
}

static void exchanged(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    clear_names(NULL, p);
    GtkWidget *list = g_object_get_data(G_OBJECT(p->box), "archive-list");
    caption(list, error ? "gold" : "mint", "%s", error ? error : lines[0]);
}

static void exchange(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *op = g_object_get_data(G_OBJECT(button), "verb");
    const char *target = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    GtkEditable *entry = g_object_get_data(G_OBJECT(p->box), "index-file");
    const char *file = !strcmp(op, "archive-activate") ? NULL : gtk_editable_get_text(entry);
    if (d->busy || d->loading || !g_path_is_absolute(target) ||
        (file && !g_path_is_absolute(file))) {
        message(d, "Choose absolute paths and wait for pending jobs.");
        return;
    }
    clear_names(NULL, p);
    request(d, p, exchanged, op, target, file, NULL);
}

static void return_source(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (!cc_subject(p, TRUE)) {
        message(p->desk, "The original source tab is closed. Open it again from Files.");
    }
    p->action_owner = 0;
    gtk_widget_set_visible(button, FALSE);
}

void cc_index_controls(GtkWidget *parent, struct page *p)
{
    GObject *obj = G_OBJECT(p->box);
    g_object_set_data(obj, "archive-scope", NULL);
    GtkWidget *expand = put(parent, gtk_expander_new("Original names and portable index"), NULL);
    g_object_set_data(obj, "archive-index", expand);
    GtkWidget *form = column(NULL, 6);
    gtk_expander_set_child(GTK_EXPANDER(expand), form);
    GtkWidget *back = action(form, "Return to Files", "border", G_CALLBACK(return_source), p);
    cc_shortcut_hint(p->desk, back, "Return to Files", "Ctrl+H", CC_HINT_SUFFIX);
    g_object_set_data(obj, "archive-back", back);
    gtk_widget_set_visible(back, p->action_owner != 0);
    GtkWidget *browse = link_folder(form, "Browse original names", p, "", "", 0);
    g_object_set_data(obj, "archive-browse", browse);
    caption(form, "sub", "Dates show copy completion. Recorded paths can be browsed offline.");
    GtkWidget *file = row(form, 6);
    GtkWidget *entry = input(file, "Portable index path    /    .ccr", "");
    g_object_set_data(obj, "index-file", entry);
    choose(file, entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    choose(file, entry, GTK_FILE_CHOOSER_ACTION_SAVE);
    GtkWidget *actions = row(form, 6);
    const char *titles[] = {"Save new index", "Import unchecked", "Audit and activate"};
    const char *verbs[] = {"archive-index", "archive-import", "archive-activate"};
    for (unsigned i = 0; i < G_N_ELEMENTS(verbs); ++i) {
        GtkWidget *button = action(actions, titles[i], "border", G_CALLBACK(exchange), p);
        g_object_set_data(G_OBJECT(button), "verb", (gpointer)verbs[i]);
    }
    caption(form, "sub", "Import requires a destination without an archive. Activation rereads "
                         "the recorded files and checks metadata.");
    g_object_set_data(obj, "archive-verified", NULL);
    g_object_set_data(obj, "archive-file", NULL);
    g_object_set_data(obj, "archive-preview", column(form, 4));
    g_object_set_data(obj, "archive-list", column(form, 4));
    g_signal_connect(p->entry, "changed", G_CALLBACK(clear_names), p);
}

void cc_archive_history(struct page *p)
{
    if (!p)
        return;
    struct page *source = p->type == files ? p : NULL;
    if (p->type == archive && p->action_owner) {
        return_source(g_object_get_data(G_OBJECT(p->box), "archive-back"), p);
        return;
    }
    if (p->type != archive)
        p = show(p->desk, archive, NULL, main_group);
    GObject *obj = G_OBJECT(p->box);
    p->action_owner = source ? source->layout_serial : 0;
    gtk_widget_set_visible(g_object_get_data(obj, "archive-back"), source != NULL);
    gtk_expander_set_expanded(g_object_get_data(obj, "archive-index"), TRUE);
    if (!g_path_is_absolute(gtk_editable_get_text(GTK_EDITABLE(p->entry)))) {
        GtkWidget *list = g_object_get_data(obj, "archive-list");
        clear_box(list);
        caption(list, "gold", "Choose the executed archive root, then browse original names.");
        GtkWidget *open = action(list, "Open archive", "primary", G_CALLBACK(open_archive), p);
        gtk_widget_grab_focus(open);
        return;
    }
    if (!source) {
        g_signal_emit_by_name(g_object_get_data(obj, "archive-browse"), "clicked");
        return;
    }
    /* Use the exact source UUID, never a label or the current notebook index.
     * Its original root stays navigable even after a destination rename. */
    read_folder(p, source->id, "", "0", NULL);
}
