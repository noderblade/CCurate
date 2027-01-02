#include "file_evidence.h"
#include "row_window.h"

/* Full values must remain readable and selectable in a narrow split. */
void cc_evidence_text(GtkWidget *widget)
{
    GtkLabel *text = GTK_LABEL(widget);
    gtk_label_set_selectable(text, TRUE);
    gtk_label_set_ellipsize(text, PANGO_ELLIPSIZE_NONE);
    gtk_label_set_max_width_chars(text, 76);
    gtk_label_set_wrap_mode(text, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_wrap(text, TRUE);
}

static void copy_checksum(GtkWidget *button, gpointer data)
{
    gdk_clipboard_set_text(gtk_widget_get_clipboard(button), gtk_label_get_text(GTK_LABEL(data)));
}

void cc_file_checksum(GtkWidget *box, const struct cc_inspection *info, gboolean archived)
{
    const struct cc_entry *file = &info->file;
    if (file->kind != CC_FILE) {
        const char *type = file->kind == CC_DIR ? "folders"
                           : file->kind == CC_LINK ? "symbolic links"
                                                   : "special files";
        caption(box, "sub", "SHA-512 does not apply to %s.", type);
        return;
    }
    if (!file->verified) {
        const char *why = info->read_problem ? info->read_problem : "No verified file read.";
        cc_evidence_text(caption(box, "gold", "Indexed SHA-512 unavailable    /    %s", why));
        return;
    }
    char hash[2 * sizeof(file->key.sha512) + 1];
    cc_hex(file->key.sha512, sizeof(file->key.sha512), hash);
    cc_checksum_value(box, archived ? "Archive SHA-512" : "Indexed SHA-512", hash);
}

/* The label owns the exact 128 digits after the worker's reply is released.
 * Wrapping at a narrow split never inserts whitespace in the clipboard. */
void cc_checksum_value(GtkWidget *box, const char *heading, const char *hash)
{
    if (strlen(hash) != 128 || strspn(hash, "0123456789abcdefABCDEF") != 128) {
        caption(box, "gold", "%s unavailable. Invalid checksum in the reader response.", heading);
        return;
    }
    GtkWidget *section = column(box, 2);
    GtkWidget *line = row(section, 6);
    GtkWidget *title = caption(line, "strong", "%s", heading);
    gtk_widget_set_tooltip_text(title, "Recorded checksum. Live bytes may have changed.");
    GtkWidget *digest = caption(section, "mono", "%s", hash);
    g_autoptr(PangoAttrList) attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_insert_hyphens_new(FALSE));
    gtk_label_set_attributes(GTK_LABEL(digest), attrs);
    gtk_label_set_ellipsize(GTK_LABEL(digest), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(digest), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(digest), PANGO_WRAP_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(digest), 64);
    gtk_label_set_selectable(GTK_LABEL(digest), TRUE);
    gtk_accessible_update_relation(GTK_ACCESSIBLE(digest), GTK_ACCESSIBLE_RELATION_LABELLED_BY,
                                   title, NULL, -1);
    gtk_widget_set_tooltip_text(digest, NULL);
    GtkWidget *copy = action(line, "Copy SHA-512", "link", NULL, NULL);
    g_signal_connect_object(copy, "clicked", G_CALLBACK(copy_checksum), digest, 0);
}

/* One view owns the result and the exact target it was requested for.
 * A new selection invalidates the page serial before replacing the view. */
static void reset_proof(GtkWidget *field, gpointer data)
{
    (void)field;
    struct page *p = data;
    GtkWidget *proof = g_object_get_data(G_OBJECT(p->header), "archive-proof");
    if (g_object_steal_data(G_OBJECT(proof), "running")) {
        stop_directory(p);
        ++p->serial;
        g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    }
    clear_box(proof);
    caption(proof, "sub", "Archive copy unchecked.");
}

static void edited_target(GtkWidget *entry, gpointer data)
{
    struct page *p = g_object_get_data(G_OBJECT(data), "owner");
    if (g_object_get_data(G_OBJECT(p->header), "archive-proof") == data)
        reset_proof(entry, p);
}

const struct cc_statistics_page *cc_statistics_reply(struct page *p)
{
    const struct cc_statistics_page *page = g_object_get_data(G_OBJECT(p->box), "statistics-page");
    return page && page->ready ? page : NULL;
}

gboolean cc_same_ledger(const struct cc_stat_ledger *a, const struct cc_stat_ledger *b)
{
    return *a->uuid && !strcmp(a->uuid, b->uuid) && a->connected == b->connected &&
           a->count == b->count && !memcmp(a->digest, b->digest, sizeof(a->digest));
}

