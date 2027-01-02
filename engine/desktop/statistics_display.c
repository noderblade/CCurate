#include "statistics.h"
#include "file_evidence.h"
#include "row_window.h"
#include "usage.h"

/* Each summary category links to the same worker query and predicate, with a
 * bounded page of contributing paths. Group rows use one representative. */
static const struct {
    const char *key, *title;
} metrics[] = {{"summary", "Summary"},
               {"logical", "File paths"},
               {"distinct", "Distinct content"},
               {"repeats", "Extra copies"},
               {"shared", "Shared groups"},
               {"exclusive", "One source only"},
               {"elsewhere", "Paths on other sources"},
               {"planned", "Groups in plan"},
               {"outside", "Groups outside plan"},
               {"pending", "Unverified paths"},
               {"empty", "Empty files"},
               {"folders", "Folders"},
               {"attributes", "Partial metadata"},
               {"eligible", "Non-rejected paths"},
               {"placed", "Paths covered by plan"},
               {"second", "Groups gaining a second source"},
               {"new-paths", "New relative paths"},
               {"new-names", "Additional names"}};

guint cc_statistics_index(const char *key)
{
    for (guint i = 0; i < G_N_ELEMENTS(metrics); ++i) {
        if (!strcmp(metrics[i].key, key)) {
            return i;
        }
    }
    return 0;
}

const char *cc_statistics_metric(const char *key)
{
    return metrics[cc_statistics_index(key)].title;
}

const char *cc_statistics_key(guint index)
{
    return index < G_N_ELEMENTS(metrics) ? metrics[index].key : NULL;
}

static char *timestamp(gint64 time, gboolean nanos)
{
    g_autoptr(GDateTime) dt =
        time ? g_date_time_new_from_unix_local(nanos ? time / 1000000000 : time) : NULL;
    return dt ? g_date_time_format(dt, "%Y-%m-%d %H:%M:%S %Z") : g_strdup("unknown");
}

struct stats_stream {
    GtkWidget *body;
    guint64 total;
    char *revision;
    struct cc_stat_ledger ledger;
};

static void free_stream(gpointer data)
{
    struct stats_stream *s = data;
    g_free(s->revision);
    g_free(s);
}

static void more_rows(struct page *p, GtkWidget *list, guint64 first);

static GtkWidget *row_list(GtkWidget *box, struct page *p, const char *title, guint64 total)
{
    struct stats_stream *s = g_new0(struct stats_stream, 1);
    s->total = total;
    s->ledger = cc_statistics_reply(p)->ledger;
    s->revision = g_strdup(p->desk->snapshot);
    caption(box, "strong", "%s    %" G_GUINT64_FORMAT, title, total);
    s->body = column(NULL, 4);
    g_object_set_data_full(G_OBJECT(p->summary), "statistics-stream", s, free_stream);
    cc_rows_aux(p, box, s->body, total, 0, MIN(total, CC_STATS_ROWS), more_rows);
    return s->body;
}

static void detail(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    replace(&p->desk->selected_id, p->selection_id);
    replace(&p->desk->selected, p->path);
    show_details(p->desk, TRUE);
}

static void output_folder(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    g_autofree char *parent = g_path_get_dirname(path);
    struct page *tab = cc_new_tab(d, output, NULL, main_group);
    replace(&tab->path, !strcmp(parent, ".") ? "" : parent);
    render(tab);
}

