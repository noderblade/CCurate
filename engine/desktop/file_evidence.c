#include "ccurate/inspection.h"
#include "file_evidence.h"
#include "row_window.h"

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

static void placement_rows(GtkWidget *proof, char **lines)
{
    for (char **s = lines; *s; ++s) {
        g_auto(GStrv) item = fields(*s, 9);
        if (!item || strcmp(item[0], "placement"))
            continue;
        GtkWidget *entry = column(proof, 4);
        g_autofree char *path = cc_display_path(item[2]);
        caption(entry, "strong", "Archive output    /%s    /    %s", path, item[1]);
        if (*item[6]) {
            g_autofree char *donor = cc_display_path(item[8]);
            g_autofree char *name = cc_display_path(item[7]);
            caption(entry, "sub", "Actual byte supplier    %s    /    %s    (%s)", name, donor,
                    item[6]);
        } else if (!strcmp(item[1], "recorded")) {
            caption(entry, "sub", "Reused an existing verified output.");
        } else {
            caption(entry, "sub", "No byte supplier recorded.");
        }
    }
}

/* Empty markers may have many output paths. More placements must belong to
 * the original archive and match the original totals, even after scrolling. */
struct placement_stream {
    char *summary, *target;
    GtkWidget *list;
    void (*display)(GtkWidget *, char **);
};

static void release_placements(gpointer data)
{
    struct placement_stream *stream = data;
    g_free(stream->summary);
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
    guint returned = 0;
    gboolean same = FALSE;
    for (char **line = lines; !error && line && *line; ++line) {
        same |= !strcmp(*line, stream->summary);
        returned += g_str_has_prefix(*line, "placement\t");
    }
    if (!same) {
        const char *why = error ? error : "Archive changed. Read the history again.";
        cc_rows_problem(stream->list, why);
        caption(proof, "gold", "%s", why);
        return;
    }
    GtkWidget *batch = column(NULL, 4);
    stream->display(batch, lines);
    cc_rows_update(stream->list, batch, cc_rows_requested(stream->list), returned);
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

void cc_file_placements(struct page *p, GtkWidget *proof, char **lines,
                        void (*display)(GtkWidget *, char **))
{
    g_object_set_data(G_OBJECT(proof), "placement-stream", NULL);
    for (char **line = lines; *line; ++line) {
        if (!g_str_has_prefix(*line, "ledger\t"))
            continue;
        g_auto(GStrv) ledger = fields(*line, 9);
        guint64 count = ledger ? g_ascii_strtoull(ledger[3], NULL, 10) : 0;
        if (count <= 100)
            break;
        gpointer value = g_object_get_data(G_OBJECT(proof), "target");
        struct placement_stream *stream = g_new0(struct placement_stream, 1);
        stream->target = g_strdup(p->type == statistics ? value : gtk_editable_get_text(value));
        stream->summary = g_strdup(*line);
        stream->display = display;
        stream->list = column(NULL, 4);
        display(stream->list, lines);
        g_object_set_data_full(G_OBJECT(proof), "placement-stream", stream, release_placements);
        cc_rows_aux(p, proof, stream->list, count, 0, 100, more_placements);
        return;
    }
    display(proof, lines);
}

static void checked_copy(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *proof = g_object_get_data(G_OBJECT(p->header), "archive-proof");
    if (!proof || !g_object_steal_data(G_OBJECT(proof), "running"))
        return;
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    clear_box(proof);
    g_auto(GStrv) ledger = NULL;
    for (char **s = lines; !error && s && *s; ++s) {
        if (g_str_has_prefix(*s, "ledger\t")) {
            ledger = fields(*s, 9);
            break;
        }
    }
    if (!ledger) {
        caption(proof, "gold", "%s", error ? error : "Archive evidence unavailable.");
        return;
    }
    caption(proof, "mono", "Archive    %s    /    %s", ledger[1], ledger[2]);
    if (!strcmp(ledger[3], "0")) {
        caption(proof, "gold", "No recorded copy of this content.");
        return;
    }
    if (!strcmp(ledger[8], "0")) {
        caption(proof, "gold", "Recorded history only. Archive copy unchecked.");
    } else {
        g_autoptr(GDateTime) stamp =
            g_date_time_new_from_unix_local(g_ascii_strtoll(ledger[8], NULL, 10));
        g_autofree char *when = stamp ? g_date_time_format(stamp, "%Y-%m-%d %H:%M:%S %Z") : NULL;
        caption(proof, "mint", "Verified archive copy    /    %s", when ? when : "Unknown date");
        caption(proof, "sub", "SHA-512, byte count and recorded metadata matched at this check.");
    }
    cc_file_placements(p, proof, lines, placement_rows);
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
    GtkWidget *expand =
        put(box, gtk_expander_new("Archive copy    /    History and live check"), NULL);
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
    caption(box, "sub", "Indexed original    %s    /    %s", source ? source[label] : p->path,
            selected);
    if (info->destination) {
        char **owner = lookup(p->desk, info->owner);
        g_autofree char *dest = cc_display_path(info->destination);
        g_autofree char *original = cc_display_path(info->original);
        caption(box, "strong", "Planned output    /%s    /    %s", dest,
                info->approved ? "approved" : "draft");
        caption(box, "sub", "Chosen original    %s    /    %s", owner ? owner[label] : info->owner,
                original);
        if (info->supplier)
            caption(box, "sub", "Potential byte supplier    %s    /    %s", info->supplier,
                    info->supply);
    }
    if (!info->planned)
        caption(box, "sub", "No planned placement for this original.");
    if (info->file.kind == CC_FILE && info->file.verified)
        copy_controls(p, box, info->bound);
}