static void placement_rows(GtkWidget *proof, const struct cc_statistics_page *page)
{
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_recorded_copy *item = &page->copies[i];
        GtkWidget *entry = column(proof, 4);
        g_autofree char *path = cc_display_path(item->path);
        caption(entry, "strong", "Archive output    /%s    /    %s", path, item->state);
        if (*item->supplier) {
            g_autofree char *donor = cc_display_path(item->supplier_path);
            g_autofree char *name = cc_display_path(item->supplier_label);
            caption(entry, "sub", "Actual byte supplier    %s    /    %s    (%s)", name, donor,
                    item->supplier);
        } else if (!strcmp(item->state, "recorded")) {
            caption(entry, "sub", "Reused an existing verified output.");
        } else {
            caption(entry, "sub", "No byte supplier recorded.");
        }
    }
}

/* Empty markers may have many output paths. More placements must belong to
 * the original archive and match the original totals, even after scrolling. */
struct placement_stream {
    struct cc_stat_ledger summary;
    char *target;
    GtkWidget *list;
    cc_placement_rows display;
};

static void release_placements(gpointer data)
{
    struct placement_stream *stream = data;
    g_free(stream->target);
    g_free(stream);
}

static void more_placements(struct page *p, GtkWidget *list, guint64 first);

static void append_placements(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *proof = g_object_get_data(G_OBJECT(p->header), "archive-proof");
    struct placement_stream *stream = g_object_get_data(G_OBJECT(proof), "placement-stream");
    if (!stream)
        return;
    g_object_set_data(G_OBJECT(proof), "running", NULL);
    (void)lines;
    const struct cc_statistics_page *page = cc_statistics_reply(p);
    if (error || !page || !cc_same_ledger(&stream->summary, &page->ledger) ||
        page->offset != cc_rows_requested(stream->list)) {
        const char *why = error ? error : "Archive changed. Read the history again.";
        cc_rows_problem(stream->list, why);
        caption(proof, "gold", "%s", why);
        return;
    }
    GtkWidget *batch = column(NULL, 4);
    stream->display(batch, page);
    cc_rows_update(stream->list, batch, page->offset, page->length);
}

static void more_placements(struct page *p, GtkWidget *list, guint64 first)
{
    GtkWidget *proof = g_object_get_data(G_OBJECT(p->header), "archive-proof");
    struct placement_stream *stream = g_object_get_data(G_OBJECT(proof), "placement-stream");
    if (!stream || list != stream->list) {
        cc_rows_problem(list, "Archive changed. Read the history again.");
        return;
    }
    gboolean stats = p->type == statistics;
    gboolean bound = g_object_get_data(G_OBJECT(proof), "bound") != NULL;
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    g_object_set_data(G_OBJECT(proof), "running", GINT_TO_POINTER(1));
    if (stats)
        g_object_set_data(G_OBJECT(p->header), "proof", proof);
    request(p->desk, p, append_placements, "scope", p->desk->project, "--statistics", "ledger",
            stats ? p->selection_id : p->path, stats ? p->path : p->selection, stream->target,
            offset, bound ? "--bound" : NULL, NULL);
}

void cc_file_placements(struct page *p, GtkWidget *proof, const struct cc_statistics_page *page,
                        cc_placement_rows display)
{
    g_object_set_data(G_OBJECT(proof), "placement-stream", NULL);
    if (page->total <= page->length) {
        display(proof, page);
        return;
    }
    gpointer value = g_object_get_data(G_OBJECT(proof), "target");
    struct placement_stream *stream = g_new0(struct placement_stream, 1);
    stream->target = g_strdup(p->type == statistics ? value : gtk_editable_get_text(value));
    stream->summary = page->ledger;
    stream->display = display;
    stream->list = column(NULL, 4);
    display(stream->list, page);
    g_object_set_data_full(G_OBJECT(proof), "placement-stream", stream, release_placements);
    cc_rows_aux(p, proof, stream->list, page->total, 0, page->length, more_placements);
}

static void checked_copy(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *proof = g_object_get_data(G_OBJECT(p->header), "archive-proof");
    if (!proof || !g_object_steal_data(G_OBJECT(proof), "running"))
        return;
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    clear_box(proof);
    (void)lines;
    const struct cc_statistics_page *page = cc_statistics_reply(p);
    if (error || !page || !*page->ledger.uuid) {
        caption(proof, "gold", "%s", error ? error : "Archive evidence unavailable.");
        return;
    }
    const struct cc_stat_ledger *ledger = &page->ledger;
    caption(proof, "mono", "Archive    %s    /    %s", ledger->uuid,
            ledger->connected ? "connected" : "detached");
    if (!ledger->count) {
        caption(proof, "gold", "No recorded copy of this content.");
        return;
    }
    if (!ledger->verified) {
        caption(proof, "gold", "Recorded history only. Archive copy unchecked.");
    } else {
        g_autoptr(GDateTime) stamp =
            g_date_time_new_from_unix_local(ledger->verified);
        g_autofree char *when = stamp ? g_date_time_format(stamp, "%Y-%m-%d %H:%M:%S %Z") : NULL;
        caption(proof, "mint", "Verified archive copy    /    %s", when ? when : "Unknown date");
        caption(proof, "sub", "SHA-512, byte count and recorded metadata matched at this check.");
    }
    cc_file_placements(p, proof, page, placement_rows);
}