static void locations(GtkWidget *box, struct desk *d, const struct cc_statistics_page *page)
{
    g_autoptr(GHashTable) states = g_hash_table_new(g_str_hash, g_str_equal);
    for (size_t i = 0; i < page->n_sources; ++i) {
        const struct cc_observed_source *s = &page->observed[i];
        g_hash_table_insert(states, (gpointer)s->uuid, (gpointer)s->state);
    }
    const struct cc_inspection *file = &page->inspection;
    gboolean entry = file->file.kind == CC_FILE;
    size_t count = entry ? file->length : page->length;
    for (size_t i = 0; i < count; ++i) {
        const char *source_id = entry ? file->items[i].uuid : page->items[i].uuid;
        const char *raw = entry ? file->items[i].path : page->items[i].path;
        guint64 bytes = entry ? file->file.key.size : page->items[i].bytes;
        char **s = lookup(d, source_id);
        g_autofree char *path = cc_display_path(raw);
        g_autofree char *title = g_strdup_printf("%s    /    %s", s ? s[label] : "Output", path);
        g_autofree char *size = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
        GtkWidget *line = row(box, 6);
        GCallback callback = s ? G_CALLBACK(cc_statistics_entry) : G_CALLBACK(output_folder);
        GtkWidget *button = stretch(action(line, title, "link", callback, d));
        g_object_set_data_full(G_OBJECT(button), "uuid", g_strdup(source_id), g_free);
        g_object_set_data_full(G_OBJECT(button), "path", g_strdup(raw), g_free);
        const char *state = g_hash_table_lookup(states, source_id);
        caption(line, "sub", "%s    %s", state ? state : "", size);
    }
}

static void ledger_rows(GtkWidget *box, const struct cc_statistics_page *page)
{
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_recorded_copy *r = &page->copies[i];
        GtkWidget *entry = column(box, 4);
        g_autofree char *path = cc_display_path(r->path);
        g_autofree char *when = timestamp(r->completed, FALSE);
        g_autofree char *size = g_format_size_full(r->bytes, G_FORMAT_SIZE_IEC_UNITS);
        caption(entry, "strong", "%s    /    %s    /    %s", r->state, path, size);
        caption(entry, "sub", "%s    /    completed %s", r->kind == CC_DIR ? "folder" : "file",
                when);
        if (*r->supplier) {
            g_autofree char *donor = cc_display_path(r->supplier_path);
            g_autofree char *name = cc_display_path(r->supplier_label);
            caption(entry, NULL, "Actual donor    %s    /    %s    (%s)", name, donor, r->supplier);
        } else {
            caption(entry, "sub", "No donor recorded for this operation.");
        }
    }
}

static void ledger(GtkWidget *box, struct page *p, const struct cc_statistics_page *page)
{
    const struct cc_stat_ledger *r = &page->ledger;
    if (!*r->uuid) {
        caption(box, "gold", "Archive evidence unavailable.");
        return;
    }
    g_autofree char *size = g_format_size_full(r->bytes, G_FORMAT_SIZE_IEC_UNITS);
    caption(box, "strong", "%s index    /    %s", r->connected ? "connected" : "detached", r->uuid);
    caption(box, NULL, "Recorded bytes    %s    /    %" G_GUINT64_FORMAT " folders    /    %"
            G_GUINT64_FORMAT " origins", size, r->folders, r->names);
    if (r->pending)
        caption(box, "gold", "%" G_GUINT64_FORMAT " incomplete operations", r->pending);
    if (r->verified) {
        g_autofree char *when = timestamp(r->verified, FALSE);
        caption(box, "mint", "Archive bytes and metadata verified    %s", when);
    } else {
        caption(box, "sub", "Recorded history only. Physical integrity unchecked.");
    }
    if (p->usage_scope == ARCHIVE) {
        ledger_rows(row_list(box, p, "Placements", r->count), page);
    } else if (!r->count) {
        caption(box, "gold", "No recorded placement for this content.");
    } else {
        cc_file_placements(p, box, page, ledger_rows);
    }
}

static void append_statistics(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    struct stats_stream *s = g_object_get_data(G_OBJECT(p->summary), "statistics-stream");
    if (!s)
        return;
    const struct cc_statistics_page *page = cc_statistics_reply(p);
    if (error || !page || g_strcmp0(s->revision, d->snapshot) || page->total != s->total ||
        page->offset != cc_rows_requested(s->body) ||
        (p->usage_scope == ARCHIVE && !cc_same_ledger(&s->ledger, &page->ledger))) {
        cc_rows_problem(s->body, error ? error : "Scope changed. Refresh Statistics.");
        return;
    }
    GtkWidget *batch = column(NULL, 4);
    if (p->usage_scope == ARCHIVE)
        ledger_rows(batch, page);
    else
        locations(batch, d, page);
    guint count = page->inspection.file.kind == CC_FILE ? page->inspection.length : page->length;
    cc_rows_update(s->body, batch, page->offset, count);
}

