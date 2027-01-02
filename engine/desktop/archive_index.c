#include "ccurate/maintenance_reply.h"
#include "row_window.h"
#include "ccurate/inspection.h"
#include "confirmation.h"
#include "context.h"
#include "file_evidence.h"
#include "folder_picker.h"
#include "preview.h"

static void load_names(GtkWidget *button, gpointer data);

/* Browsing original names, verifying one archived file and checking a restore
 * are independent reads. Each widget owns its serial and cancellation slot.
 * The expander can keep a widget alive outside the tab's visible hierarchy. */
struct archive_query {
    struct page request;
    GWeakRef tab;
};

static void release_query(gpointer data)
{
    struct archive_query *q = data;
    stop_directory(&q->request);
    g_weak_ref_clear(&q->tab);
    g_free(q);
}

static void add_query(struct page *p, GtkWidget *area)
{
    struct archive_query *q = g_new0(struct archive_query, 1);
    g_weak_ref_init(&q->tab, G_OBJECT(p->box));
    q->request.desk = p->desk;
    q->request.type = archive;
    q->request.box = q->request.header = area;
    g_object_set_data_full(G_OBJECT(area), "archive-query", q, release_query);
}

static GtkWidget *query_tab(struct page *query, const char *role)
{
    struct archive_query *q = (struct archive_query *)query;
    GtkWidget *tab = g_weak_ref_get(&q->tab);
    if (tab && g_object_get_data(G_OBJECT(tab), role) != query->box)
        g_clear_object(&tab);
    return tab;
}

static struct page *query_for(struct page *p, const char *role)
{
    GtkWidget *area = g_object_get_data(G_OBJECT(p->box), role);
    return area ? g_object_get_data(G_OBJECT(area), "archive-query") : NULL;
}

static void invalidate_query(struct page *query)
{
    if (query) {
        stop_directory(query);
        ++query->serial;
    }
}

static void clear_preview(struct page *p)
{
    GObject *obj = G_OBJECT(p->box);
    invalidate_query(query_for(p, "archive-preview"));
    g_object_set_data(obj, "archive-verified", NULL);
    g_object_set_data(obj, "preview-panel", NULL);
    g_object_set_data(obj, "archive-file", NULL);
    clear_box(g_object_get_data(obj, "archive-preview"));
}

void cc_close_archive(struct page *p)
{
    GObject *obj = G_OBJECT(p->box);
    cc_release_restore(p, "Restore check released. Check the original paths again.");
    GtkExpander *manage = g_object_get_data(obj, "manage");
    if (manage && g_object_get_data(obj, "maintenance"))
        gtk_expander_set_expanded(manage, FALSE);
    struct page *query = query_for(p, "archive-preview");
    if (query && query->directory_request) {
        /* A pending external open must not outlive its tab. A decoder
         * already running on verified data may still finish for Undo. */
        clear_preview(p);
        caption(query->box, "sub", "Check cancelled. Choose Preview copy again.");
    }
}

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
    cc_release_restore(p, NULL);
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

static gboolean same_index(GObject *owner, const struct cc_maintenance_reply *reply)
{
    const guint8 *digest = g_object_get_data(owner, "archive-digest");
    return digest && !memcmp(digest, reply->digest, sizeof(reply->digest)) &&
           !g_strcmp0(reply->uuid, g_object_get_data(owner, "archive-uuid"));
}