static void read_proof(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkWidget *proof = g_object_get_data(G_OBJECT(p->header), "archive-proof");
    GtkEditable *entry = g_object_get_data(G_OBJECT(proof), "target");
    const char *target = gtk_editable_get_text(entry);
    if (!g_path_is_absolute(target) || p->desk->busy || p->desk->loading) {
        message(p->desk, "Choose an absolute archive path and wait for pending jobs.");
        return;
    }
    gboolean audit = g_object_get_data(G_OBJECT(button), "verify") != NULL;
    gboolean bound = g_object_get_data(G_OBJECT(proof), "bound") != NULL;
    clear_box(proof);
    g_object_set_data(G_OBJECT(proof), "running", GINT_TO_POINTER(1));
    GtkWidget *line = row(proof, 6);
    const char *title = audit ? "Checking archived bytes and metadata…" : "Reading archive history…";
    GtkWidget *status = stretch(caption(line, "sub", "%s", title));
    g_object_set_data(G_OBJECT(p->header), "directory-progress", status);
    action(line, "Cancel archive check", "link", G_CALLBACK(reset_proof), p);
    request(p->desk, p, checked_copy, "scope", p->desk->project, "--statistics",
            audit ? "audit-file" : "ledger", p->path, p->selection, target,
            bound ? "--bound" : NULL, NULL);
}

static void copy_controls(struct page *p, GtkWidget *box, gboolean bound)
{
    GtkWidget *expand = put(box, gtk_expander_new(NULL), NULL);
    GtkWidget *title = caption(NULL, NULL, "Archive copy    /    History and live check");
    gtk_expander_set_label_widget(GTK_EXPANDER(expand), title);
    GtkWidget *form = column(NULL, 5);
    gtk_expander_set_child(GTK_EXPANDER(expand), form);
    caption(form, "sub", "%s", bound ? "Requires the archive bound to this project."
                                     : "No archive bound. Check content in a selected archive.");
    GtkWidget *line = row(form, 6);
    GtkWidget *entry = input(line, "Archive root or detached ledger", p->desk->target);
    choose(line, entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    choose(line, entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    line = row(form, 6);
    action(line, "Read archive history", "border", G_CALLBACK(read_proof), p);
    GtkWidget *verify = action(line, "Check archive copy", "border", G_CALLBACK(read_proof), p);
    g_object_set_data(G_OBJECT(verify), "verify", GINT_TO_POINTER(1));
    GtkWidget *proof = column(form, 4);
    g_object_set_data(G_OBJECT(proof), "target", entry);
    g_object_set_data(G_OBJECT(proof), "bound", GINT_TO_POINTER(bound));
    g_object_set_data(G_OBJECT(p->header), "archive-proof", proof);
    g_object_set_data(G_OBJECT(p->header), "copy-evidence", expand);
    reset_proof(NULL, p);
    g_object_set_data(G_OBJECT(proof), "owner", p);
    g_signal_connect_object(entry, "changed", G_CALLBACK(edited_target), proof, 0);
}

void cc_file_evidence(struct page *p, GtkWidget *box, const struct cc_inspection *info)
{
    char **source = lookup(p->desk, p->path);
    g_autofree char *selected = cc_display_path(info->file.path);
    caption(box, "small", "ORIGINAL AND PLACEMENT");
    cc_evidence_text(caption(box, "sub", "Indexed original    %s    /    %s",
                             source ? source[label] : p->path, selected));
    if (info->destination) {
        char **owner = lookup(p->desk, info->owner);
        g_autofree char *dest = cc_display_path(info->destination);
        g_autofree char *original = cc_display_path(info->original);
        cc_evidence_text(caption(box, "strong", "Planned output    /%s    /    %s", dest,
                                 info->approved ? "approved" : "draft"));
        cc_evidence_text(caption(box, "sub", "Chosen original    %s    /    %s",
                                 owner ? owner[label] : info->owner, original));
        if (info->supplier) {
            cc_evidence_text(caption(box, "sub", "Potential byte supplier    %s    /    %s",
                                     info->supplier, info->supply));
        }
    }
    if (!info->planned)
        caption(box, "sub", "No planned placement for this original.");
    if (info->file.kind == CC_FILE && info->file.verified)
        copy_controls(p, box, info->bound);
}
