#include "row_window.h"
#include "coverage.h"
#include "folder_picker.h"
#include "ccurate/coverage.h"

struct controls {
    GtkWidget *scope, *folder, *check, *target, *browse, *results, *heading;
    void (*open)(GtkWidget *, gpointer);
    char **ids;
};

static const char *const titles[CC_COV_COUNT] = {
    "Planned", "Deliberately omitted", "Reviewed and undecided", "Awaiting review",
    "Unresolved reads", "Exclusion rules", "Sources requiring a scan", "Outside the plan",
    "Verified in archive", "Planned but unverified", "Missing or unverified in archive",
    "Original file name gaps", "Empty file and folder gaps", "Incomplete or different metadata"};

static void release(gpointer data)
{
    struct controls *c = data;
    g_strfreev(c->ids);
    g_free(c);
}

static struct controls *controls(struct page *p)
{
    return g_object_get_data(G_OBJECT(p->header), "coverage-controls");
}

static void reset(struct page *p)
{
    struct controls *c = controls(p);
    if (!c)
        return;
    if (p->directory_request) {
        ++p->serial;
        stop_directory(p);
    }
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    g_object_set_data(G_OBJECT(p->box), "coverage-evidence", NULL);
    clear_box(c->results);
    gtk_widget_set_sensitive(c->folder, gtk_drop_down_get_selected(GTK_DROP_DOWN(c->scope)) > 0);
    gboolean active = gtk_check_button_get_active(GTK_CHECK_BUTTON(c->check));
    gtk_widget_set_sensitive(c->target, active);
    gtk_widget_set_sensitive(c->browse, active);
}

static void cancel(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    reset(p);
    caption(controls(p)->results, "sub", "Coverage cancelled. Calculate again to check this scope.");
}

static void calculate(GtkWidget *button, gpointer data);

static void set_request(GtkWidget *button, enum cc_coverage_bucket category)
{
    g_object_set_data(G_OBJECT(button), "category", GINT_TO_POINTER(category + 1));
}

static void coverage_range(struct page *p, GtkWidget *list, guint64 first);

static void page_items(struct page *p, const struct cc_coverage_page *page)
{
    struct controls *c = controls(p);
    guint64 count = page->totals[page->filter].count;
    if (!cc_rows_fetched(p))
        c->heading = caption(c->results, "strong", "%s", "");
    GtkWidget *batch = column(NULL, 8);
    g_object_set_data(G_OBJECT(batch), "category", GINT_TO_POINTER(page->filter + 1));
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_coverage_item *item = &page->rows[i];
        char **s = lookup(p->desk, item->uuid);
        GtkWidget *line = row(batch, 8);
        caption(line, "sub", "%s", s ? s[label] : item->uuid);
        g_autofree char *display = cc_display_path(item->path);
        if (page->filter == CC_COV_EXCLUDED || !*item->path) {
            stretch(caption(line, "mono", "%s", *display ? display : "Scope incomplete"));
        } else {
            GtkWidget *view = stretch(action(line, display, "link", G_CALLBACK(c->open), p));
            g_object_set_data_full(G_OBJECT(view), "uuid", g_strdup(item->uuid), g_free);
            g_object_set_data_full(G_OBJECT(view), "path", g_strdup(item->path), g_free);
            g_autofree char *size = g_format_size_full(item->bytes, G_FORMAT_SIZE_IEC_UNITS);
            caption(line, "mono", "%s", size);
        }
    }
    cc_file_scroll(p->scroller);
    GtkWidget *list = cc_rows_fetched(p);
    cc_rows_present(p, c->results, batch, count, coverage_range);
    guint64 first, end;
    cc_rows_span(list ? list : batch, &first, &end);
    g_autofree char *title = g_strdup_printf(
        "%s   ·   %" G_GUINT64_FORMAT "–%" G_GUINT64_FORMAT " of %" G_GUINT64_FORMAT,
        titles[page->filter], first + !!end, end, count);
    gtk_label_set_text(GTK_LABEL(c->heading), title);
    gtk_widget_set_tooltip_text(c->heading, title);
}