static void more_rows(struct page *p, GtkWidget *list, guint64 first)
{
    struct stats_stream *s = g_object_get_data(G_OBJECT(p->summary), "statistics-stream");
    GStrv args = g_object_get_data(G_OBJECT(p->summary), "statistics-request");
    if (!s || s->body != list || !args || g_strcmp0(s->revision, p->desk->snapshot)) {
        cc_rows_problem(list, "Scope changed. Refresh Statistics.");
        return;
    }
    guint pos = p->usage_scope == ARCHIVE ? 6 : 5;
    g_free(args[pos]);
    args[pos] = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    submit(p->desk, p, append_statistics, (const char **)args);
}

static void proof(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->header), "proof");
    g_object_set_data(G_OBJECT(box), "running", NULL);
    clear_box(box);
    (void)lines;
    const struct cc_statistics_page *page = cc_statistics_reply(p);
    if (error || !page) {
        caption(box, "gold", "%s", error ? error : "Evidence unavailable.");
        return;
    }
    const struct cc_inspection *file = &page->inspection;
    if (file->live_path) {
        if (g_strcmp0(file->owner, p->selection_id) || g_strcmp0(file->live_path, p->path)) {
            caption(box, "gold", "Current path has no live verification.");
            return;
        }
        g_autofree char *when = timestamp(page->verified_at, FALSE);
        g_autofree char *path = cc_display_path(file->live_path);
        caption(box, "mint", "Live SHA-512 and size matched    %s", when);
        caption(box, "sub", "%s    /    %s", file->owner, path);
    } else {
        const char *target = g_object_get_data(G_OBJECT(box), "target");
        caption(box, "sub", "Checked archive    %s", target);
        ledger(box, p, page);
    }
}

static void check(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *mode = g_object_get_data(G_OBJECT(button), "check");
    gboolean live = !strcmp(mode, "verify");
    GtkWidget *box =
        g_object_get_data(G_OBJECT(p->header), live ? "source-proof" : "archive-proof");
    GtkWidget *prior = g_object_get_data(G_OBJECT(p->header), "proof");
    if (p->directory_request) {
        stop_directory(p);
        ++p->serial;
        g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    }
    if (prior && prior != box && g_object_get_data(G_OBJECT(prior), "running")) {
        g_object_set_data(G_OBJECT(prior), "running", NULL);
        clear_box(prior);
        caption(prior, "sub", "Previous check cancelled.");
    }
    g_object_set_data(G_OBJECT(p->header), "proof", box);
    clear_box(box);
    const char *target = live ? NULL : gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (target && !*target) {
        caption(box, "gold", "Choose an archive root or detached index.");
        return;
    }
    g_object_set_data_full(G_OBJECT(box), "target", g_strdup(target), g_free);
    g_object_set_data(G_OBJECT(box), "running", GINT_TO_POINTER(1));
    cc_statistics_stop(box, p, "Checking this path…");
    request(p->desk, p, proof, "scope", p->desk->project, "--statistics", mode, p->selection_id,
            p->path, target, NULL);
}

static void check_button(GtkWidget *box, struct page *p, const char *title, const char *mode)
{
    GtkWidget *b = action(box, title, "border", G_CALLBACK(check), p);
    g_object_set_data(G_OBJECT(b), "check", (char *)mode);
}

