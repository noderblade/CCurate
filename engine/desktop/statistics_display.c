#include "statistics.h"
#include "file_evidence.h"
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

static char *timestamp(const char *value, gboolean nanos)
{
    gint64 time = g_ascii_strtoll(value, NULL, 10);
    g_autoptr(GDateTime) dt =
        time ? g_date_time_new_from_unix_local(nanos ? time / 1000000000 : time) : NULL;
    return dt ? g_date_time_format(dt, "%Y-%m-%d %H:%M:%S %Z") : g_strdup("unknown");
}

struct stats_stream {
    GtkWidget *title, *body;
    const char *name;
    guint64 total, loaded;
    gboolean requested;
    char *revision;
};

static void free_stream(gpointer data)
{
    struct stats_stream *s = data;
    g_free(s->revision);
    g_free(s);
}

static void more_rows(GtkWidget *button, gpointer data);

static void progress(struct page *p, struct stats_stream *s)
{
    s->loaded = MIN(s->total, s->loaded + 100);
    g_autofree char *text = g_strdup_printf("%s    %u–%" G_GUINT64_FORMAT " of %" G_GUINT64_FORMAT,
                                            s->name, !!s->loaded, s->loaded, s->total);
    gtk_label_set_text(GTK_LABEL(s->title), text);
    gtk_widget_set_tooltip_text(s->title, text);
    if (s->loaded < s->total)
        cc_scroll_more(gtk_widget_get_parent(s->body), G_CALLBACK(more_rows), p);
}