static void file_ready(struct desk *d, struct page *query, char **lines, const char *error)
{
    g_autoptr(GtkWidget) tab = query_tab(query, "archive-preview");
    if (!tab)
        return;
    GObject *obj = G_OBJECT(tab);
    struct page *p = g_object_get_data(obj, "page");
    GtkWidget *area = query->box;
    clear_box(area);
    g_object_set_data(obj, "archive-verified", NULL);
    const char *path = g_object_get_data(obj, "archive-file");
    (void)lines;
    const struct cc_maintenance_reply *record =
        g_object_get_data(G_OBJECT(area), "maintenance-reply");
    if (!error && (!record || record->kind != CC_MAINT_FILE || !same_index(obj, record)))
        error = "The archive changed. Browse the original names again.";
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

static void check_file(struct page *p, gboolean open_external, const char *selection)
{
    GObject *obj = G_OBJECT(p->box);
    const char *path = selection ? selection : g_object_get_data(obj, "archive-file");
    const char *identity = g_object_get_data(obj, "archive-uuid");
    const char *target = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    GtkWidget *area = g_object_get_data(obj, "archive-preview");
    if (!path || !identity || p->desk->busy || !g_path_is_absolute(target)) {
        message(p->desk, "Wait for the current job and select a recorded archive file.");
        return;
    }
    if (selection) {
        g_object_set_data_full(obj, "archive-file", g_strdup(path), g_free);
        p->media_position = 0;
    }
    g_object_set_data(obj, "preview-panel", NULL);
    g_object_set_data(obj, "archive-verified", NULL);
    clear_box(area);
    caption(area, "sub", "Verifying archived content and metadata…");
    g_object_set_data(obj, "archive-open", GINT_TO_POINTER(open_external));
    request(p->desk, query_for(p, "archive-preview"), file_ready, "archive-file",
            target, identity, path, NULL);
}

void cc_preview_archive(struct page *p, gboolean open_external)
{
    check_file(p, open_external, NULL);
}

static void preview_copy(GtkWidget *button, gpointer data)
{
    check_file(data, FALSE, g_object_get_data(G_OBJECT(button), "physical-path"));
}

static const char *check_label(enum cc_archive_result state)
{
    switch (state) {
    case CC_NAME_MATCHED: return "Matches recorded facts";
    case CC_NAME_INACCESSIBLE: return "Missing or inaccessible copy";
    case CC_NAME_TYPE: return "Expected a folder";
    case CC_NAME_CONTENT: return "Content check failed";
    case CC_NAME_METADATA: return "Metadata differs";
    case CC_NAME_INCOMPLETE: return "Copy pending";
    default: return "Changed during check";
    }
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
    invalidate_query(query_for(p, "archive-list"));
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

static void more_names(struct page *query, GtkWidget *list, guint64 first)
{
    g_autoptr(GtkWidget) tab = query_tab(query, "archive-list");
    if (!tab)
        return;
    struct page *p = g_object_get_data(G_OBJECT(tab), "page");
    char **scope = g_object_get_data(G_OBJECT(p->box), "archive-scope");
    if (!scope || strcmp(scope[0], gtk_editable_get_text(GTK_EDITABLE(p->entry)))) {
        cc_rows_problem(list, "The archive changed. Browse the original names again.");
        return;
    }
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first * 100);
    replace(&scope[3], offset);
    request(p->desk, query, names_ready, "archive-names", scope[0], scope[1], scope[2], offset,
            "100", NULL);
}

static void names_ready(struct desk *d, struct page *query, char **lines, const char *error)
{
    g_autoptr(GtkWidget) tab = query_tab(query, "archive-list");
    if (!tab)
        return;
    GObject *obj = G_OBJECT(tab);
    struct page *p = g_object_get_data(obj, "page");
    char **scope = g_object_get_data(obj, "archive-scope");
    (void)lines;
    if (!scope) {
        return;
    }
    GtkWidget *root_list = g_object_get_data(obj, "archive-list");
    GtkWidget *mounted = cc_rows_fetched(query);
    GtkWidget *list = name_block(p, scope[3]);
    gboolean fresh = gtk_widget_get_parent(list) == root_list;
    clear_box(list);
    const struct cc_maintenance_reply *reply =
        g_object_get_data(G_OBJECT(query->box), "maintenance-reply");
    if (!reply || reply->kind != CC_MAINT_NAMES ||
        reply->offset != g_ascii_strtoull(scope[3], NULL, 10)) {
        if (mounted)
            cc_rows_problem(mounted, error);
        caption(list, "gold", "%s", error ? error : "Read the original names again.");
        action(list, "Open archive", "border", G_CALLBACK(open_archive), p);
        return;
    }
    GtkWidget *nav = row(list, 6);
    GtkWidget *summary = column(list, 4);
    guint64 total = reply->total, offset = reply->offset;
    if (!mounted && fresh && !offset && !reply->verifying) {
        g_object_set_data_full(obj, "archive-uuid", g_strdup(reply->uuid), g_free);
        g_object_set_data_full(obj, "archive-digest",
                               g_memdup2(reply->digest, sizeof(reply->digest)), g_free);
    } else if (!same_index(obj, reply)) {
        cc_clear_archive_index(p);
        caption(root_list, "gold", "The archive changed. Browse the original names again.");
        return;
    }
    if (!offset && *scope[1]) {
        link_folder(nav, "Sources", p, "", "", 0);
    }
    if (!offset && *scope[2]) {
        g_autofree char *parent = g_path_get_dirname(scope[2]);
        link_folder(nav, "Up", p, scope[1], !strcmp(parent, ".") ? "" : parent, 0);
        g_autofree char *folder = cc_display_path(scope[2]);
        stretch(caption(nav, "strong", "%s", folder));
    }
    if (!offset) {
        caption(nav, "sub", "%" G_GUINT64_FORMAT " entries", total);
        caption(summary, "mono", "Archive    %s", reply->uuid);
    }
    if (!total && *scope[1] && !*scope[2]) {
        caption(summary, "gold", "No original names are recorded here for this source.");
        action(summary, "Open another archive", "border", G_CALLBACK(open_archive), p);
    }
    gboolean mappings = FALSE, folders = FALSE;
    for (size_t i = 0; i < reply->length; ++i) {
        const struct cc_archive_name *entry = reply->names + i;
        mappings |= *entry->destination != 0;
        GtkWidget *line = row(list, 8);
        cc_row_context(line, p);
        g_autofree char *name = cc_display_path(entry->leaf);
        g_object_set_data_full(G_OBJECT(line), "archive-row", g_strdup(name), g_free);
        if (entry->kind == CC_NAME_SOURCE) {
            g_autofree char *source = cc_display_path(entry->label);
            link_folder(line, source, p, entry->uuid, "", 0);
            stretch(caption(line, "mono", "%s", entry->uuid));
        } else if (entry->kind == CC_NAME_FOLDER) {
            g_autofree char *path = g_strconcat(scope[2], *scope[2] ? "/" : "", entry->leaf, NULL);
            link_folder(line, name, p, entry->uuid, path, 0);
            if (*entry->destination) {
                folders = TRUE;
                g_autofree char *target_path = cc_display_path(entry->destination);
                stretch(caption(line, "mono", "→ %s", target_path));
                if (entry->result)
                    caption(line, entry->result == CC_NAME_MATCHED ? "mint" : "gold",
                            "%s", check_label(entry->result));
            }
        } else {
            g_autofree char *path = cc_display_path(entry->destination);
            g_autofree char *bytes = g_format_size_full(entry->bytes, G_FORMAT_SIZE_IEC_UNITS);
            GtkWidget *file = stretch(caption(line, "mono", "%s → %s", name, path));
            gtk_label_set_selectable(GTK_LABEL(file), TRUE);
            gtk_widget_set_tooltip_text(file, gtk_label_get_text(GTK_LABEL(file)));
            caption(line, "sub", "%s", bytes);
            gboolean checked = entry->result != CC_NAME_UNTESTED;
            gboolean match = checked && entry->result == CC_NAME_MATCHED;
            if (checked)
                caption(line, match ? "mint" : "gold", "%s", check_label(entry->result));
            if ((!checked || match) && entry->state == CC_NAME_RECORDED) {
                GtkWidget *preview_btn = action(line, "Preview copy", "link",
                                                G_CALLBACK(preview_copy), p);
                g_object_set_data_full(G_OBJECT(preview_btn), "physical-path",
                                       g_strdup(entry->destination), g_free);
            }
            if (d->project && *d->project && entry->state == CC_NAME_RECORDED && *entry->destination) {
                GtkWidget *pick = action(line, "Select in Manage files", "link",
                                         G_CALLBACK(choose_physical), p);
                g_object_set_data_full(G_OBJECT(pick), "physical-path", g_strdup(entry->destination), g_free);
            }
            g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(entry->completed);
            if (stamp && entry->completed) {
                g_autofree char *date = g_date_time_format(stamp, "%F %T");
                caption(line, "mono", "%s", date);
            }
        }
        gboolean recorded = entry->state == CC_NAME_RECORDED;
        caption(line, recorded ? "sub" : "gold", "%s", recorded ? "recorded" :
                entry->state == CC_NAME_PENDING ? "pending" : "unchecked");
        if (recorded) {
            GtkWidget *pick = action(line, "Select for restore", "link",
                                     G_CALLBACK(choose_restore), p);
            char *path = entry->kind == CC_NAME_SOURCE ? g_strdup("") :
                         g_strconcat(scope[2], *scope[2] ? "/" : "", entry->leaf, NULL);
            g_object_set_data_full(G_OBJECT(pick), "source", g_strdup(entry->uuid), g_free);
            g_object_set_data_full(G_OBJECT(pick), "original", path, g_free);
        }
    }
    if (mappings) {
        g_autofree char *title = g_strdup_printf("Verify names %" G_GUINT64_FORMAT
                                                "–%" G_GUINT64_FORMAT,
                                                offset + 1, MIN(total, offset + 100));
        GtkWidget *verify = link_folder(nav, title, p, scope[1], scope[2], offset);
        g_object_set_data_full(G_OBJECT(verify), "verify", g_strdup(reply->uuid), g_free);
    }
    if (reply->verifying) {
        caption(summary, error ? "gold" : "mint",
                "%s    /    %" G_GUINT64_FORMAT " checked    /    %" G_GUINT64_FORMAT
                " need attention", folders ? "Visible mappings" : "Visible file mappings",
                (guint64)reply->checked, (guint64)reply->failed);
        caption(summary, "sub", "Only the selected range is checked, once per distinct "
                                "output. Implied parents are excluded. Imports stay inactive.");
    }
    if (fresh && total > 100) {
        /* GtkExpander unparents the collapsed form. Never mount a scroll
         * range without a viewport or implicitly start a new check. */
        if (!gtk_widget_get_ancestor(root_list, GTK_TYPE_SCROLLED_WINDOW)) {
            clear_box(root_list);
            link_folder(root_list, "Show original names", p, scope[1], scope[2], 0);
            return;
        }
        GtkWidget *batch = column(NULL, 6);
        g_object_ref(list);
        gtk_box_remove(GTK_BOX(root_list), list);
        gtk_box_append(GTK_BOX(batch), list);
        g_object_unref(list);
        cc_rows_present(query, root_list, batch, 1 + (total - 1) / 100, more_names);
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
    if (identity || !strcmp(offset, "0"))
        clear_preview(p);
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
    request(p->desk, query_for(p, "archive-list"), names_ready, "archive-names",
            scope[0], scope[1], scope[2], scope[3], "100", verify ? "--verify" : NULL, verify, NULL);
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

void cc_clear_archive_index(struct page *p)
{
    invalidate_query(query_for(p, "archive-list"));
    clear_preview(p);
    g_object_set_data(G_OBJECT(p->box), "archive-scope", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "archive-list"));
}

static void exchanged(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    cc_clear_archive_index(p);
    GtkWidget *list = g_object_get_data(G_OBJECT(p->box), "archive-list");
    (void)lines;
    const struct cc_maintenance_reply *reply =
        g_object_get_data(G_OBJECT(p->box), "maintenance-reply");
    if (error || !reply)
        caption(list, "gold", "%s", error ? error : "Read the archive again.");
    else if (reply->kind == CC_MAINT_IMPORT)
        caption(list, "mint", "Unchecked index imported. Audit before using the archive.");
    else if (reply->kind == CC_MAINT_INDEX)
        caption(list, "mint", "Portable archive index saved.");
    else if (reply->kind == CC_MAINT_ACTIVATE)
        caption(list, "mint", "Verified and activated %" G_GUINT64_FORMAT " placements.",
                (guint64)reply->placements);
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
    cc_clear_archive_index(p);
    cc_release_restore(p, NULL);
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
    add_query(p, g_object_get_data(obj, "archive-preview"));
    add_query(p, g_object_get_data(obj, "archive-list"));
    g_signal_connect_swapped(p->entry, "changed", G_CALLBACK(cc_clear_archive_index), p);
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