static void file_info(GtkWidget *box, struct page *p, const struct cc_statistics_page *page)
{
    const struct cc_inspection *info = &page->inspection;
    const struct cc_entry *file = &info->file;
    GtkWidget *line = row(box, 6);
    g_autofree char *size = g_format_size_full(file->key.size, G_FORMAT_SIZE_IEC_UNITS);
    stretch(caption(line, "strong", "%s    /    %s", size,
                    info->planned ? "Planned" : "Outside plan"));
    action(line, "File details", "link", G_CALLBACK(detail), p);
    g_autofree char *date = timestamp(file->mtime_ns, TRUE);
    caption(box, "sub", "Modified    %s    /    mode %04o    /    owner %u:%u    /    %s metadata",
            date, file->mode & 07777, file->uid, file->gid,
            file->meta_flags & CC_META_INCOMPLETE ? "partial" : "complete");
    if (page->availability) {
        g_autofree char *when = timestamp(page->observed_at, FALSE);
        caption(box, "sub", "Path %s    /    observed %s", page->availability, when);
    }
    if (file->verified) {
        char digest[129];
        cc_hex(file->key.sha512, 64, digest);
        GtkWidget *hash = caption(box, "mono", "Indexed SHA-512    %s", digest);
        gtk_label_set_selectable(GTK_LABEL(hash), TRUE);
        caption(box, "sub", "%" G_GUINT64_FORMAT " catalog paths on %" G_GUINT64_FORMAT
                " sources    /    %s", info->paths, info->sources,
                !file->key.size ? "Empty marker stays separate" : "Matching size and SHA-512");
        line = row(box, 5);
        check_button(line, p, "Verify live file", "verify");
        GtkWidget *source = stretch(column(line, 4));
        g_object_set_data(G_OBJECT(p->header), "source-proof", source);
        caption(source, "sub", "No live check in this view.");
        line = row(box, 5);
        p->entry = input(line, "Archive root or .ccr index", p->desk->target);
        choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
        line = row(box, 5);
        check_button(line, p, "Read history", "ledger");
        check_button(line, p, "Verify archive file", "audit-file");
        GtkWidget *target = column(box, 4);
        g_object_set_data(G_OBJECT(p->header), "archive-proof", target);
        caption(target, "sub", "Written and verified output unknown until checked.");
    } else {
        caption(box, "gold", "Unverified file. Refresh its source before checking content.");
    }
    locations(row_list(box, p, "Catalog locations", page->total), p->desk, page);
}

static void metric_row(GtkWidget *box, struct page *p, const struct cc_stat_metric *r,
                       gboolean partial)
{
    const char *name = !strcmp(r->key, "exclusive") && partial ? "Seen on one available source"
                                                             : cc_statistics_metric(r->key);
    if (p->usage_scope == CONTRIBUTION) {
        if (!strcmp(r->key, "shared"))
            name = "Previously known groups";
        else if (!strcmp(r->key, "exclusive") && !partial)
            name = "New distinct groups";
        else if (!strcmp(r->key, "elsewhere"))
            name = "Locations of known content";
        else if (!strcmp(r->key, "repeats"))
            name = "Local repeats";
    }
    GtkWidget *line = row(box, 8);
    GtkWidget *b = stretch(action(line, name, "link", G_CALLBACK(cc_statistics_drill), p));
    g_object_set_data(G_OBJECT(b), "metric", GUINT_TO_POINTER(cc_statistics_index(r->key)));
    gtk_widget_set_sensitive(b, r->count > 0);
    g_autofree char *size = g_format_size_full(r->bytes, G_FORMAT_SIZE_IEC_UNITS);
    GtkWidget *count = caption(line, "strong", "%" G_GUINT64_FORMAT, r->count);
    GtkWidget *bytes = caption(line, "sub", "%s", size);
    gtk_label_set_width_chars(GTK_LABEL(count), 9);
    gtk_label_set_xalign(GTK_LABEL(count), 1);
    gtk_label_set_width_chars(GTK_LABEL(bytes), 12);
    gtk_label_set_xalign(GTK_LABEL(bytes), 1);
    g_autofree char *exact = g_strdup_printf("%" G_GUINT64_FORMAT " bytes", r->bytes);
    gtk_widget_set_tooltip_text(bytes, exact);
}