static void results(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    if (!p || !controls(p))
        return;
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    GtkWidget *box = controls(p)->results;
    const struct cc_coverage_page *page = g_object_get_data(G_OBJECT(p->box), "coverage-page");
    if (error || !page) {
        g_object_set_data(G_OBJECT(p->box), "coverage-evidence", NULL);
        caption(box, "gold", "%s", error ? error : "Coverage unavailable");
        return;
    }
    if (cc_rows_fetched(p)) {
        page_items(p, page);
        return;
    }
    clear_box(box);
    if (page->stale)
        caption(box, "gold", "Project references need review. Some catalogs changed or are missing.");
    if (page->archive)
        caption(box, "sub", "Archive %s    /    Results at calculation time. Recalculate to recheck.",
                page->archive_id);
    else
        caption(box, "sub", "Plan only. No archive checked. Metadata gaps describe catalog evidence.");
    static const char *const status[] = {"Unknown", "Not checked", "No selection", "Incomplete", "Met"};
    caption(box, "strong", "All distinct bytes · %s    /    Planned subset · %s",
            status[page->all], status[page->subset]);
    caption(box, "strong", "Decision for each group · %s", status[page->decisions]);
    caption(box, "small", "DISTINCT CONTENT    /    One representative file per group");
    static const enum cc_coverage_bucket order[] = {
        CC_COV_PLANNED, CC_COV_OUTSIDE, CC_COV_OMITTED, CC_COV_REVIEWED, CC_COV_UNREVIEWED,
        CC_COV_VERIFIED, CC_COV_PENDING, CC_COV_MISSING, CC_COV_NAMES, CC_COV_MARKERS,
        CC_COV_METADATA, CC_COV_UNRESOLVED, CC_COV_EXCLUDED, CC_COV_UNAVAILABLE};
    for (size_t i = 0; i < G_N_ELEMENTS(order); ++i) {
        enum cc_coverage_bucket b = order[i];
        if (!page->archive && b >= CC_COV_VERIFIED && b <= CC_COV_MISSING)
            continue;
        if (b == CC_COV_VERIFIED)
            caption(box, "small", "ARCHIVE    /    Distinct content, independent of plan decisions");
        if (b == CC_COV_NAMES)
            caption(box, "small", "PATHS AND SCOPE    /    %s",
                    page->archive ? "Compared with archive" : "Compared with plan");
        const struct cc_coverage_total *t = &page->totals[b];
        GtkWidget *line = row(box, 10);
        if (t->count)
            set_request(action(line, titles[b], "link", G_CALLBACK(calculate), p), b);
        else
            caption(line, "sub", "%s", titles[b]);
        stretch(gtk_widget_get_first_child(line));
        caption(line, "mono", "%" G_GUINT64_FORMAT, (guint64)t->count);
        gboolean unknown = b == CC_COV_EXCLUDED || b == CC_COV_UNAVAILABLE;
        g_autofree char *size = g_format_size_full(t->bytes, G_FORMAT_SIZE_IEC_UNITS);
        GtkWidget *value = caption(line, unknown && t->count ? "gold" : "mono", "%s",
                                   unknown && t->count ? "Unknown" : size);
        gtk_label_set_width_chars(GTK_LABEL(value), 13);
        gtk_label_set_xalign(GTK_LABEL(value), 1);
    }
    if (page->filter != CC_COV_COUNT)
        page_items(p, page);
}