static GtkWidget *row_list(GtkWidget *box, struct page *p, const char *title, guint64 total)
{
    struct stats_stream *s = g_new0(struct stats_stream, 1);
    s->name = title;
    s->total = total;
    s->revision = g_strdup(p->desk->snapshot);
    s->title = caption(box, "strong", "%s", title);
    s->body = column(column(box, 4), 4);
    g_object_set_data_full(G_OBJECT(p->summary), "statistics-stream", s, free_stream);
    progress(p, s);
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

static void location(GtkWidget *box, struct desk *d, char **r, GHashTable *states)
{
    char **s = lookup(d, r[1]);
    g_autofree char *path = cc_display_path(r[2]);
    g_autofree char *title = g_strdup_printf("%s    /    %s", s ? s[label] : "Output", path);
    g_autofree char *size = size_text(r[3]);
    GtkWidget *line = row(box, 6);
    GtkWidget *b = stretch(action(
        line, title, "link", s ? G_CALLBACK(cc_statistics_entry) : G_CALLBACK(output_folder), d));
    g_object_set_data_full(G_OBJECT(b), "uuid", g_strdup(r[1]), g_free);
    g_object_set_data_full(G_OBJECT(b), "path", g_strdup(r[2]), g_free);
    const char *state = g_hash_table_lookup(states, r[1]);
    caption(line, "sub", "%s    %s", state ? state : "", size);
}

static void ledger_rows(GtkWidget *box, char **lines)
{
    for (char **line = lines; *line; ++line) {
        if (!g_str_has_prefix(*line, "placement\t")) {
            continue;
        }
        g_auto(GStrv) r = fields(*line, 9);
        if (!r) {
            continue;
        }
        g_autofree char *path = cc_display_path(r[2]);
        g_autofree char *when = timestamp(r[3], FALSE);
        g_autofree char *size = size_text(r[5]);
        caption(box, "strong", "%s    /    %s    /    %s", r[1], path, size);
        caption(box, "sub", "%s    /    completed %s", r[4], when);
        if (*r[6]) {
            g_autofree char *donor = cc_display_path(r[8]);
            caption(box, NULL, "Actual donor    %s    /    %s    (%s)", r[7], donor, r[6]);
        } else {
            caption(box, "sub", "No donor recorded for this operation.");
        }
    }
}

static void ledger(GtkWidget *box, struct page *p, char **lines)
{
    for (char **line = lines; *line; ++line) {
        if (!g_str_has_prefix(*line, "ledger\t")) {
            continue;
        }
        g_auto(GStrv) r = fields(*line, 9);
        if (!r) {
            return;
        }
        g_autofree char *size = size_text(r[4]);
        caption(box, "strong", "%s index    /    %s", r[2], r[1]);
        caption(box, NULL, "Recorded bytes    %s    /    %s folders    /    %s origins", size, r[7],
                r[6]);
        if (strcmp(r[5], "0")) {
            caption(box, "gold", "%s incomplete operations", r[5]);
        }
        if (strcmp(r[8], "0")) {
            g_autofree char *when = timestamp(r[8], FALSE);
            caption(box, "mint", "Archive bytes and metadata verified    %s", when);
        } else {
            caption(box, "sub", "Recorded history only. Physical integrity unchecked.");
        }
        guint64 count = g_ascii_strtoull(r[3], NULL, 10);
        if (p->usage_scope == ARCHIVE) {
            box = row_list(box, p, "Placements", count);
        } else if (!count) {
            caption(box, "gold", "No recorded placement for this content.");
        }
    }
    if (p->usage_scope == ARCHIVE)
        ledger_rows(box, lines);
    else
        cc_file_placements(p, box, lines, ledger_rows);
}

static void append_statistics(struct desk *d, struct page *p, char **lines, const char *error)
{
    struct stats_stream *s = g_object_get_data(G_OBJECT(p->summary), "statistics-stream");
    if (!s)
        return;
    s->requested = FALSE;
    if (error || g_strcmp0(s->revision, d->snapshot)) {
        caption(s->body, "gold", "%s", error ? error : "Scope changed. Refresh Statistics.");
        return;
    }
    g_autoptr(GHashTable) states = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    guint64 total = 0;
    for (char **line = lines; *line; ++line) {
        g_auto(GStrv) r = fields(*line, 4);
        if (!r)
            continue;
        if (!strcmp(r[0], "observed"))
            g_hash_table_insert(states, g_strdup(r[1]), g_strdup(r[3]));
        /* A file summary has one selected path but its location count is
         * stored in the row, independently of the trailing summary totals. */
        else if ((!strcmp(r[0], "complete") && p->usage_mode) || !strcmp(r[0], "ledger"))
            total = g_ascii_strtoull(r[3], NULL, 10);
        else if (!strcmp(r[0], "row") && !p->usage_mode && g_strv_length(r) >= 6)
            total = g_ascii_strtoull(r[5], NULL, 10);
    }
    if (total != s->total) {
        caption(s->body, "gold", "Totals changed. Refresh Statistics.");
        return;
    }
    if (p->usage_scope == ARCHIVE) {
        ledger_rows(s->body, lines);
    } else {
        const char *prefix = p->usage_mode ? "item\t" : "match\t";
        for (char **line = lines; *line; ++line) {
            if (g_str_has_prefix(*line, prefix)) {
                g_auto(GStrv) m = fields(*line, 4);
                if (m)
                    location(s->body, d, m, states);
            }
        }
    }
    progress(p, s);
}

static void more_rows(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct stats_stream *s = g_object_get_data(G_OBJECT(p->summary), "statistics-stream");
    GStrv args = g_object_get_data(G_OBJECT(p->summary), "statistics-request");
    if (!s || !args)
        return;
    if (g_strcmp0(s->revision, p->desk->snapshot)) {
        caption(s->body, "gold", "Scope changed. Refresh Statistics.");
        return;
    }
    s->requested = TRUE;
    if (p->directory_request)
        return;
    guint pos = p->usage_scope == ARCHIVE ? 6 : 5;
    g_free(args[pos]);
    args[pos] = g_strdup_printf("%" G_GUINT64_FORMAT, s->loaded);
    submit(p->desk, p, append_statistics, (const char **)args);
}

/* Live checks share the reader with location enumeration. Resume a
 * pending range after a check, still only when it is close to the viewport. */
static void resume_locations(struct page *p)
{
    struct stats_stream *s = g_object_get_data(G_OBJECT(p->summary), "statistics-stream");
    if (s && s->requested) {
        s->requested = FALSE;
        cc_scroll_more(gtk_widget_get_parent(s->body), G_CALLBACK(more_rows), p);
    }
}

static void proof(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    resume_locations(p);
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->header), "proof");
    g_object_set_data(G_OBJECT(box), "running", NULL);
    clear_box(box);
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    if (lines[0] && g_str_has_prefix(lines[0], "verified\t")) {
        g_auto(GStrv) r = fields(lines[0], 6);
        if (!r || g_strcmp0(r[1], p->selection_id) || g_strcmp0(r[2], p->path)) {
            caption(box, "gold", "Current path has no live verification.");
            return;
        }
        g_autofree char *when = timestamp(r[3], FALSE);
        g_autofree char *path = cc_display_path(r[2]);
        caption(box, "mint", "Live SHA-512 and size matched    %s", when);
        caption(box, "sub", "%s    /    %s", r[1], path);
    } else {
        const char *target = g_object_get_data(G_OBJECT(box), "target");
        caption(box, "sub", "Checked archive    %s", target);
        ledger(box, p, lines);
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
        resume_locations(p);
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

static void file_info(GtkWidget *box, struct page *p, char **r, char **lines, GHashTable *states)
{
    gboolean verified = !strcmp(r[4], "1");
    GtkWidget *line = row(box, 6);
    g_autofree char *size = size_text(r[3]);
    stretch(caption(line, "strong", "%s    /    %s", size,
                    !strcmp(r[7], "1") ? "Planned" : "Outside plan"));
    action(line, "File details", "link", G_CALLBACK(detail), p);
    g_autofree char *date = timestamp(r[8], TRUE);
    caption(box, "sub", "Modified    %s    /    mode %s    /    owner %s:%s    /    %s metadata",
            date, r[12], r[13], r[14], r[10]);
    for (char **observation = lines; *observation; ++observation) {
        if (g_str_has_prefix(*observation, "availability\t")) {
            g_auto(GStrv) result = fields(*observation, 3);
            if (result) {
                g_autofree char *when = timestamp(result[2], FALSE);
                caption(box, "sub", "Path %s    /    observed %s", result[1], when);
            }
        }
    }
    if (verified) {
        GtkWidget *hash = caption(box, "mono", "Indexed SHA-512    %s", r[9]);
        gtk_label_set_selectable(GTK_LABEL(hash), TRUE);
        caption(box, "sub", "%s catalog paths on %s sources    /    %s", r[5], r[6],
                !strcmp(r[3], "0") ? "Empty marker stays separate" : "Matching size and SHA-512");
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
    box = row_list(box, p, "Catalog locations", verified ? g_ascii_strtoull(r[5], NULL, 10) : 1);
    for (char **match_line = lines; *match_line; ++match_line) {
        if (g_str_has_prefix(*match_line, "match\t")) {
            g_auto(GStrv) m = fields(*match_line, 4);
            if (m) {
                location(box, p->desk, m, states);
            }
        }
    }
}

static void metric_row(GtkWidget *box, struct page *p, char **r, gboolean partial)
{
    const char *name = !strcmp(r[1], "exclusive") && partial ? "Seen on one available source"
                                                             : cc_statistics_metric(r[1]);
    if (p->usage_scope == CONTRIBUTION) {
        if (!strcmp(r[1], "shared"))
            name = "Previously known groups";
        else if (!strcmp(r[1], "exclusive") && !partial)
            name = "New distinct groups";
        else if (!strcmp(r[1], "elsewhere"))
            name = "Locations of known content";
        else if (!strcmp(r[1], "repeats"))
            name = "Local repeats";
    }
    GtkWidget *line = row(box, 8);
    GtkWidget *b = stretch(action(line, name, "link", G_CALLBACK(cc_statistics_drill), p));
    g_object_set_data(G_OBJECT(b), "metric", GUINT_TO_POINTER(cc_statistics_index(r[1])));
    gtk_widget_set_sensitive(b, strcmp(r[2], "0") != 0);
    g_autofree char *size = size_text(r[3]);
    GtkWidget *count = caption(line, "strong", "%s", r[2]);
    GtkWidget *bytes = caption(line, "sub", "%s", size);
    gtk_label_set_width_chars(GTK_LABEL(count), 9);
    gtk_label_set_xalign(GTK_LABEL(count), 1);
    gtk_label_set_width_chars(GTK_LABEL(bytes), 12);
    gtk_label_set_xalign(GTK_LABEL(bytes), 1);
    g_autofree char *exact = g_strdup_printf("%s bytes", r[3]);
    gtk_widget_set_tooltip_text(bytes, exact);
}

void cc_statistics_display(struct desk *d, struct page *p, char **lines, const char *error)
{
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    GtkWidget *box = p->summary;
    g_object_set_data(G_OBJECT(box), "running", NULL);
    clear_box(box);
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    if (p->usage_scope == ARCHIVE) {
        ledger(box, p, lines);
        link_view(box, d, integrity, NULL, "Archive integrity and check history", "link");
        return;
    }
    g_autoptr(GHashTable) states = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    g_auto(GStrv) entry = NULL;
    guint64 total = 0;
    gboolean partial = FALSE, unresolved = FALSE;
    gboolean narrowed =
        p->usage_scope == SOURCES || p->usage_scope == COMPARED || p->usage_scope == CONTRIBUTION;
    GtkWidget *sources = column(NULL, 4);
    for (char **line = lines; *line; ++line) {
        if (g_str_has_prefix(*line, "complete\t")) {
            g_auto(GStrv) r = fields(*line, 4);
            if (r) {
                total = g_ascii_strtoull(r[3], NULL, 10);
                partial = !strcmp(r[1], "partial");
            }
        } else if (g_str_has_prefix(*line, "row\t")) {
            entry = fields(*line, 15);
        } else if (g_str_has_prefix(*line, "observed\t")) {
            g_auto(GStrv) r = fields(*line, 7);
            if (!r) {
                continue;
            }
            char **s = lookup(d, r[1]);
            if (!narrowed || !strcmp(r[2], "1"))
                unresolved |= strcmp(r[5], "0") != 0 || !strcmp(r[3], "missing");
            g_autofree char *when = timestamp(r[4], FALSE);
            g_hash_table_insert(states, g_strdup(r[1]), g_strdup(r[3]));
            const char *where = !strcmp(r[2], "1") ? "Inside" : "Reference";
            caption(sources, !strcmp(r[3], "missing") ? "gold" : "sub",
                    "%s    %s    /    %s    /    indexed %s", where, s ? s[label] : r[1], r[3],
                    when);
            if (strcmp(r[5], "0") || strcmp(r[6], "0")) {
                caption(sources, "gold", "%s unverified files    /    %s exclusions", r[5], r[6]);
            }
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
    gboolean file = entry && !strcmp(entry[1], "file");
    if (p->usage_mode) {
        const char *key = cc_statistics_key(p->usage_mode);
        const char *title = (partial || unresolved) && !strcmp(key, "exclusive")
                                ? "Seen on one available source"
                                : cc_statistics_metric(key);
        action(p->header, "Summary", "link", G_CALLBACK(cc_statistics_drill), p);
        GtkWidget *rows = row_list(box, p, title, total);
        for (char **line = lines; *line; ++line) {
            if (g_str_has_prefix(*line, "item\t")) {
                g_auto(GStrv) m = fields(*line, 4);
                if (m) {
                    location(rows, d, m, states);
                }
            }
        }
    } else if (file) {
        file_info(box, p, entry, lines, states);
    } else {
        if (!planned_scope) {
            caption(box, "sub", "Content coverage only. Folder layout and live copies unchecked.");
        }
        guint64 unique_bytes = 0, unverified = 0, count = 0;
        GtkWidget *head = row(box, 8);
        stretch(caption(head, "small", "OPEN CONTRIBUTING ROWS"));
        caption(head, "small", "COUNT             SIZE");
        for (char **line = lines; *line; ++line) {
            if (g_str_has_prefix(*line, "metric\t")) {
                g_auto(GStrv) r = fields(*line, 4);
                if (r) {
                    if (!strcmp(r[1], "distinct"))
                        unique_bytes = g_ascii_strtoull(r[3], NULL, 10);
                    if (!strcmp(r[1], "pending")) {
                        count = g_ascii_strtoull(r[2], NULL, 10);
                        unverified = g_ascii_strtoull(r[3], NULL, 10);
                    }
                    metric_row(box, p, r, partial || unresolved);
                }
            }
        }
        cc_capacity_scope(p, box, unique_bytes, unverified, count, !partial || planned_scope);
    }
    put(box, sources, NULL);
    if (!planned_scope) {
        caption(box, "sub", "Mounted means the source root matched when checked.");
    }
}