void cc_statistics_display(struct desk *d, struct page *p, char **lines, const char *error)
{
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    GtkWidget *box = p->summary;
    g_object_set_data(G_OBJECT(box), "running", NULL);
    clear_box(box);
    (void)lines;
    const struct cc_statistics_page *page = cc_statistics_reply(p);
    if (error || !page) {
        caption(box, "gold", "%s", error ? error : "Statistics unavailable.");
        return;
    }
    if (p->usage_scope == ARCHIVE) {
        ledger(box, p, page);
        link_view(box, d, integrity, NULL, "Archive integrity and check history", "link");
        return;
    }
    gboolean partial = page->partial, unresolved = FALSE;
    gboolean narrowed =
        p->usage_scope == SOURCES || p->usage_scope == COMPARED || p->usage_scope == CONTRIBUTION;
    GtkWidget *sources = column(NULL, 4);
    for (size_t i = 0; i < page->n_sources; ++i) {
        const struct cc_observed_source *r = &page->observed[i];
        char **s = lookup(d, r->uuid);
        if (!narrowed || r->inside)
            unresolved |= r->unverified != 0 || r->missing;
        g_autofree char *when = timestamp(r->scanned, FALSE);
        const char *where = r->inside ? "Inside" : "Reference";
        caption(sources, r->missing ? "gold" : "sub",
                "%s    %s    /    %s    /    indexed %s", where, s ? s[label] : r->uuid,
                r->state, when);
        if (r->unverified || r->exclusions) {
            caption(sources, "gold", "%" G_GUINT64_FORMAT " unverified files    /    %"
                    G_GUINT64_FORMAT " exclusions", r->unverified, r->exclusions);
        }
    }
    g_auto(GStrv) chart = p->usage_scope == CHART_SCOPE ? cc_captured_matches(p) : NULL;
    gboolean planned_scope =
        p->usage_scope == PLAN || (chart && g_strv_length(chart) >= 7 && !strcmp(chart[6], "plan"));
    if (planned_scope) {
        caption(box, "sub", "%s plan    /    placement totals only",
                d->approved ? "Approved" : "Draft");
    } else {
        const char *scope = narrowed ? "Selected comparison scope" : "Project catalogs";
        caption(box, "sub", "%s    /    matches use size and SHA-512", scope);
        if (partial) {
            caption(box, "gold",
                    "Missing catalogs. Matches are lower bounds, exclusivity unknown.");
        } else if (unresolved) {
            caption(box, "gold", "Incomplete coverage. Verified matches can increase.");
        }
    }
    if (p->usage_mode) {
        const char *key = cc_statistics_key(p->usage_mode);
        const char *title = (partial || unresolved) && !strcmp(key, "exclusive")
                                ? "Seen on one available source"
                                : cc_statistics_metric(key);
        action(p->header, "Summary", "link", G_CALLBACK(cc_statistics_drill), p);
        locations(row_list(box, p, title, page->total), d, page);
    } else if (page->inspection.file.kind == CC_FILE) {
        file_info(box, p, page);
    } else {
        if (!planned_scope) {
            caption(box, "sub", "Content coverage only. Folder layout and live copies unchecked.");
        }
        guint64 unique_bytes = 0, unverified = 0, count = 0;
        GtkWidget *head = row(box, 8);
        stretch(caption(head, "small", "OPEN CONTRIBUTING ROWS"));
        caption(head, "small", "COUNT             SIZE");
        for (size_t i = 0; i < page->n_metrics; ++i) {
            const struct cc_stat_metric *r = &page->metrics[i];
            if (!strcmp(r->key, "distinct"))
                unique_bytes = r->bytes;
            if (!strcmp(r->key, "pending")) {
                count = r->count;
                unverified = r->bytes;
            }
            metric_row(box, p, r, partial || unresolved);
        }
        cc_capacity_scope(p, box, unique_bytes, unverified, count, !partial || planned_scope);
    }
    put(box, sources, NULL);
    if (!planned_scope) {
        caption(box, "sub", "Mounted means the source root matched when checked.");
    }
}