static void calculate_query(struct page *p, int category, GtkWidget *list, guint64 first)
{
    struct controls *c = controls(p);
    guint source = gtk_drop_down_get_selected(GTK_DROP_DOWN(c->scope));
    const char *folder = gtk_editable_get_text(GTK_EDITABLE(c->folder));
    gboolean live = gtk_check_button_get_active(GTK_CHECK_BUTTON(c->check));
    const char *target = gtk_editable_get_text(GTK_EDITABLE(c->target));
    const char *args[13] = {p->desk->cli, "coverage", p->desk->project};
    int n = 3;
    if (source && source != GTK_INVALID_LIST_POSITION) {
        args[n++] = "--source";
        args[n++] = c->ids[source];
        if (*folder) {
            args[n++] = "--folder";
            args[n++] = folder;
        }
    }
    if (live) {
        if (!g_path_is_absolute(target)) {
            clear_box(c->results);
            caption(c->results, "gold", "Choose an absolute archive root or switch off verification.");
            gtk_widget_grab_focus(c->target);
            return;
        }
        args[n++] = "--archive";
        args[n++] = target;
    }
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    if (category) {
        args[n++] = "--list";
        args[n++] = cc_coverage_name(category - 1);
        args[n++] = offset;
    } else {
        g_object_set_data(G_OBJECT(p->box), "coverage-evidence", NULL);
    }
    if (!list) {
        clear_box(c->results);
        GtkWidget *bar = row(c->results, 8);
        GtkWidget *progress = stretch(caption(bar, "sub", "Calculating coverage…"));
        g_object_set_data(G_OBJECT(p->header), "directory-progress", progress);
        action(bar, "Cancel", "border", G_CALLBACK(cancel), p);
    }
    args[n] = NULL;
    submit(p->desk, p, results, args);
}

static void coverage_range(struct page *p, GtkWidget *list, guint64 first)
{
    int category = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(list), "category"));
    calculate_query(p, category, list, first);
}

static void calculate(GtkWidget *button, gpointer data)
{
    int category = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "category"));
    calculate_query(data, category, NULL, 0);
}

static void select_scope(GObject *selection, GParamSpec *property, gpointer data)
{
    (void)selection;
    (void)property;
    reset(data);
}

void cc_coverage_controls(struct page *p, void (*open)(GtkWidget *, gpointer))
{
    struct controls *c = g_new0(struct controls, 1);
    c->open = open;
    g_object_set_data_full(G_OBJECT(p->header), "coverage-controls", c, release);
    GtkWidget *box = p->content;
    caption(box, "small", "COVERAGE");
    GtkWidget *scope = row(box, 8);
    guint count = p->desk->sources->len;
    c->ids = g_new0(char *, count + 2);
    c->ids[0] = g_strdup("");
    g_auto(GStrv) names = g_new0(char *, count + 2);
    names[0] = g_strdup("Whole project");
    for (guint i = 0; i < count; ++i) {
        char **s = g_ptr_array_index(p->desk->sources, i);
        c->ids[i + 1] = g_strdup(s[uuid]);
        names[i + 1] = g_strdup_printf("%s    /    %.8s", s[label], s[uuid]);
    }
    c->scope = put(scope, gtk_drop_down_new_from_strings((const char *const *)names), NULL);
    gtk_drop_down_set_enable_search(GTK_DROP_DOWN(c->scope), TRUE);
    c->folder = input(scope, "Relative folder (blank for whole source)", NULL);
    GtkWidget *archive_row = row(box, 8);
    c->check = put(archive_row, gtk_check_button_new_with_label("Verify archive"), NULL);
    c->target = input(archive_row, "Archive root", p->desk->target);
    c->browse = action(archive_row, "Browse", "border", NULL, NULL);
    g_signal_connect_swapped(c->browse, "clicked", G_CALLBACK(cc_browse_folder), c->target);
    caption(box, "sub", "Verification reads matching archive files. Opening a result reuses this check.");
    action(box, "Calculate coverage", "primary", G_CALLBACK(calculate), p);
    c->results = column(box, 6);
    reset(p);
    g_signal_connect(c->scope, "notify::selected", G_CALLBACK(select_scope), p);
    g_signal_connect_swapped(c->folder, "changed", G_CALLBACK(reset), p);
    g_signal_connect_swapped(c->check, "toggled", G_CALLBACK(reset), p);
    g_signal_connect_swapped(c->target, "changed", G_CALLBACK(reset), p);
}
