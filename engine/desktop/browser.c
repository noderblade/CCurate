#include "ccurate/inspection.h"
#include "ccurate/review_reply.h"
#include <inttypes.h>
#include "ccurate/root.h"
#include "ccurate/base.h"
#include "context.h"
#include "file_evidence.h"
#include "file_legend.h"
#include "icons.h"
#include "marks.h"
#include "preview.h"
#include "row_window.h"
#include "typography.h"
#include "ui.h"
#include <math.h>

static GtkWidget *icon_action(GtkWidget *box, const char *icon, const char *style, GCallback fn,
                              struct page *p)
{
    GtkWidget *button = action(box, "", style, fn, p);
    gtk_button_set_child(GTK_BUTTON(button), cc_icon(icon));
    return button;
}

static GtkWidget *file_action(GtkWidget *box, const char *title, const char *shortcut,
                              const char *style, GCallback fn, struct page *p)
{
    GtkWidget *button = action(box, title, style, fn, p);
    return cc_shortcut_hint(p->desk, button, title, shortcut, CC_HINT_SUFFIX);
}

static void plan_action(struct page *p, const char *title)
{
    cc_shortcut_hint(p->desk, p->apply, title, "F5", CC_HINT_PREFIX);
}

static GtkLabel *button_text(GtkWidget *button)
{
    GtkWidget *child = gtk_button_get_child(GTK_BUTTON(button));
    return GTK_LABEL(GTK_IS_BOX(child) ? gtk_widget_get_last_child(child) : child);
}

static char *display_path(const char *path)
{
    return cc_display_path(path);
}

static const char *folder_filter(const struct page *p)
{
    return p->folder_filter ? p->folder_filter : "";
}

static GtkWidget *filter_entry(struct page *p)
{
    for (GtkWidget *w = gtk_widget_get_first_child(p->header); w;
         w = gtk_widget_get_next_sibling(w))
        if (GTK_IS_ENTRY(w))
            return w;
    return NULL;
}

void focus_folder_filter(struct page *p)
{
    GtkWidget *entry = filter_entry(p);
    if (entry && p->type == files) {
        gtk_widget_grab_focus(entry);
        gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    }
}

char *search_publication(struct desk *d)
{
    g_autoptr(GChecksum) sum = g_checksum_new(G_CHECKSUM_SHA256);
    for (guint i = 0; i < d->sources->len; ++i) {
        char **s = g_ptr_array_index(d->sources, i);
        if (g_strv_length(s) <= publication_token || !*s[publication_token]) {
            return g_strdup("");
        }
        g_checksum_update(sum, (const guchar *)s[uuid], strlen(s[uuid]) + 1);
        g_checksum_update(sum, (const guchar *)s[publication_token],
                          strlen(s[publication_token]) + 1);
    }
    return g_strdup(g_checksum_get_string(sum));
}

static char *mark_key(const struct page *p, const char *id, const char *path)
{
    return p->type == search ? g_strconcat(id, ":", path, NULL) : g_strdup(path);
}

/* Only UUIDs have a fixed width. The rest can include any POSIX filename byte. */
static const char *mark_parts(struct page *p, const char *key, char **id)
{
    if (p->type == files) {
        *id = g_strdup(p->id);
        return key;
    }
    if (strlen(key) < 38 || key[36] != ':') {
        return NULL;
    }
    *id = g_strndup(key, 36);
    return lookup(p->desk, *id) ? key + 37 : NULL;
}

static guint visible_count(const struct page *p, gboolean whole, const char **first)
{
    guint visible = 0;
    for (GtkWidget *line = p->table ? gtk_widget_get_first_child(p->table) : NULL; line;
         line = gtk_widget_get_next_sibling(line)) {
        GtkCheckButton *check = g_object_get_data(G_OBJECT(line), "mark-check");
        const char *key = check ? g_object_get_data(G_OBJECT(check), "path") : NULL;
        if (key && (whole ? gtk_check_button_get_active(check)
                          : g_hash_table_contains(p->marks, key)) &&
            cc_row_visible(line)) {
            if (first && !visible)
                *first = key;
            ++visible;
        }
    }
    return visible;
}

guint cc_hidden_marks(const struct page *p)
{
    guint total = g_hash_table_size(p->marks);
    guint visible = total ? visible_count(p, FALSE, NULL) : 0;
    return total - MIN(total, visible);
}

static char *mark_count(const struct page *p, guint hidden)
{
    guint n = g_hash_table_size(p->marks);
    guint64 *matches = g_object_get_data(G_OBJECT(p->box), "result-count");
    if (p->table && matches)
        return g_strdup_printf("%u marked · %u hidden%s · %" G_GUINT64_FORMAT " matches", n, hidden,
                               hidden && cc_include_hidden(p) ? " included" : "", *matches);
    return g_strdup_printf("%u marked", n);
}

static char *project_path(const char *folder, const char *path)
{
    g_autofree char *name = g_path_get_basename(path);
    return g_strconcat(folder, *folder ? "/" : "", name, NULL);
}

static void clear_marks(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    g_hash_table_remove_all(p->marks);
    cc_marks_reset(p);
    g_object_set_data(G_OBJECT(p->box), "eligible-tree", NULL);
    g_clear_pointer(&p->batch_dest, g_free);
    render(p);
}

/* Updating counts after a scroll must not cancel an in-flight review,
 * or silently replace its estimate with the initial instruction. */
static void mark_summary(struct page *p)
{
    guint n = g_hash_table_size(p->marks);
    gboolean whole = cc_whole_marks(p) != NULL;
    const char *first = NULL;
    guint visible = n || whole ? visible_count(p, whole, &first) : 0;
    if (p->table) {
        g_object_set_data_full(G_OBJECT(p->table), "first-mark", g_strdup(first), g_free);
        g_object_set_data(G_OBJECT(p->table), "visible-marks", GUINT_TO_POINTER(visible));
    }
    gboolean hidden = !whole && p->table && n > visible;
    GtkWidget *include = g_object_get_data(G_OBJECT(p->review), "include-hidden");
    GtkWidget *keep = g_object_get_data(G_OBJECT(p->review), "keep-visible");
    gtk_widget_set_visible(include, hidden && !cc_include_hidden(p));
    gtk_widget_set_visible(keep, hidden);
    gtk_widget_set_visible(p->review, n != 0 || whole);
    if (whole) {
        guint64 total = cc_whole_count(p);
        g_autofree char *msg =
            g_strdup_printf("%" G_GUINT64_FORMAT " marked · %u excluded · %" G_GUINT64_FORMAT
                            " hidden included",
                            total, cc_whole_excluded(p), total - MIN(visible, total));
        gtk_label_set_text(GTK_LABEL(p->summary), msg);
        gtk_widget_set_tooltip_text(p->summary, msg);
        plan_action(p, "Review marked matches");
        gtk_widget_set_sensitive(p->entry, FALSE);
        gtk_widget_set_visible(g_object_get_data(G_OBJECT(p->review), "marked-paths"), FALSE);
        return;
    }
    if (p->impact_pending)
        return;
    plan_action(p, p->impact_valid ? (hidden ? "Confirm all marked" : "Confirm additions")
                                   : (n ? "Review marked" : "Add to plan"));
    if (n) {
        g_autofree char *count = mark_count(p, n - MIN(n, visible));
        const char *impact = g_object_get_data(G_OBJECT(p->summary), "impact-note");
        g_autofree char *msg =
            g_strconcat(count, impact ? impact : "    /    Enter an output folder below", NULL);
        gtk_label_set_text(GTK_LABEL(p->summary), msg);
        gtk_widget_set_tooltip_text(p->summary, msg);
    }
}

static void mark_state(struct page *p)
{
    if (p->impact_pending) {
        p->serial++;
        stop_directory(p);
    }
    g_object_set_data(G_OBJECT(p->box), "eligible-tree", NULL);
    if (g_object_get_data(G_OBJECT(p->review), "all-files")) {
        gboolean temporary = FALSE;
        for (GtkWidget *w = gtk_widget_get_first_child(p->review); w;) {
            GtkWidget *next = gtk_widget_get_next_sibling(w);
            if (w == g_object_get_data(G_OBJECT(p->review), "confirm-results")) {
                temporary = TRUE;
            }
            if (temporary) {
                gtk_box_remove(GTK_BOX(p->review), w);
            } else {
                gtk_widget_set_visible(w, TRUE);
            }
            w = next;
        }
        g_object_set_data(G_OBJECT(p->review), "confirm-results", NULL);
        g_object_set_data(G_OBJECT(p->review), "all-files", NULL);
    }
    g_object_set_data(G_OBJECT(p->review), "impact-details", NULL);
    p->impact_pending = p->impact_valid = FALSE;
    g_object_set_data(G_OBJECT(p->summary), "impact-note", NULL);
    mark_summary(p);
}

static void recover_hidden(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (!p->table || !cc_hidden_marks(p))
        return;
    if (button == g_object_get_data(G_OBJECT(p->review), "keep-visible")) {
        g_object_set_data(G_OBJECT(p->review), "hidden-ok", NULL);
        GHashTable *visible = cc_visible_marks(p);
        g_hash_table_unref(p->marks);
        p->marks = visible;
        /* Preserve the viewport. A reload would scroll away from exactly
         * the rows requested and discard any unapplied filter edits. */
        for (GtkWidget *line = gtk_widget_get_first_child(p->table); line;
             line = gtk_widget_get_next_sibling(line)) {
            GtkCheckButton *check = g_object_get_data(G_OBJECT(line), "mark-check");
            if (check && gtk_check_button_get_active(check) &&
                !g_hash_table_contains(visible, g_object_get_data(G_OBJECT(check), "path"))) {
                g_signal_handlers_block_matched(check, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, p);
                gtk_check_button_set_active(check, FALSE);
                g_signal_handlers_unblock_matched(check, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, p);
            }
        }
        if (!g_hash_table_size(visible)) {
            g_clear_pointer(&p->batch_dest, g_free);
            gtk_entry_set_placeholder_text(GTK_ENTRY(p->entry), "Relative output path");
            gtk_editable_set_text(GTK_EDITABLE(p->entry), "");
        }
    } else {
        g_object_set_data(G_OBJECT(p->review), "hidden-ok", GINT_TO_POINTER(1));
    }
    mark_state(p);
    cc_usage_follow(p);
    cc_statistics_follow(p);
}

static void batch_destination(GtkEditable *entry, gpointer data)
{
    struct page *p = data;
    if (g_hash_table_size(p->marks)) {
        replace(&p->batch_dest, gtk_editable_get_text(entry));
        mark_state(p);
    }
}

static void mark_toggled(GtkCheckButton *button, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    if (cc_whole_marks(p)) {
        cc_whole_toggle(p, path, gtk_check_button_get_active(button));
    } else if (gtk_check_button_get_active(button)) {
        if (!g_hash_table_size(p->marks)) {
            replace(&p->batch_dest, p->desk->dest);
            gtk_editable_set_text(GTK_EDITABLE(p->entry), p->batch_dest);
            gtk_entry_set_placeholder_text(GTK_ENTRY(p->entry), "Destination folder   /   Root");
        }
        g_hash_table_add(p->marks, g_strdup(path));
    } else {
        g_hash_table_remove(p->marks, path);
        if (!g_hash_table_size(p->marks)) {
            g_clear_pointer(&p->batch_dest, g_free);
            gtk_entry_set_placeholder_text(GTK_ENTRY(p->entry), "Relative output path");
            gtk_editable_set_text(GTK_EDITABLE(p->entry), "");
            if (p->selection && *p->selection) {
                g_autofree char *dest = project_path(p->desk->dest, p->selection);
                if (g_utf8_validate(dest, -1, NULL))
                    gtk_editable_set_text(GTK_EDITABLE(p->entry), dest);
            }
        }
    }
    mark_state(p);
    if (!g_object_get_data(G_OBJECT(p->box), "marking-page")) {
        cc_usage_follow(p);
        cc_statistics_follow(p);
    }
}

/* Review and apply use precisely the same byte-wise order of original paths.
 * A change in the selection, destination or catalog invalidates the review. */
static GList *ordered_paths(struct page *p)
{
    return g_list_sort(g_hash_table_get_keys(p->marks), (GCompareFunc)g_strcmp0);
}

static void inspect_marks(GtkWidget *popover, gpointer data)
{
    struct page *p = data;
    GtkWidget *paths = column(NULL, 6);
    char **s = lookup(p->desk, p->id);
    g_autofree char *count = mark_count(p, cc_hidden_marks(p));
    caption(paths, "strong", "%s    /    %s", s ? s[label] : "", count);
    g_autoptr(GList) ordered = ordered_paths(p);
    for (GList *node = ordered; node; node = node->next) {
        g_autofree char *id = NULL;
        const char *path = mark_parts(p, node->data, &id);
        char **src = path ? lookup(p->desk, id) : NULL;
        if (!src) {
            continue;
        }
        g_autofree char *dest = project_path(p->batch_dest, path);
        g_autofree char *from = display_path(path);
        g_autofree char *to = display_path(dest);
        caption(paths, "mono", "%s    /    %s    →    %s", src[label], from, to);
    }
    const struct cc_review_reply *details = g_object_get_data(G_OBJECT(p->review), "impact-details");
    if (details && details->impact.length)
        cc_plan_notices(paths, p);
    for (size_t i = 0; details && i < details->impact.length; ++i) {
        const struct cc_review_notice *entry = details->impact.notices + i;
        g_autofree char *requested = display_path(entry->requested);
        g_autofree char *result = display_path(entry->existing ? entry->existing : entry->reason);
        caption(paths, "gold", "%s    %s    →    %s", entry->existing ? "Placed elsewhere" : "Omitted",
                requested, result);
    }
    GtkWidget *scroller = cc_file_scroll(scroll(NULL, paths));
    gtk_widget_set_size_request(scroller, 450, 230);
    gtk_popover_set_child(GTK_POPOVER(popover), scroller);
}

static void free_impact(gpointer data)
{
#ifdef G_OS_UNIX
    cc_review_reply_clear(data);
#endif
    g_free(data);
}

static char *impact_summary(const struct cc_batch_impact *impact)
{
    g_autofree char *logical_size = g_format_size_full(impact->logical, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *unique = g_format_size_full(impact->distinct, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *overlap = g_format_size_full(impact->overlap, G_FORMAT_SIZE_IEC_UNITS);
    return g_strdup_printf("%s logical · %s distinct · %s in plan · %" PRIu64 " empty · %" PRIu64
                           " folders", logical_size, unique, overlap, impact->empty, impact->folders);
}

static void impact_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    p->impact_pending = FALSE;
    p->impact_valid = FALSE;
    g_object_set_data(G_OBJECT(p->review), "impact-details", NULL);
    if (cc_plan_choices(p, error))
        return;
    struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    g_autofree char *msg = NULL;
    if (error || !reply || reply->kind != CC_REVIEW_BATCH || strcmp(reply->snapshot, d->snapshot)) {
        msg = cc_display_path(error ? error : "No selection estimate returned");
    } else {
        const struct cc_batch_impact *impact = &reply->impact;
        g_autofree char *added = g_format_size_full(impact->extra, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *total = g_format_size_full(impact->total, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *summary = impact_summary(impact);
        msg = g_strdup_printf(
            "   /   +%" PRIu64 " %s · +%s   /   %" PRIu64 " %s skipped   /   Total %s\n"
            "%s · %" PRIu64 " omitted",
            impact->added, impact->added == 1 ? "item" : "items", added, impact->duplicates,
            impact->duplicates == 1 ? "duplicate" : "duplicates", total, summary, impact->skipped);
        if (impact->length) {
            struct cc_review_reply *saved = g_new(struct cc_review_reply, 1);
            *saved = *reply;
            *reply = (struct cc_review_reply){0};
            g_object_set_data_full(G_OBJECT(p->review), "impact-details", saved, free_impact);
        }
        p->impact_valid = TRUE;
        g_object_set_data_full(G_OBJECT(p->summary), "impact-note", g_steal_pointer(&msg), g_free);
        mark_summary(p);
        return;
    }
    gtk_label_set_text(GTK_LABEL(p->summary), msg);
    gtk_widget_set_tooltip_text(p->summary, msg);
}

static void submit_marks(struct page *p)
{
    struct desk *d = p->desk;
    if (!cc_marks_ready(p))
        return;
    if (p->impact_pending || d->busy || d->loading || !p->table) {
        message(d, "Please wait for the pending operation");
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup(d->cli));
    gboolean eligible = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(p->box), "eligible-tree"));
    const char *verb = eligible ? (p->impact_valid ? "add-eligible" : "impact-eligible")
                                : (p->impact_valid ? "add-mixed" : "impact-mixed");
    g_ptr_array_add(args, g_strdup(verb));
    g_ptr_array_add(args, g_strdup(d->project));
    g_autoptr(GList) ordered = ordered_paths(p);
    for (GList *node = ordered; node; node = node->next) {
        g_autofree char *id = NULL;
        const char *path = mark_parts(p, node->data, &id);
        if (!path) {
            message(d, "Locate the marked source or clear your selection.");
            return;
        }
        g_ptr_array_add(args, g_steal_pointer(&id));
        g_ptr_array_add(args, g_strdup(path));
        g_ptr_array_add(args, project_path(p->batch_dest, path));
    }
    g_ptr_array_add(args, NULL);
    if (p->impact_valid) {
        submit(d, p, changed, (const char **)args->pdata);
        mark_state(p);
    } else {
        p->impact_pending = TRUE;
        gtk_label_set_text(GTK_LABEL(p->summary), "Calculating net additions…");
        cc_plan_capture(p, (const char **)args->pdata);
        submit(d, p, impact_ready, (const char **)args->pdata);
    }
}

static void select_item(GtkWidget *button, struct page *p)
{
    struct desk *d = p->desk;
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    replace(&p->selection, path);
    replace(&p->selection_id, id);
    replace(&d->selected, path);
    replace(&d->selected_id, id);
    if (p->entry && !g_hash_table_size(p->marks)) {
        g_autofree char *name = g_path_get_basename(path);
        g_autofree char *dest = g_strconcat(d->dest, *d->dest ? "/" : "", name, NULL);
        if (g_utf8_validate(dest, -1, NULL))
            gtk_editable_set_text(GTK_EDITABLE(p->entry), dest);
        else
            gtk_editable_set_text(GTK_EDITABLE(p->entry), "");
    }
    GtkWidget *list = p->table;
    for (GtkWidget *w = gtk_widget_get_first_child(list); w; w = gtk_widget_get_next_sibling(w))
        gtk_widget_remove_css_class(w, "selected");
    gtk_widget_add_css_class(gtk_widget_get_parent(gtk_widget_get_parent(button)), "selected");
}

static void follow_inspectors(struct page *p, gboolean allow_open)
{
    struct desk *d = p->desk;
    int active = d->active;
    /* At high magnification a new bottom split would displace the file
     * being marked. Follow existing previews, and let F3 open a new one. */
    if (allow_open && d->scale < 250 && cc_file_scale(d) < 250) {
        show(d, preview, NULL, lower_group);
        show_details(d, FALSE);
    } else {
        for (int i = 0; i < d->n_groups; ++i) {
            GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
            for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
                GtkWidget *view = gtk_notebook_get_nth_page(book, j);
                struct page *tab = g_object_get_data(G_OBJECT(view), "page");
                if (!tab || tab->pinned || (tab->type != preview && tab->type != file_details))
                    continue;
                tab->action_owner = p->layout_serial;
                if (j == gtk_notebook_get_current_page(book))
                    render(tab);
                else
                    g_object_set_data(G_OBJECT(view), "deferred-view", GINT_TO_POINTER(1));
            }
        }
    }
    d->active = active;
    cc_statistics_follow(p);
}

void cc_focus_listing_item(struct page *p, GtkWidget *line)
{
    GtkWidget *button = g_object_get_data(G_OBJECT(line), "name-button");
    gtk_widget_grab_focus(button);
    if (!gtk_widget_has_css_class(line, "selected") ||
        g_strcmp0(p->desk->selected, p->selection) ||
        g_strcmp0(p->desk->selected_id, p->selection_id)) {
        select_item(button, p);
        /* Opening a menu must not make room for a new preview under the pointer. */
        follow_inspectors(p, FALSE);
    }
}

static void picked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    select_item(button, p);
    follow_inspectors(p, TRUE);
}

/* Use one allocation so the navigation stacks retain their g_free contract. */
struct folder_visit {
    guint64 offset;
    int sort_key;
    gboolean show_created;
    double scroll;
    char *path, *filter, *selection;
    char text[];
};

static struct folder_visit *current_folder(struct page *p)
{
    const char *selected = p->selection ? p->selection : "";
    const char *filter = folder_filter(p);
    size_t bytes = strlen(p->path) + strlen(filter) + strlen(selected) + 3;
    struct folder_visit *visit = g_malloc0(sizeof(*visit) + bytes);
    visit->offset = p->offset;
    visit->sort_key = p->sort_key;
    visit->show_created = p->show_created;
    GtkWidget *pane = gtk_widget_get_ancestor(p->content, GTK_TYPE_SCROLLED_WINDOW);
    if (pane)
        visit->scroll = gtk_adjustment_get_value(
            gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(pane)));
    visit->path = strcpy(visit->text, p->path);
    visit->filter = strcpy(visit->path + strlen(visit->path) + 1, filter);
    visit->selection = strcpy(visit->filter + strlen(filter) + 1, selected);
    return visit;
}

struct scroll_target {
    double y;
    gboolean wait;
};

static gboolean restore_scroll(GtkWidget *list, GdkFrameClock *clock, gpointer data)
{
    struct scroll_target *target = data;
    (void)clock;
    if (target->wait) {
        target->wait = FALSE;
        return G_SOURCE_CONTINUE;
    }
    GtkWidget *pane = gtk_widget_get_ancestor(list, GTK_TYPE_SCROLLED_WINDOW);
    if (pane)
        gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(pane)),
                                 target->y);
    return G_SOURCE_REMOVE;
}

static void restore_visit(struct page *p, const struct folder_visit *visit)
{
    replace(&p->path, visit->path);
    replace(&p->folder_filter, visit->filter);
    replace(&p->selection, visit->selection);
    replace(&p->selection_id, p->id);
    p->offset = visit->offset;
    p->sort_key = visit->sort_key;
    p->show_created = visit->show_created;
    struct scroll_target *target = g_new0(struct scroll_target, 1);
    target->wait = TRUE;
    target->y = visit->scroll;
    g_object_set_data_full(G_OBJECT(p->box), "visit-scroll", target, g_free);
}

void history(struct page *p, gboolean forward)
{
    GPtrArray *from = forward ? p->forward : p->back;
    GPtrArray *to = forward ? p->back : p->forward;
    if (!from->len)
        return;
    g_ptr_array_add(to, current_folder(p));
    g_autofree struct folder_visit *visit = g_ptr_array_steal_index(from, from->len - 1);
    restore_visit(p, visit);
    render(p);
}

static void step(GtkWidget *button, gpointer data)
{
    history(data, !!g_object_get_data(G_OBJECT(button), "forward"));
}

static void enter_folder(struct page *p, const char *path)
{
    g_ptr_array_add(p->back, current_folder(p));
    replace(&p->folder_filter, "");
    g_ptr_array_set_size(p->forward, 0);
    replace(&p->path, path);
    p->offset = 0;
    replace(&p->selection, NULL);
    render(p);
}

/* Explorer opens an unfiltered root. Keep the old folder in the same
 * history as a breadcrumb click, including selection and scroll position. */
void cc_open_source_root(struct desk *d, const char *id)
{
    struct page *p = show(d, files, id, main_group);
    if ((p->path && *p->path) || *folder_filter(p))
        enter_folder(p, "");
    gtk_widget_grab_focus(d->books[d->active]);
}

static void navigate(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    g_autofree char *path = g_strdup(g_object_get_data(G_OBJECT(button), "path"));
    if (p->type == search) {
        const char *id = g_object_get_data(G_OBJECT(button), "uuid");
        p = show(p->desk, files, id, main_group);
    }
    enter_folder(p, path);
}

/* Editing, closing or leaving the popover abandons this lookup alone. A
 * later request may already own the page when the close signal arrives. */
static void abandon_jump(GtkWidget *widget, gpointer data)
{
    struct page *p = g_object_get_data(G_OBJECT(data), "page");
    GtkWidget *field =
        GTK_IS_POPOVER(widget) ? g_object_get_data(G_OBJECT(widget), "folder-entry") : widget;
    if (!field)
        return;
    gpointer probe = g_object_steal_data(G_OBJECT(field), "probe");
    if (p && probe && probe == p->directory_request) {
        stop_directory(p);
        ++p->serial;
    }
    gtk_label_set_text(g_object_get_data(G_OBJECT(field), "folder-notice"), "");
}

static void checked_jump(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    GtkMenuButton *button = g_object_get_data(G_OBJECT(p->header), "location");
    GtkPopover *menu = gtk_menu_button_get_popover(button);
    GtkWidget *field = g_object_get_data(G_OBJECT(menu), "folder-entry");
    if (!gtk_widget_get_visible(GTK_WIDGET(menu)) || !field ||
        !g_object_steal_data(G_OBJECT(field), "probe"))
        return;
    if (error) {
        GtkLabel *notice = g_object_get_data(G_OBJECT(field), "folder-notice");
        gtk_label_set_text(notice, !strcmp(error, "Cannot read directory")
                                       ? "No such folder in this catalog. Correct the path."
                                       : error);
        gtk_widget_grab_focus(field);
        return;
    }
    g_autoptr(GtkWidget) entry = g_object_ref(field);
    gtk_popover_popdown(menu);
    navigate(entry, p);
}

static void jump_to_folder(GtkWidget *field, gpointer data)
{
    struct page *p = data;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(field));
    if (*path == '/')
        path++;
    GtkLabel *notice = g_object_get_data(G_OBJECT(field), "folder-notice");
    if (*path && !cc_valid_path(path)) {
        gtk_label_set_text(notice, "Enter a relative path without empty, . or .. components.");
        return;
    }
    if (p->directory_request || p->impact_pending) {
        gtk_label_set_text(notice, "Wait for the current lookup to finish, then press Enter.");
        return;
    }
    /* A zero-row list validates the entry type in the offline index without
     * sorting its children or touching the visible table and history. */
    gtk_label_set_text(notice, "Checking the catalog…");
    g_object_set_data_full(G_OBJECT(field), "path", g_strdup(path), g_free);
    request(p->desk, p, checked_jump, "list", p->desk->project, p->id, path, "0", "0", NULL);
    g_object_set_data(G_OBJECT(field), "probe", p->directory_request);
}

static void open_location(GtkWidget *menu, gpointer data)
{
    struct page *p = data;
    GtkWidget *box = column(NULL, 8);
    caption(box, "small", "FOLDER IN THIS SOURCE    /    ENTER TO OPEN");
    GtkWidget *entry = input(box, "Folder relative to the source root",
                             g_utf8_validate(p->path, -1, NULL) ? p->path : "");
    caption(box, "sub", "Clear the field for the root. Esc cancels.");
    GtkWidget *notice = caption(box, "gold", "%s", "");
    gtk_label_set_wrap(GTK_LABEL(notice), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(notice), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_max_width_chars(GTK_LABEL(notice), 42);
    gtk_widget_set_size_request(box, 300, -1);
    g_object_set_data(G_OBJECT(menu), "folder-entry", entry);
    g_object_set_data(G_OBJECT(entry), "folder-notice", notice);
    g_signal_connect_object(entry, "changed", G_CALLBACK(abandon_jump), p->box, 0);
    g_signal_connect(entry, "activate", G_CALLBACK(jump_to_folder), p);
    cc_menu_content(menu, box);
    gtk_widget_grab_focus(entry);
}

static void launched(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    struct desk *d = data;
    g_autoptr(GError) error = NULL;
    if (!g_app_info_launch_default_for_uri_finish(result, &error))
        diagnostic(d, "ERROR", error->message);
}

static void open_live(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    if (error)
        return;
    (void)lines;
    const char *path = d->inspection_reply ? d->inspection_reply->live_path : NULL;
    if (!path || !g_path_is_absolute(path)) {
        message(d, "Choose a regular file on a connected source.");
        return;
    }
    g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
    if (!uri) {
        message(d, "The desktop cannot represent this path.");
        return;
    }
    g_autofree char *display = display_path(path);
    g_autofree char *msg = g_strdup_printf(
        "Opening    /    %s    ·    The external application can edit this file.", display);
    message(d, msg);
    g_app_info_launch_default_for_uri_async(uri, NULL, NULL, launched, d);
}

static void open_path(struct desk *d, const char *id, const char *path)
{
    char **s = lookup(d, id);
    if (!s || !path || !*path) {
        message(d, "Select a file first.");
        return;
    }
    if (!*s[root] || binding_conflict(s)) {
        message(d, "Source unavailable. Connect the original drive and check its binding.");
        show(d, scan, id, main_group);
        return;
    }
    request(d, NULL, open_live, "live-path", d->project, id, path, NULL);
}

static gboolean selection_ready(struct page *p)
{
    if ((p->type != files && p->type != search) || cc_visible_selection(p))
        return TRUE;
    message(p->desk, "Choose a visible file or folder first");
    return FALSE;
}

void open_selected(struct page *p)
{
    if (!selection_ready(p))
        return;
    open_path(p->desk, (p->type == preview || p->type == file_details) ? p->path : p->selection_id,
              p->selection);
}

static void focus_preview(struct page *p, gboolean hex)
{
    if (!selection_ready(p))
        return;
    struct desk *d = p->desk;
    if (p->type == file_details && (!p->selection || !*p->selection)) {
        message(d, "Select a file first.");
        return;
    }
    if (p->type != preview && p->selection && *p->selection) {
        replace(&d->selected, p->selection);
        replace(&d->selected_id, p->type == file_details ? p->path : p->selection_id);
    }
    struct page *view = p->type == preview ? p : show_preview(d, TRUE);
    if (!view || (p == view && !cc_activate_tab(view)))
        return;
    /* From a list, request hex even if the following viewer already shows
     * it. Only a command in Preview itself switches back to formatted data. */
    if (hex && (p == view || !view->hex_view)) {
        view->hex_view = !view->hex_view;
        render(view);
    }
    gtk_widget_child_focus(view->header, GTK_DIR_TAB_FORWARD);
}

void preview_selected(struct page *p)
{
    focus_preview(p, FALSE);
}

void cc_hex_selected(struct page *p)
{
    focus_preview(p, TRUE);
}

static void twice(GtkGestureClick *gesture, int count, double x, double y, gpointer data)
{
    (void)x;
    (void)y;
    if (count == 1 && (gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture)) &
                       GDK_CONTROL_MASK)) {
        GtkWidget *name = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        GtkWidget *item = gtk_widget_get_parent(gtk_widget_get_parent(name));
        GtkCheckButton *check = g_object_get_data(G_OBJECT(item), "mark-check");
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        gtk_check_button_set_active(check, !gtk_check_button_get_active(check));
        return;
    }
    if (count != 2) {
        return;
    }
    struct page *p = data;
    GtkWidget *b = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    if (g_object_get_data(G_OBJECT(b), "folder"))
        navigate(b, p);
    else
        open_path(p->desk, g_object_get_data(G_OBJECT(b), "uuid"),
                  g_object_get_data(G_OBJECT(b), "path"));
}

void cc_reorder_page(struct page *p)
{
    p->offset = 0;
    p->reordering = TRUE;
    render(p);
    p->reordering = FALSE;
    /* The entry belongs to this render. A superseding request drops the
     * focus intent along with the old controls. */
    if (p->entry)
        g_object_set_data(G_OBJECT(p->entry), "focus-after-sort", GINT_TO_POINTER(1));
}

static void apply_filter(GtkWidget *entry, gpointer data)
{
    struct page *p = data;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    if (!strcmp(text, folder_filter(p)))
        return;
    replace(&p->folder_filter, text);
    cc_reorder_page(p);
}

static void filter_changed(GtkEditable *entry, gpointer data)
{
    struct page *p = data;
    const char *text = gtk_editable_get_text(entry);
    gboolean dirty = strcmp(text, folder_filter(p)) != 0;
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY,
                                      *text || dirty ? "edit-clear-symbolic" : NULL);
    if (dirty)
        gtk_widget_add_css_class(GTK_WIDGET(entry), "gold");
    else
        gtk_widget_remove_css_class(GTK_WIDGET(entry), "gold");
    if (p->impact_pending || p->impact_valid)
        mark_state(p);
}

static void filter_icon(GtkEntry *entry, GtkEntryIconPosition where, gpointer data)
{
    if (where == GTK_ENTRY_ICON_SECONDARY)
        gtk_editable_set_text(GTK_EDITABLE(entry), "");
    apply_filter(GTK_WIDGET(entry), data);
}

static gboolean filter_key(GtkEventControllerKey *keys, guint key, guint code,
                           GdkModifierType state, gpointer data)
{
    (void)code;
    (void)state;
    if (key != GDK_KEY_Escape)
        return FALSE;
    GtkWidget *entry = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    filter_icon(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY, data);
    return TRUE;
}

static void folder_search(struct page *p)
{
    GtkWidget *entry = input(p->header, "Filter this folder", folder_filter(p));
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 13);
    gtk_widget_set_hexpand(entry, FALSE);
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(entry), GTK_ENTRY_ICON_PRIMARY,
                                      "system-search-symbolic");
    gtk_entry_set_icon_tooltip_text(GTK_ENTRY(entry), GTK_ENTRY_ICON_PRIMARY,
                                    "Apply name filter · Enter");
    gtk_widget_set_tooltip_text(
        entry,
        "Case-sensitive name within this folder · / to focus · Enter to apply · Esc to clear");
    g_signal_connect(entry, "activate", G_CALLBACK(apply_filter), p);
    g_signal_connect(entry, "changed", G_CALLBACK(filter_changed), p);
    g_signal_connect(entry, "icon-press", G_CALLBACK(filter_icon), p);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(filter_key), p);
    gtk_widget_add_controller(entry, keys);
    filter_changed(GTK_EDITABLE(entry), p);
}

static void find(GtkWidget *entry, gpointer data)
{
    struct page *p = data;
    replace(&p->path, gtk_editable_get_text(GTK_EDITABLE(entry)));
    p->offset = 0;
    replace(&p->selection, NULL);
    replace(&p->selection_id, NULL);
    p->sort_key = 0;
    render(p);
}

static gboolean query_ready(struct page *p)
{
    GtkWidget *query = g_object_get_data(G_OBJECT(p->header), "query");
    if (p->type != search || *p->id || !query ||
        !strcmp(gtk_editable_get_text(GTK_EDITABLE(query)), p->path))
        return TRUE;
    message(p->desk, "Press Enter to apply the edited search first.");
    gtk_widget_grab_focus(query);
    return FALSE;
}

void cc_reverse_sort(struct page *p)
{
    if (!query_ready(p))
        return;
    p->sort_key = p->sort_key ? -p->sort_key : -1;
    cc_reorder_page(p);
}

static void review_results(GtkWidget *button, gpointer data);

void add_selected(struct page *p)
{
    if (!query_ready(p))
        return;
    struct desk *d = p->desk;
    if (p->type == files) {
        GtkWidget *entry = filter_entry(p);
        if (!p->table || !entry) {
            message(d, "Wait for the folder to load");
            return;
        }
        if (strcmp(gtk_editable_get_text(GTK_EDITABLE(entry)), folder_filter(p))) {
            message(d, "Press Enter to apply the folder filter before reviewing files.");
            gtk_widget_grab_focus(entry);
            return;
        }
    }
    if (g_object_get_data(G_OBJECT(p->review), "all-files")) {
        message(d, "Confirm all files or cancel the whole-search review first.");
        return;
    }
    if (cc_whole_marks(p)) {
        review_results(NULL, p);
        return;
    }
    if (g_hash_table_size(p->marks)) {
        submit_marks(p);
        return;
    }
    const char *id = p->type == files                                  ? p->id
                     : (p->type == preview || p->type == file_details) ? p->path
                                                                       : p->selection_id;
    if (!p->selection || !*p->selection || !p->entry || !lookup(d, id)) {
        message(d, "Select a file or folder first");
        return;
    }
    if (!selection_ready(p))
        return;
    const char *dest = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!*dest) {
        message(d, "Enter a relative destination path");
        return;
    }
    cc_plan_single(p, id, p->selection, dest);
}

/* A whole-query action has its own confirmation. It never writes to the
 * mark set, even when a query spans many pages and many sources. */
static void results_request(struct page *p, char **scope, const char *verb, response_fn done)
{
    struct desk *d = p->desk;
    char **whole = cc_whole_marks(p);
    if (!whole) {
        request(d, p, done, verb, d->project, scope[0], scope[1], NULL);
        return;
    }
    if (!cc_whole_valid(p) || !cc_whole_count(p)) {
        mark_state(p);
        message(d, "The selection is empty or changed. Review the current marks.");
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, (gpointer)verb);
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, "--from");
    g_ptr_array_add(args, scope[1]);
    g_auto(GStrv) selection = cc_result_scope(p);
    for (guint i = 1; selection[i]; ++i)
        g_ptr_array_add(args, selection[i]);
    g_ptr_array_add(args, NULL);
    submit(d, p, done, (const char **)args->pdata);
}

static void confirm_results(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    (void)button;
    char **scope = g_object_get_data(G_OBJECT(p->review), "all-files");
    if (!scope || !p->impact_valid || !query_ready(p) || strcmp(scope[1], d->dest) ||
        strcmp(scope[2], d->snapshot) || g_hash_table_size(p->marks) || d->busy || d->loading) {
        message(d, "Scope changed or busy. Review all matching files again.");
        return;
    }
    results_request(p, scope, "add-results", changed);
    mark_state(p);
}

static void cancel_results(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    render(p);
}

static void results_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    p->impact_pending = FALSE;
    char **scope = g_object_get_data(G_OBJECT(p->review), "all-files");
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    if (error || !scope || !reply || reply->kind != CC_REVIEW_BATCH ||
        strcmp(reply->snapshot, d->snapshot)) {
        mark_state(p);
        message(d, error ? error : "Review failed. Reapply your query.");
        return;
    }
    const struct cc_batch_impact *impact = &reply->impact;
    g_autofree char *added = g_format_size_full(impact->extra, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *total = g_format_size_full(impact->total, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *summary = impact_summary(impact);
    g_autofree char *folder = display_path(scope[1]);
    g_autofree char *text = g_strdup_printf(
        "%s → %s%s%s\n"
        "%" PRIu64 " added · %" PRIu64 " duplicates · %" PRIu64 " skipped · +%s · total %s\n%s",
        p->type == files    ? "Matching children and subtrees"
        : cc_whole_marks(p) ? "Marked regular files"
                            : "All matching regular files",
        folder, *folder ? "/" : "", p->type == files ? "<name>" : "<source UUID>/<path>",
        impact->added, impact->duplicates, impact->skipped, added, total, summary);
    gtk_label_set_text(GTK_LABEL(p->summary), text);
    gtk_widget_set_tooltip_text(p->summary, text);
    GtkWidget *confirm = g_object_get_data(G_OBJECT(p->review), "confirm-results");
    gtk_widget_set_sensitive(confirm, impact->added != 0);
    p->impact_valid = TRUE;
}

static void review_results(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkWidget *popover = button ? gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER) : NULL;
    if (popover) {
        gtk_popover_popdown(GTK_POPOVER(popover));
    }
    if (!p->table || !query_ready(p) || p->impact_pending || d->busy || d->loading ||
        g_object_get_data(G_OBJECT(p->review), "all-files") || g_hash_table_size(p->marks)) {
        message(d, "Apply the query, wait for results and clear individual marks first.");
        return;
    }
    mark_state(p);
    g_autoptr(GString) expr =
        *p->path ? search_expression(p->path) : g_string_new("? distinct:yes");
    char *scope[] = {expr->str, d->dest, d->snapshot, NULL};
    g_object_set_data_full(G_OBJECT(p->review), "all-files", g_strdupv(scope),
                           (GDestroyNotify)g_strfreev);
    p->impact_pending = TRUE;
    p->impact_valid = FALSE;
    gtk_widget_set_visible(p->review, TRUE);
    for (GtkWidget *w = gtk_widget_get_first_child(p->review); w;
         w = gtk_widget_get_next_sibling(w)) {
        gtk_widget_set_visible(w, w == p->summary);
    }
    GtkWidget *confirm = action(p->review,
                                cc_whole_marks(p)  ? "Confirm marked matches"
                                : p->type == files ? "Confirm matching trees"
                                                   : "Confirm all files",
                                "primary", G_CALLBACK(confirm_results), p);
    g_object_set_data(G_OBJECT(p->review), "confirm-results", confirm);
    gtk_widget_set_sensitive(confirm, FALSE);
    action(p->review, "Cancel", "border", G_CALLBACK(cancel_results), p);
    g_object_set_data(G_OBJECT(p->header), "directory-progress", p->summary);
    gtk_label_set_text(GTK_LABEL(p->summary), "Reviewing all matching files…");
    results_request(p, scope, "impact-results", results_ready);
}

static void add_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    add_selected(data);
}

static void folder_count(struct page *p, guint64 matches, guint64 total)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->header), "folder-count");
    if (*folder_filter(p))
        caption(box, "mint", "%" G_GUINT64_FORMAT " of %" G_GUINT64_FORMAT, matches, total);
    else
        caption(box, "sub", "%" G_GUINT64_FORMAT " %s", matches,
                matches == 1 ? "entry" : "entries");
}

struct list_row {
    GtkWidget *cells[file_column_count];
    char *path, *source;
    gint64 dates[2];
};

static void free_row(gpointer data)
{
    struct list_row *item = data;
    g_free(item->path);
    g_free(item->source);
    g_free(item);
}

static char *result_order(struct page *p)
{
    const char *keys[] = {"name", "source", "size", "paths", "sources", "plan", "status", "mtime"};
    G_STATIC_ASSERT(G_N_ELEMENTS(keys) == file_column_count);
    if (!p->sort_key || ABS(p->sort_key) > (int)G_N_ELEMENTS(keys))
        return g_strdup("natural");
    return g_strconcat(p->sort_key < 0 ? "-" : "", keys[ABS(p->sort_key) - 1], NULL);
}

static char *directory_order(struct page *p)
{
    const char *keys[] = {
        "name", p->show_created ? "btime" : "mtime", "size", "paths", "sources", "plan", "status",
        "mode"};
    G_STATIC_ASSERT(G_N_ELEMENTS(keys) == file_column_count);
    if (!p->sort_key || ABS(p->sort_key) > (int)G_N_ELEMENTS(keys))
        p->sort_key = 1;
    return g_strconcat(p->sort_key < 0 ? "-" : "", keys[ABS(p->sort_key) - 1], NULL);
}

static char *date_text(gint64 value, gboolean creation, gboolean detailed);

/* Both dates already belong to this page. Replacing the complete folder
 * on a display-only change drops keyboard focus and the user's draft text.
 * A date sort is the one case where switching dates reorders the folder. */
void toggle_file_date(struct page *p)
{
    if (p->type != files)
        return;
    p->show_created = !p->show_created;
    if (ABS(p->sort_key) == 2) {
        cc_reorder_page(p);
        return;
    }
    if (!p->table || !p->headings)
        return;
    for (GtkWidget *w = gtk_widget_get_first_child(p->headings); w;
         w = gtk_widget_get_next_sibling(w)) {
        GObject *header = g_object_get_data(G_OBJECT(w), "header");
        if (header && GPOINTER_TO_INT(g_object_get_data(header, "column")) == 2) {
            gtk_label_set_text(button_text(GTK_WIDGET(header)),
                               p->show_created ? "CREATED" : "MODIFIED");
            break;
        }
    }
    for (GtkWidget *w = gtk_widget_get_first_child(p->table); w;
         w = gtk_widget_get_next_sibling(w)) {
        struct list_row *item = g_object_get_data(G_OBJECT(w), "row");
        if (item) {
            g_autofree char *stamp =
                date_text(item->dates[!!p->show_created], p->show_created, FALSE);
            gtk_label_set_text(GTK_LABEL(item->cells[1]), stamp);
        }
    }
}

static void swap_date(GtkWidget *button, gpointer data)
{
    (void)button;
    toggle_file_date(data);
}

static void reordered(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    int key = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "column"));
    if (!query_ready(p))
        return;
    p->sort_key = p->sort_key == key ? -key : key;
    cc_reorder_page(p);
}

static void resize_begin(GtkGestureDrag *drag, double x, double y, gpointer data)
{
    (void)data;
    (void)x;
    (void)y;
    GtkWidget *header =
        gtk_widget_get_parent(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(drag)));
    g_object_set_data(G_OBJECT(drag), "start", GINT_TO_POINTER(gtk_widget_get_width(header)));
}

/* Keep saved widths in pixels at 100% and a 14px file font. Scaling is a presentation change,
 * including for inactive tabs and for windows on a different monitor. */
static int column_pixels(const struct page *p, int i)
{
    return (p->widths[i] * cc_file_scale(p->desk) + 50) / 100;
}

static void apply_width(struct page *p, GtkWidget *header, int i)
{
    int pixels = column_pixels(p, i);
    gtk_widget_set_size_request(header, pixels, -1);
    for (GtkWidget *w = gtk_widget_get_first_child(p->table); w;
         w = gtk_widget_get_next_sibling(w)) {
        struct list_row *item = g_object_get_data(G_OBJECT(w), "row");
        if (item && item->cells[i]) {
            gtk_widget_set_size_request(item->cells[i], pixels, -1);
        }
    }
}

static void arrange_review(struct page *p)
{
    if (!p->summary || !p->apply || !p->entry || !p->review ||
        gtk_widget_get_parent(p->summary) != p->review ||
        gtk_widget_get_parent(p->apply) != p->actions) {
        return;
    }
    gboolean large = p->desk->scale >= 250;
    gtk_label_set_lines(GTK_LABEL(p->summary), large ? 1 : -1);
    GtkWidget *anchor = g_object_get_data(G_OBJECT(p->review), "summary-anchor");
    if (anchor && gtk_widget_get_parent(anchor) == p->review) {
        gtk_box_reorder_child_after(GTK_BOX(p->review), p->summary, large ? NULL : anchor);
    }
    GtkWidget *last = gtk_widget_get_last_child(p->actions);
    if (large || last != p->apply) {
        gtk_box_reorder_child_after(GTK_BOX(p->actions), p->apply, large ? p->entry : last);
    }
}

void cc_scale_columns(struct desk *d)
{
    for (int group = 0; group < d->n_groups; ++group) {
        if (!d->books[group]) {
            continue;
        }
        GtkNotebook *book = GTK_NOTEBOOK(d->books[group]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *box = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(box), "page");
            if (!p || (p->type != files && p->type != search)) {
                continue;
            }
            arrange_review(p);
            if (!p->headings || !p->table) {
                continue;
            }
            /* Files and Find show the date and source at different positions. */
            for (GtkWidget *w = gtk_widget_get_first_child(p->headings); w;
                 w = gtk_widget_get_next_sibling(w)) {
                GObject *button = g_object_get_data(G_OBJECT(w), "header");
                int key = GPOINTER_TO_INT(g_object_get_data(button, "column"));
                apply_width(p, w, key - 1);
            }
        }
    }
}

static void set_width(struct page *p, GtkWidget *header, int i, int pixels, gboolean fit)
{
    /* Round a drag to the nearest logical pixel. Fit must always round up. */
    double width = CLAMP(pixels * 100. / cc_file_scale(p->desk), 52, 800);
    p->widths[i] = fit ? (int)ceil(width) : (int)(width + .5);
    apply_width(p, header, i);
}

static void resize_column(GtkGestureDrag *drag, double x, double y, gpointer data)
{
    struct page *p = data;
    (void)y;
    int start = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(drag), "start"));
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(drag), "key"));
    GtkWidget *header =
        gtk_widget_get_parent(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(drag)));
    set_width(p, header, i, start + (int)x, FALSE);
}

static int measured_width(GtkWidget *widget)
{
    if (!widget)
        return 0;
    if (GTK_IS_LABEL(widget)) {
        g_autoptr(PangoLayout) layout =
            gtk_widget_create_pango_layout(widget, gtk_label_get_text(GTK_LABEL(widget)));
        int width = 0;
        pango_layout_get_pixel_size(layout, &width, NULL);
        return width + 8;
    }
    int total = GTK_IS_BUTTON(widget) ? 22 : 0;
    if (GTK_IS_CHECK_BUTTON(widget))
        return 26;
    for (GtkWidget *w = gtk_widget_get_first_child(widget); w; w = gtk_widget_get_next_sibling(w)) {
        if (gtk_widget_has_css_class(w, "cc-icon")) {
            int width;
            gtk_widget_measure(w, GTK_ORIENTATION_HORIZONTAL, -1, &width, NULL, NULL, NULL);
            total += width;
            if (GTK_IS_BOX(widget))
                total += gtk_box_get_spacing(GTK_BOX(widget));
        } else {
            total += 4 + measured_width(w);
        }
    }
    return total;
}

static void fit_header(struct page *p, GtkWidget *header, int i)
{
    int width = measured_width(header);
    for (GtkWidget *w = gtk_widget_get_first_child(p->table); w;
         w = gtk_widget_get_next_sibling(w)) {
        struct list_row *item = g_object_get_data(G_OBJECT(w), "row");
        if (item && item->cells[i])
            width = MAX(width, measured_width(item->cells[i]));
    }
    set_width(p, header, i, width, TRUE);
}

static void fit_column(GtkGestureClick *click, int count, double x, double y, gpointer data)
{
    (void)x;
    (void)y;
    if (count != 2)
        return;
    struct page *p = data;
    GtkWidget *handle = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(click));
    GtkWidget *header = gtk_widget_get_parent(handle);
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(click), "key"));
    fit_header(p, header, i);
}

static void heading(struct page *p, int i, const char *title, int width)
{
    if (!p->widths[i])
        p->widths[i] = width;
    GtkWidget *cell = row(p->headings, 2);
    gtk_widget_set_hexpand(cell, i == 0);
    gtk_widget_set_hexpand_set(cell, TRUE);
    GtkWidget *btn = stretch(action(cell, title, "small", G_CALLBACK(reordered), p));
    gtk_label_set_max_width_chars(button_text(btn), 1);
    if (ABS(p->sort_key) == i + 1) {
        gboolean ascending = p->sort_key > 0;
        cc_button_icon(btn, ascending ? "go-up-symbolic" : "go-down-symbolic");
        g_autofree char *sorted =
            g_strdup_printf("%s, sorted %s", title, ascending ? "ascending" : "descending");
        cc_control_name(btn, sorted);
    }
    const char *how = p->type == files
                          ? "Sort the whole folder. Click again to reverse. Folders stay first."
                          : "Sort all matching results. Click again to reverse.";
    const char *meaning = i == 3   ? "Matching original paths, including repeats on one source."
                          : i == 4 ? "Distinct matching sources. Letters refer to Project Explorer."
                          : i == 1 && p->type == search ? "Source of the displayed path."
                                                        : NULL;
    g_autofree char *tip = meaning ? g_strdup_printf("%s\n%s", meaning, how) : g_strdup(how);
    gtk_widget_set_tooltip_text(btn, tip);
    if (p->type == files && i == 1) {
        GtkWidget *switcher = icon_action(cell, "cc-compare", "link", G_CALLBACK(swap_date), p);
        cc_shortcut_hint(p->desk, switcher, "Switch between modified and created time", "Ctrl+T",
                         CC_HINT_TOOLTIP);
    }
    g_object_set_data(G_OBJECT(cell), "default", GINT_TO_POINTER(width));
    g_object_set_data(G_OBJECT(cell), "header", btn);
    g_object_set_data(G_OBJECT(btn), "column", GINT_TO_POINTER(i + 1));
    gtk_widget_set_size_request(cell, column_pixels(p, i), -1);
    GtkSizeGroup **widths = g_object_get_data(G_OBJECT(p->headings), "file-columns");
    g_autoptr(GtkSizeGroup) group = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
    gtk_size_group_add_widget(group, cell);
    widths[i] = group;
    GtkWidget *handle = put(cell, gtk_separator_new(GTK_ORIENTATION_VERTICAL), NULL);
    gtk_widget_add_css_class(handle, "column-grip");
    gtk_widget_set_size_request(handle, 9, 16);
    gtk_widget_set_cursor_from_name(handle, "col-resize");
    GtkGesture *drag = gtk_gesture_drag_new();
    g_object_set_data(G_OBJECT(drag), "key", GINT_TO_POINTER(i));
    g_signal_connect(drag, "drag-begin", G_CALLBACK(resize_begin), p);
    g_signal_connect(drag, "drag-update", G_CALLBACK(resize_column), p);
    gtk_widget_add_controller(handle, GTK_EVENT_CONTROLLER(drag));
    GtkGesture *click = gtk_gesture_click_new();
    g_object_set_data(G_OBJECT(click), "key", GINT_TO_POINTER(i));
    g_signal_connect(click, "pressed", G_CALLBACK(fit_column), p);
    gtk_widget_add_controller(handle, GTK_EVENT_CONTROLLER(click));
    gtk_widget_set_tooltip_text(handle, "Drag to resize. Double click to fit loaded rows.");
}

static char *date_text(gint64 value, gboolean creation, gboolean detailed)
{
    if (creation && !value)
        return g_strdup(detailed ? "Unavailable" : "—");
    gint64 seconds = value / 1000000000;
    if (value % 1000000000 < 0)
        seconds--;
    g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(seconds);
    if (!stamp)
        return g_strdup_printf("%" G_GINT64_FORMAT, value);
    if (!detailed)
        return g_date_time_format(stamp, "%Y-%m-%d %H:%M");
    g_autofree char *formatted = g_date_time_format(stamp, "%Y-%m-%d %H:%M:%S %z");
    return g_strdup_printf("%s    (%" G_GINT64_FORMAT " ns)", formatted, value);
}

/* Fetch a small sample only when GTK actually asks for a tooltip. The
 * request is independent of selection, page navigation and live previews. */
static gboolean request_hint(GtkWidget *button, int x, int y, gboolean keyboard,
                             GtkTooltip *tooltip, gpointer data)
{
    (void)x;
    (void)y;
    (void)keyboard;
    (void)tooltip;
    struct desk *d = data;
    if (!g_object_get_data(G_OBJECT(button), "hint-pending") && !d->loading && !d->closing) {
        g_object_set_data(G_OBJECT(button), "hint-pending", GINT_TO_POINTER(1));
        request_locations_hint(d, button);
    }
    return FALSE;
}

void show_locations_hint(struct desk *d, GtkWidget *button, const struct cc_inspection *info)
{
    if (!info->file.path)
        return;
    g_autoptr(GString) text = g_string_new(gtk_widget_get_tooltip_text(button));
    g_string_append_printf(text, "\n\n%s    ·    %" G_GUINT64_FORMAT " paths on %" G_GUINT64_FORMAT
                           " sources", info->partial ? "Available catalogs" : "Entire project",
                           (guint64)info->paths, (guint64)info->sources);
    guint shown = 0;
    for (size_t i = 0; i < info->length; ++i) {
        const struct cc_location *entry = info->items + i;
        char **s = lookup(d, entry->uuid);
        if (!s)
            continue;
        g_autofree char *path = display_path(entry->path);
        g_autofree char *name = display_path(s[label]);
        gboolean selected = !g_strcmp0(entry->uuid, g_object_get_data(G_OBJECT(button), "uuid")) &&
                            !g_strcmp0(entry->path, g_object_get_data(G_OBJECT(button), "path"));
        if (!selected && !g_object_get_data(G_OBJECT(button), "other-location"))
            g_object_set_data_full(G_OBJECT(button), "other-location",
                                   g_strdup_printf("%s / %s", name, path), g_free);
        g_string_append_printf(text, "\n%s    /    %s    ·    %s", name, path,
                               selected ? "Indexed original" : "Identical catalog bytes");
        shown++;
    }
    guint64 total = info->paths;
    if (total > shown)
        g_string_append_printf(text, "\n+ %" G_GUINT64_FORMAT " more in Preview", total - shown);
    g_string_append(text, info->planned ? "\nIn the plan. Verify the archive in Details."
                                        : "\nOutside the plan. Archive status unchecked.");
    gtk_widget_set_tooltip_text(button, text->str);
    gtk_widget_trigger_tooltip_query(button);
}

/* At high magnification a digest alone can span several screens. Limit
 * the transient hint to three lines, including a location when available.
 * The keyboard inspector retains the complete recorded facts. */
static gboolean compact_hint(GtkWidget *widget, int x, int y, gboolean keyboard,
                             GtkTooltip *tooltip, gpointer data)
{
    (void)x;
    (void)y;
    (void)keyboard;
    struct page *p = data;
    GtkRoot *window = gtk_widget_get_root(widget);
    double scale = MAX(cc_file_scale(p->desk), p->desk->scale);
    if (!window || scale < 150)
        return FALSE;
    GtkWidget *parent = gtk_widget_get_parent(widget);
    if (GTK_IS_BUTTON(widget))
        parent = gtk_widget_get_parent(parent);
    struct list_row *item = g_object_get_data(G_OBJECT(parent), "row");
    if (!item)
        return FALSE;
    int width = gtk_widget_get_width(GTK_WIDGET(window));
    int columns = CLAMP((int)(width * 7 / scale), 8, 64);
    g_auto(GStrv) sources = NULL;
    g_autofree char *summary = NULL;
    const char *lines[3] = {NULL};
    if (widget == item->cells[4]) {
        sources = g_strsplit(gtk_widget_get_tooltip_text(widget), "\n", 4);
        for (int i = 0; i < 3 && sources[i]; ++i)
            lines[i] = sources[i];
    } else {
        GtkWidget *button = g_object_get_data(G_OBJECT(parent), "name-button");
        lines[0] = gtk_label_get_text(button_text(button));
        summary = g_strdup_printf("%s · %s", gtk_label_get_text(GTK_LABEL(item->cells[2])),
                                  gtk_label_get_text(GTK_LABEL(item->cells[6])));
        lines[1] = summary;
        lines[2] = g_object_get_data(G_OBJECT(button), "other-location");
        if (!lines[2])
            lines[2] = gtk_label_get_text(GTK_LABEL(item->cells[p->type == files ? 1 : 7]));
    }
    GtkWidget *box = column(NULL, 1);
    for (int i = 0; i < 3 && lines[i]; ++i) {
        GtkWidget *line = put(box, gtk_label_new(lines[i]), NULL);
        gtk_label_set_xalign(GTK_LABEL(line), 0);
        gtk_label_set_single_line_mode(GTK_LABEL(line), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(line), columns);
        gtk_label_set_ellipsize(GTK_LABEL(line), PANGO_ELLIPSIZE_MIDDLE);
    }
    gtk_tooltip_set_custom(tooltip, box);
    return TRUE;
}

static GtkWidget *file_row(struct page *p, int index)
{
    GtkWidget *item = p->table ? gtk_widget_get_first_child(p->table) : NULL;
    for (int i = 0; item; item = gtk_widget_get_next_sibling(item), ++i) {
        if (index == i || (index < 0 && gtk_widget_has_css_class(item, "selected"))) {
            return item;
        }
    }
    return NULL;
}

static void focus_result(struct page *p, int index)
{
    GtkWidget *item = file_row(p, index);
    GtkWidget *button = item ? g_object_get_data(G_OBJECT(item), "name-button") : NULL;
    if (button) {
        picked(button, p);
        gtk_widget_grab_focus(button);
    }
}

static void details_clicked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    if (!selection_ready(p))
        return;
    if (!p->selection || !*p->selection) {
        message(p->desk, "Select a file or folder to inspect.");
        return;
    }
    replace(&p->desk->selected, p->selection);
    replace(&p->desk->selected_id, p->type == preview ? p->path : p->selection_id);
    show_details(p->desk, TRUE);
}

static void change_page_marks(struct page *p, gboolean invert)
{
    if (!p->table || !query_ready(p)) {
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "marking-page", GINT_TO_POINTER(1));
    for (GtkWidget *item = gtk_widget_get_first_child(p->table); item;
         item = gtk_widget_get_next_sibling(item)) {
        GtkCheckButton *check = g_object_get_data(G_OBJECT(item), "mark-check");
        if (check && cc_row_visible(item)) {
            gtk_check_button_set_active(check, !invert || !gtk_check_button_get_active(check));
        }
    }
    g_object_set_data(G_OBJECT(p->box), "marking-page", NULL);
    cc_usage_follow(p);
    cc_statistics_follow(p);
}

static void mark_page(GtkWidget *button, gpointer data)
{
    change_page_marks(data, !button || g_object_get_data(G_OBJECT(button), "invert") != NULL);
}

static void review_tree(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    if (cc_whole_marks(p)) {
        add_selected(p);
        return;
    }
    if (!p->table || p->impact_pending || !query_ready(p) || !cc_marks_ready(p)) {
        return;
    }
    if (!g_hash_table_size(p->marks)) {
        GtkWidget *item = file_row(p, -1);
        if (!item || !cc_row_visible(item)) {
            message(p->desk, "Choose a visible file or folder first");
            return;
        }
        gtk_check_button_set_active(g_object_get_data(G_OBJECT(item), "mark-check"), TRUE);
    }
    if (!g_object_get_data(G_OBJECT(p->box), "eligible-tree")) {
        mark_state(p);
        g_object_set_data(G_OBJECT(p->box), "eligible-tree", GINT_TO_POINTER(1));
    }
    add_selected(p);
}

gboolean cc_listing_folder(struct page *p)
{
    GtkWidget *line = file_row(p, -1);
    GtkWidget *item = line ? g_object_get_data(G_OBJECT(line), "name-button") : NULL;
    return item && g_object_get_data(G_OBJECT(item), "folder");
}

gboolean cc_listing_command(struct page *p, const char *name)
{
    if (!p || (p->type != files && p->type != search))
        return FALSE;
    GtkWidget *item = file_row(p, -1);
    if (!strcmp(name, "enter")) {
        if (cc_listing_folder(p) && selection_ready(p))
            navigate(g_object_get_data(G_OBJECT(item), "name-button"), p);
    } else if (!strcmp(name, "toggle-mark")) {
        GtkCheckButton *check = item ? g_object_get_data(G_OBJECT(item), "mark-check") : NULL;
        if (check && gtk_widget_is_sensitive(GTK_WIDGET(check)) && selection_ready(p))
            gtk_check_button_set_active(check, !gtk_check_button_get_active(check));
    } else if (!strcmp(name, "mark-all"))
        cc_mark_matches(p->actions, p);
    else if (!strcmp(name, "clear-marks"))
        clear_marks(NULL, p);
    else if (!strcmp(name, "invert"))
        mark_page(NULL, p);
    else if (!strcmp(name, "mark-page"))
        change_page_marks(p, FALSE);
    else if (!strcmp(name, "tree"))
        review_tree(NULL, p);
    else if (!strcmp(name, "selection"))
        gtk_menu_button_popup(g_object_get_data(G_OBJECT(p->actions), "selection"));
    else if (!strcmp(name, "sort-name") || !strcmp(name, "sort-size"))
        browser_key(p, !strcmp(name, "sort-name") ? GDK_KEY_F3 : GDK_KEY_F6, GDK_CONTROL_MASK);
    else
        return FALSE;
    return TRUE;
}

static void toggle_pending(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    GtkWidget *entry = filter_entry(p);
    if (entry) {
        replace(&p->folder_filter, gtk_editable_get_text(GTK_EDITABLE(entry)));
    }
    gboolean enabled = g_object_get_data(G_OBJECT(p->box), "pending-only") == NULL;
    g_object_set_data(G_OBJECT(p->box), "pending-only", GINT_TO_POINTER(enabled));
    g_object_set_data(G_OBJECT(p->box), "unsecured-target", NULL);
    g_object_set_data(G_OBJECT(p->box), "unsecured-token", NULL);
    p->offset = 0;
    render(p);
}

/* Reading payloads is opt-in. The live target lasts for this tab only,
 * never the saved layout. A new page always rechecks its evidence. */
static void check_destination(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "target");
    const char *path = entry ? gtk_editable_get_text(entry) : NULL;
    if (path && !g_path_is_absolute(path)) {
        message(p->desk, "Choose the physical archive root to check.");
        return;
    }
    g_object_set_data_full(G_OBJECT(p->box), "unsecured-target", g_strdup(path), g_free);
    g_object_set_data(G_OBJECT(p->box), "unsecured-token", NULL);
    p->offset = 0;
    render(p);
}

static void destination_menu(struct page *p, GtkWidget *items)
{
    const char *target = g_object_get_data(G_OBJECT(p->box), "unsecured-target");
    caption(items, "sub",
            "Check current archive bytes and metadata for each file. "
            "Large folders may take time.");
    GtkWidget *line = row(items, 5);
    GtkWidget *entry = input(line, "Bound archive root", target ? target : p->desk->target);
    choose(line, entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    GtkWidget *check = action(items, "Verify destination before filtering", "border",
                              G_CALLBACK(check_destination), p);
    g_object_set_data(G_OBJECT(check), "target", entry);
    if (target)
        action(items, "Stop checking destination", "link", G_CALLBACK(check_destination), p);
}

static void unsecured_status(struct page *p, const struct cc_listing *page)
{
    if (page->proof == CC_LIST_ALL)
        return;
    g_object_set_data_full(G_OBJECT(p->box), "unsecured-token",
                           g_strdup(*page->token ? page->token : "none"), g_free);
    cc_validate_whole(p);
    if (page->proof == CC_LIST_CHECKED) {
        const char *target = g_object_get_data(G_OBJECT(p->box), "unsecured-target");
        caption(p->content, "sub",
                "Unsecured only    /    %" G_GUINT64_FORMAT " verified originals hidden    ·    "
                "%" G_GUINT64_FORMAT " uncertain originals kept    /    %s",
                (guint64)page->hidden, (guint64)page->uncertain, target);
        const char *when = g_object_get_data(G_OBJECT(p->box), "unsecured-time");
        caption(p->content, "sub",
                "Checked %s    ·    Scrolling, folder statistics and usage keep this result. "
                "Refresh to check again.", when ? when : "at load");
    } else if (page->proof == CC_LIST_UNAVAILABLE) {
        caption(p->content, "gold",
                "Archive unavailable, changed or not bound. Planned entries remain visible.");
    } else {
        caption(p->content, "sub",
                "Unsecured only    /    Rejected entries excluded. Planned files remain visible. "
                "Use Selection to verify a destination.");
    }
}

/* Keep only the most recent single addition, never a row number for undo.
 * The previous path and view belong to this particular Files tab. */
struct advance_position {
    GWeakRef tab;
    struct folder_visit *before;
    char *publication;
    guint serial;
    guint64 placements;
    gboolean eligible, applied, undo;
};

static void free_position(gpointer data)
{
    struct advance_position *pos = data;
    g_weak_ref_clear(&pos->tab);
    g_free(pos->publication);
    g_free(pos->before);
    g_free(pos);
}

static gboolean focused_files(struct page *p)
{
    GtkNotebook *book = GTK_NOTEBOOK(p->desk->books[p->desk->active]);
    return gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book)) == p->box;
}

/* A result can arrive after the user switched tabs or started typing.
 * Picking the requested row would also redirect all following inspectors. */
static gboolean can_focus_result(struct page *p)
{
    GtkRoot *window = gtk_widget_get_root(p->box);
    if (!window || !focused_files(p)) {
        return FALSE;
    }
    GtkWidget *focus = gtk_root_get_focus(window);
    return !GTK_IS_EDITABLE(focus) && !GTK_IS_TEXT_VIEW(focus);
}

void cc_review_edit(struct desk *d, struct page *p, char **args, double scroll_y)
{
    struct advance_position *pos = g_object_get_data(G_OBJECT(d->window), "advance-position");
    if (!strcmp(args[1], "undo") && pos && pos->applied) {
        pos->undo = TRUE;
        return;
    }
    g_object_set_data(G_OBJECT(d->window), "advance-position", NULL);
    if (!p || !p->advance || !focused_files(p) || g_hash_table_size(p->marks) ||
        g_strcmp0(p->id, args[3]) || g_strcmp0(p->selection, args[4])) {
        return;
    }
    pos = g_new0(struct advance_position, 1);
    g_weak_ref_init(&pos->tab, p->box);
    pos->before = current_folder(p);
    pos->before->scroll = scroll_y;
    pos->publication = g_strdup(p->publication);
    pos->placements = d->placements;
    pos->serial = p->serial;
    pos->eligible = g_object_get_data(G_OBJECT(p->box), "pending-only") != NULL;
    g_object_set_data_full(G_OBJECT(d->window), "advance-position", pos, free_position);
}

/* A successful command may have discovered a duplicate. Wait for project
 * status to prove a placement was added before moving the keyboard cursor. */
void cc_review_synced(struct desk *d)
{
    struct advance_position *pos = g_object_get_data(G_OBJECT(d->window), "advance-position");
    if (!pos || (pos->applied && !pos->undo)) {
        return;
    }
    g_autoptr(GObject) box = g_weak_ref_get(&pos->tab);
    struct page *p = box ? g_object_get_data(box, "page") : NULL;
    char **s = p ? lookup(d, p->id) : NULL;
    if (!s || !gtk_widget_get_root(p->box) || g_strv_length(s) <= publication_token ||
        g_strcmp0(s[publication_token], pos->publication) || g_hash_table_size(p->marks)) {
        g_object_set_data(G_OBJECT(d->window), "advance-position", NULL);
        return;
    }
    if (pos->undo) {
        if (d->placements == pos->placements) {
            restore_visit(p, pos->before);
            g_object_set_data(box, "pending-only", GINT_TO_POINTER(pos->eligible));
            replace(&d->selected, p->selection);
            replace(&d->selected_id, p->id);
        }
        g_object_set_data(G_OBJECT(d->window), "advance-position", NULL);
        return;
    }
    GtkWidget *item = file_row(p, -1);
    guint64 *count = g_object_get_data(box, "result-count");
    if (!item || !count || !p->advance || !focused_files(p) || p->serial != pos->serial ||
        g_strcmp0(p->selection, pos->before->selection) || d->placements <= pos->placements) {
        g_object_set_data(G_OBJECT(d->window), "advance-position", NULL);
        return;
    }
    pos->applied = TRUE;
    guint64 index = p->offset;
    while ((item = gtk_widget_get_prev_sibling(item))) {
        ++index;
    }
    if (index + 1 >= *count) {
        return;
    }
    /* A plan edit alone cannot remove a row from Unsecured only. */
    ++index;
    p->offset = index - index % CC_FILE_BATCH;
    g_object_set_data(G_OBJECT(p->header), "advance-target",
                      GUINT_TO_POINTER((guint)(index - p->offset) + 1));
}

static void toggle_advance(GtkCheckButton *button, gpointer data)
{
    struct page *p = data;
    p->advance = gtk_check_button_get_active(button);
}

static void change_width(GtkSpinButton *spin, gpointer data)
{
    struct page *p = data;
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(spin), "col"));
    GtkWidget *cell = g_object_get_data(G_OBJECT(spin), "heading");
    if (p->headings && cell && gtk_widget_get_parent(cell) == p->headings) {
        p->widths[i] = gtk_spin_button_get_value_as_int(spin);
        apply_width(p, cell, i);
    }
}

static void set_columns(struct page *p, int mode, int only)
{
    if (!p->table || !p->headings) {
        return;
    }
    for (GtkWidget *w = gtk_widget_get_first_child(p->headings); w;
         w = gtk_widget_get_next_sibling(w)) {
        GObject *btn = g_object_get_data(G_OBJECT(w), "header");
        int i = GPOINTER_TO_INT(g_object_get_data(btn, "column")) - 1;
        if (only >= 0 && i != only) {
            continue;
        }
        if (mode) {
            fit_header(p, w, i);
        } else {
            p->widths[i] = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "default"));
            apply_width(p, w, i);
        }
    }
}

void cc_reset_columns(struct page *p)
{
    /* A pending first listing will pick up the defaults when it arrives. */
    if (!p->table || !p->headings)
        memset(p->widths, 0, sizeof(p->widths));
    else
        set_columns(p, FALSE, -1);
}

static void columns_clicked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    int n = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "which")) - 1;
    gboolean reset = g_object_get_data(G_OBJECT(button), "reset") != NULL;
    if (reset)
        cc_reset_columns(p);
    else
        set_columns(p, TRUE, n);
    GtkWidget *pop = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    if (pop) {
        gtk_popover_popdown(GTK_POPOVER(pop));
    }
}

static void widths_menu(GtkWidget *menu, gpointer data)
{
    struct page *p = data;
    GtkWidget *box = column(NULL, 5);
    cc_menu_content(menu, box);
    caption(box, "strong", "Column widths    /    pixels at 100%% and 14 px");
    if (!p->headings || !p->table || p->directory_request) {
        caption(box, "gold", "Wait for the file list.");
        return;
    }
    for (GtkWidget *w = gtk_widget_get_first_child(p->headings); w;
         w = gtk_widget_get_next_sibling(w)) {
        GObject *btn = g_object_get_data(G_OBJECT(w), "header");
        int i = GPOINTER_TO_INT(g_object_get_data(btn, "column")) - 1;
        GtkWidget *line = row(box, 6);
        stretch(caption(line, "mono", "%s", gtk_label_get_text(button_text(GTK_WIDGET(btn)))));
        GtkWidget *spin = put(line, gtk_spin_button_new_with_range(52, 800, 1), NULL);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), p->widths[i]);
        g_object_set_data_full(G_OBJECT(spin), "heading", g_object_ref(w), g_object_unref);
        g_object_set_data(G_OBJECT(spin), "col", GINT_TO_POINTER(i));
        g_signal_connect(spin, "value-changed", G_CALLBACK(change_width), p);
        GtkWidget *fit = action(line, "Auto", "border", G_CALLBACK(columns_clicked), p);
        g_object_set_data(G_OBJECT(fit), "which", GINT_TO_POINTER(i + 1));
    }
    file_action(box, "Fit loaded rows", "Ctrl+Alt+W", "link", G_CALLBACK(columns_clicked), p);
    GtkWidget *reset =
        file_action(box, "Reset widths", "Ctrl+Alt+X", "link", G_CALLBACK(columns_clicked), p);
    g_object_set_data(G_OBJECT(reset), "reset", GINT_TO_POINTER(1));
}

void cc_columns(struct page *p, gboolean fit)
{
    if (fit) {
        set_columns(p, TRUE, -1);
        return;
    }
    GtkMenuButton *button = g_object_get_data(G_OBJECT(p->actions), "columns");
    if (button) {
        gtk_menu_button_popup(button);
    }
}

static void confirm_review(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GObject *obj = G_OBJECT(button);
    char **args = g_object_get_data(obj, "arguments");
    gboolean match = !strcmp(args[3], "--matches");
    gboolean same = !p->desk->busy && !p->desk->loading && p->table && query_ready(p) &&
                    !g_strcmp0(p->desk->snapshot, g_object_get_data(obj, "snapshot"));
    if (same && match) {
        g_auto(GStrv) selection = cc_result_scope(p);
        same = cc_whole_valid(p) && cc_whole_count(p) &&
               g_strv_equal((const char *const *)selection + 1, (const char *const *)args + 5);
    } else if (same) {
        same = cc_marks_ready(p) && g_hash_table_size(p->marks) == (g_strv_length(args) - 5) / 2;
        for (guint i = 5; same && args[i]; i += 2) {
            g_autofree char *key = mark_key(p, args[i], args[i + 1]);
            same = g_hash_table_contains(p->marks, key);
        }
    }
    if (!same) {
        message(p->desk, "Selection or project changed. Review the current marks again.");
        return;
    }
    submit(p->desk, p, changed, (const char **)args);
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
}

static void cancel_review(GtkWidget *button, gpointer data)
{
    (void)data;
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
}

void cc_review_selection(struct page *p, gboolean on)
{
    gboolean whole = cc_whole_marks(p) != NULL;
    if (!whole && !cc_marks_ready(p))
        return;
    if (!p->table || !query_ready(p) ||
        (whole ? !cc_whole_valid(p) || !cc_whole_count(p) : !g_hash_table_size(p->marks))) {
        message(p->desk,
                "Mark the paths in this tab first. Toggle reviewed affects only the focused item.");
        return;
    }
    GtkMenuButton *menu = g_object_get_data(G_OBJECT(p->actions), "selection");
    if (!menu) {
        return;
    }
    GtkWidget *box = cc_menu_get_content(GTK_WIDGET(gtk_menu_button_get_popover(menu)));
    GtkWidget *form = g_object_get_data(G_OBJECT(box), "confirmation");
    clear_box(form);
    g_autoptr(GList) paths = ordered_paths(p);
    g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup(p->desk->cli));
    g_ptr_array_add(args, g_strdup("review"));
    g_ptr_array_add(args, g_strdup(p->desk->project));
    g_ptr_array_add(args, g_strdup(whole ? "--matches" : "--batch"));
    g_ptr_array_add(args, g_strdup(on ? "on" : "off"));
    g_autofree char *count = whole ? g_strdup_printf("%" G_GUINT64_FORMAT " marked · %u excluded",
                                                     cc_whole_count(p), cc_whole_excluded(p))
                                   : mark_count(p, cc_hidden_marks(p));
    caption(form, "strong", "%s    /    %s", on ? "Mark reviewed" : "Clear review", count);
    caption(form, "sub", "Only these project decisions change. Files and placements stay intact.");
    if (whole) {
        g_auto(GStrv) selection = cc_result_scope(p);
        for (guint i = 1; selection[i]; ++i)
            g_ptr_array_add(args, g_strdup(selection[i]));
        caption(form, "sub", "All marked rows, excluding unchecked paths.");
    }
    guint display = 0;
    for (GList *node = paths; node; node = node->next) {
        g_autofree char *id = NULL;
        const char *path = mark_parts(p, node->data, &id);
        char **src = path ? lookup(p->desk, id) : NULL;
        if (!src) {
            message(p->desk, "Locate the missing catalog before changing review flags.");
            return;
        }
        if (++display <= 6) {
            g_autofree char *name = display_path(path);
            caption(form, "mono", "%s    /    %s", src[label], name);
        }
        g_ptr_array_add(args, g_steal_pointer(&id));
        g_ptr_array_add(args, g_strdup(path));
    }
    if (display > 6) {
        caption(form, "sub", "%u more. Inspect the complete list in Marked paths.", display - 6);
    }
    g_ptr_array_add(args, NULL);
    GtkWidget *controls = row(form, 6);
    GtkWidget *cancel = action(controls, "Cancel", "border", G_CALLBACK(cancel_review), p);
    GtkWidget *apply = action(controls, on ? "Confirm reviewed" : "Confirm unreviewed", "primary",
                              G_CALLBACK(confirm_review), p);
    g_object_set_data_full(G_OBJECT(apply), "arguments",
                           g_ptr_array_free(g_steal_pointer(&args), FALSE),
                           (GDestroyNotify)g_strfreev);
    g_object_set_data_full(G_OBJECT(apply), "snapshot", g_strdup(p->desk->snapshot), g_free);
    gtk_menu_button_popup(menu);
    gtk_widget_grab_focus(cancel);
}

static void request_review(GtkWidget *button, gpointer data)
{
    cc_review_selection(data, !g_object_get_data(G_OBJECT(button), "off"));
}

static void open_statistics(GtkWidget *button, gpointer data)
{
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    cc_statistics_open(data);
}

static void source_history(GtkWidget *button, gpointer data)
{
    GtkWidget *menu = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    if (menu)
        gtk_popover_popdown(GTK_POPOVER(menu));
    cc_archive_history(data);
}

static void selection_menu(struct page *p)
{
    GtkWidget *widths = put(p->actions, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(widths), "Columns");
    GtkWidget *popup = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(widths), popup);
    g_signal_connect(popup, "show", G_CALLBACK(widths_menu), p);
    g_object_set_data(G_OBJECT(p->actions), "columns", widths);
    GtkWidget *menu = put(p->actions, gtk_menu_button_new(), NULL);
    g_object_set_data(G_OBJECT(p->actions), "selection", menu);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Selection");
    GtkWidget *popover = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
    GtkWidget *items = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    cc_menu_content(popover, items);
    file_action(items, "Statistics", "Ctrl+Alt+B", "link", G_CALLBACK(open_statistics), p);
    file_action(items, "Details", "Ctrl+D", "link", G_CALLBACK(details_clicked), p);
    action(items, "Mark visible rows", "link", G_CALLBACK(mark_page), p);
    action(items, "Mark all matching results", "link", G_CALLBACK(cc_mark_matches), p);
    GtkWidget *invert = action(items, "Invert visible rows", "link", G_CALLBACK(mark_page), p);
    g_object_set_data(G_OBJECT(invert), "invert", GINT_TO_POINTER(1));
    if (p->type == search && !*p->id) {
        action(items, "Review all matching files", "link", G_CALLBACK(review_results), p);
    }
    action(items, "Clear marks", "link", G_CALLBACK(clear_marks), p);
    file_action(items, "Mark reviewed…", "review", "link", G_CALLBACK(request_review), p);
    GtkWidget *off =
        file_action(items, "Mark unreviewed…", "unreview", "link", G_CALLBACK(request_review), p);
    g_object_set_data(G_OBJECT(off), "off", GINT_TO_POINTER(1));
    GtkWidget *form = column(items, 5);
    g_object_set_data(G_OBJECT(items), "confirmation", form);
    g_signal_connect_object(popover, "closed", G_CALLBACK(clear_box), form, G_CONNECT_SWAPPED);
    file_action(items, "Review eligible tree", "Ctrl+F5", "link", G_CALLBACK(review_tree), p);
    if (p->type == files) {
        gboolean enabled = g_object_get_data(G_OBJECT(p->box), "pending-only") != NULL;
        file_action(items, "Original archive paths", "Ctrl+H", "link", G_CALLBACK(source_history),
                    p);
        GtkWidget *advance =
            put(items, gtk_check_button_new_with_label("Advance after adding"), NULL);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(advance), p->advance);
        gtk_widget_set_tooltip_text(
            advance,
            "Select the next row after adding one item. Conflicts and batches stay in place.");
        g_signal_connect(advance, "toggled", G_CALLBACK(toggle_advance), p);
        g_object_set_data(G_OBJECT(p->actions), "advance", advance);
        file_action(items, enabled ? "Show all" : "Unsecured only", "Ctrl+F", "link",
                    G_CALLBACK(toggle_pending), p);
        if (enabled)
            destination_menu(p, items);
    }
}

/* Resolve a live control on demand. A worker can replace a result panel
 * between key events, so the page does not retain child pointers here. */
static gboolean trigger_control(GtkWidget *widget, const char *role)
{
    if (g_object_get_data(G_OBJECT(widget), role) && gtk_widget_is_sensitive(widget)) {
        g_signal_emit_by_name(widget, "clicked");
        return TRUE;
    }
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child)) {
        if (trigger_control(child, role)) {
            return TRUE;
        }
    }
    return FALSE;
}

gboolean browser_key(struct page *p, guint key, GdkModifierType state)
{
    GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(p->box));
    gboolean inspector = p->type == preview || p->type == file_details;
    GdkModifierType mods = state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK);
    if (!GTK_IS_EDITABLE(focus) && !GTK_IS_TEXT_VIEW(focus)) {
        if (!inspector && !(mods & (GDK_CONTROL_MASK | GDK_ALT_MASK)) &&
            (key == GDK_KEY_asterisk || key == GDK_KEY_KP_Multiply)) {
            mark_page(NULL, p);
            return TRUE;
        }
        if (inspector && !mods && (key == GDK_KEY_bracketleft || key == GDK_KEY_bracketright)) {
            trigger_control(p->content, key == GDK_KEY_bracketleft ? "media-back" : "media-next");
            return TRUE;
        }
        if ((key == GDK_KEY_Page_Down || key == GDK_KEY_Page_Up) &&
            mods == (inspector ? (GDK_CONTROL_MASK | GDK_ALT_MASK) : GDK_CONTROL_MASK)) {
            GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
            double direction = key == GDK_KEY_Page_Down ? 1 : -1;
            gtk_adjustment_set_value(y, gtk_adjustment_get_value(y) +
                                           direction * gtk_adjustment_get_page_increment(y));
            return TRUE;
        }
    }
    if (!inspector && mods == GDK_CONTROL_MASK && (key == GDK_KEY_F3 || key == GDK_KEY_F6)) {
        if (query_ready(p)) {
            p->sort_key = key == GDK_KEY_F3 ? 1 : -3;
            cc_reorder_page(p);
        }
        return TRUE;
    }
    if (state & (GDK_ALT_MASK | GDK_SHIFT_MASK)) {
        return FALSE;
    }
    if (state & GDK_CONTROL_MASK && key == GDK_KEY_F5 && !inspector) {
        review_tree(NULL, p);
        return TRUE;
    }
    if (GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus)) {
        return FALSE;
    }
    if (state & GDK_CONTROL_MASK) {
        if (key == GDK_KEY_d && p->type != file_details) {
            details_clicked(NULL, p);
            return TRUE;
        }
        if (key == GDK_KEY_f && p->type == files) {
            toggle_pending(NULL, p);
            return TRUE;
        }
        if (gdk_keyval_to_lower(key) == GDK_KEY_x) {
            cc_hex_selected(p);
            return TRUE;
        }
        return FALSE;
    }
    if (inspector || !p->table) {
        return FALSE;
    }
    if ((key == GDK_KEY_Left || key == GDK_KEY_Right) && focus &&
        (gtk_widget_is_ancestor(focus, p->header) || gtk_widget_is_ancestor(focus, p->actions) ||
         (p->headings && gtk_widget_is_ancestor(focus, p->headings)) ||
         gtk_widget_is_ancestor(focus, p->review))) {
        return FALSE;
    }
    if (p->type == files && (key == GDK_KEY_BackSpace || key == GDK_KEY_Left) && *p->path) {
        g_autofree char *parent = g_path_get_dirname(p->path);
        const char *path = !strcmp(parent, ".") ? "" : parent;
        struct folder_visit *prior =
            p->back->len ? g_ptr_array_index(p->back, p->back->len - 1) : NULL;
        if (prior && !strcmp(prior->path, path)) {
            history(p, FALSE);
        } else {
            g_ptr_array_add(p->back, current_folder(p));
            g_ptr_array_set_size(p->forward, 0);
            replace(&p->selection, p->path);
            replace(&p->selection_id, p->id);
            replace(&p->path, path);
            replace(&p->folder_filter, "");
            p->offset = 0;
            render(p);
        }
        return TRUE;
    }
    GtkWidget *item = file_row(p, -1);
    guint64 *count = g_object_get_data(G_OBJECT(p->box), "result-count");
    if (!count || !*count) {
        return FALSE;
    }
    gboolean in_table = focus && gtk_widget_is_ancestor(focus, p->table);
    if ((key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_space) && focus &&
        !in_table && (GTK_IS_BUTTON(focus) || GTK_IS_MENU_BUTTON(focus))) {
        return FALSE;
    }
    if (item && (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_Right ||
                 key == GDK_KEY_space || key == GDK_KEY_Insert) &&
        !selection_ready(p))
        return TRUE;
    if ((key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_Right) && item) {
        GtkWidget *b = g_object_get_data(G_OBJECT(item), "name-button");
        if (g_object_get_data(G_OBJECT(b), "folder")) {
            navigate(b, p);
        } else if (key != GDK_KEY_Right) {
            preview_selected(p);
        }
        return TRUE;
    }
    GtkWidget *anchor = item;
    if (!anchor && p->table) {
        anchor = gtk_widget_get_first_child(p->table);
        while (anchor && !cc_row_visible(anchor))
            anchor = gtk_widget_get_next_sibling(anchor);
        if (!anchor && key != GDK_KEY_Home && key != GDK_KEY_End)
            return FALSE;
    }
    guint64 pos = p->offset;
    for (GtkWidget *w = anchor; w && gtk_widget_get_prev_sibling(w);
         w = gtk_widget_get_prev_sibling(w)) {
        ++pos;
    }
    guint64 last = *count - 1, target = pos;
    switch (key) {
    case GDK_KEY_Insert:
    case GDK_KEY_space: {
        if (!item) {
            focus_result(p, (int)(pos - p->offset));
            item = file_row(p, -1);
        }
        GtkCheckButton *check = item ? g_object_get_data(G_OBJECT(item), "mark-check") : NULL;
        if (check) {
            gtk_check_button_set_active(check, !gtk_check_button_get_active(check));
        }
        if (key == GDK_KEY_space) {
            return TRUE;
        }
        target = MIN(last, pos + 1);
        break;
    }
    case GDK_KEY_Up:
        target = item && pos ? pos - 1 : pos;
        break;
    case GDK_KEY_Down:
        target = item ? MIN(last, pos + 1) : pos;
        break;
    case GDK_KEY_Home:
        target = 0;
        break;
    case GDK_KEY_End:
        target = last;
        break;
    case GDK_KEY_Page_Down:
        target = MIN(last, pos + cc_screen_rows(p));
        break;
    case GDK_KEY_Page_Up:
        target = pos - MIN(pos, cc_screen_rows(p));
        break;
    default:
        return FALSE;
    }
    if (target >= p->offset && target - p->offset < G_MAXINT && file_row(p, target - p->offset)) {
        focus_result(p, target - p->offset);
    } else {
        p->offset = target - target % CC_FILE_BATCH;
        replace(&p->selection, NULL);
        g_object_set_data(G_OBJECT(p->header), "keyboard-scroll", GINT_TO_POINTER(1));
        render(p);
        g_object_set_data(G_OBJECT(p->header), "keyboard-scroll", NULL);
        /* The header outlives each request. Keep the target with the
         * current listing so a new filter cannot inherit its row number. */
        if (p->entry) {
            g_object_set_data(G_OBJECT(p->entry), "keyboard-target",
                              GUINT_TO_POINTER((guint)(target - p->offset) + 1));
        }
    }
    return TRUE;
}

/* Source ordinals belong only to this page of this catalog snapshot. Never
 * turn a badge into a persistent source identifier or a transfer input. */
static void source_labels(struct page *p, GtkWidget *cell, guint index, guint64 expected,
                          gboolean partial)
{
    GArray *list = g_object_get_data(G_OBJECT(p->box), "source-rows");
    if (!expected || !list || index >= list->len) {
        return;
    }
    const struct cc_row_sources *slots = &g_array_index(list, struct cc_row_sources, index);
    if (slots->count != MIN(expected, CC_ROW_SOURCES)) {
        return;
    }
    g_autoptr(GString) text = g_string_new(gtk_label_get_text(GTK_LABEL(cell)));
    g_autoptr(GString) tip = g_string_new(partial ? "Available sources" : "Matching sources");
    guint limit = p->type == files || p->type == search ? 3 : CC_ROW_SOURCES;
    for (guint i = 0; i < slots->count; ++i) {
        guint slot = slots->index[i];
        if (slot >= p->desk->sources->len) {
            return;
        }
        char **s = g_ptr_array_index(p->desk->sources, slot);
        g_autofree char *code =
            slot < 26 ? g_strdup_printf("%c", 'A' + slot) : g_strdup_printf("%u", slot + 1);
        if (i < limit) {
            g_string_append_printf(text, "%s%s", i ? " " : "   ", code);
        }
        g_autofree char *name = display_path(s[label]);
        const char *status = *s[root] ? "Online" : "Offline";
        const char *reason = connection_label(s);
        g_string_append_printf(tip, "\n%s    %s    /    %s", code, name, status);
        if (strcmp(status, reason))
            g_string_append_printf(tip, "    /    %s", reason);
    }
    if (expected > limit) {
        g_string_append(text, "…");
    }
    if (expected > slots->count) {
        g_string_append(tip, "\nSee Details for all sources");
    }
    gtk_label_set_text(GTK_LABEL(cell), text->str);
    cc_initial_tooltip(cell, tip->str);
}

/* Keep the applied scope readable even after editing a field without
 * pressing Enter. Results and controls may refer to different text. */
static void result_scope(struct page *p, gboolean no_rows)
{
    struct desk *d = p->desk;
    if (p->type == files)
        return;
    if (*p->id) {
        if (g_str_has_prefix(p->path, "@groups:")) {
            g_auto(GStrv) parts = g_strsplit(p->path, ":", -1);
            guint count = g_strv_length(parts) - 3;
            caption(p->content, "sub",
                    "Path and source counts reflect %u selected %s    /    Project · %u", count,
                    count == 1 ? "catalog" : "catalogs", d->sources->len);
            if (no_rows)
                caption(p->content, "sub", "No verified groups match this comparison filter.");
        } else {
            caption(p->content, "sub",
                    "Path and source counts reflect all available project catalogs.");
            if (no_rows)
                caption(p->content, "sub", "%s",
                        *p->path
                            ? "No verified overlap between these sources."
                            : "No verified groups unique to this source remain outside the plan.");
        }
        return;
    }
    if (*p->path) {
        GtkWidget *scope =
            caption(p->content, "sub", "All catalogs    /    Applied    %s", p->path);
        gtk_label_set_selectable(GTK_LABEL(scope), TRUE);
        if (no_rows)
            caption(p->content, "sub",
                    "No matches in the available catalogs. Edit the search and press Enter.");
    } else if (no_rows) {
        caption(p->content, "sub",
                "No verified nonempty content in the available project catalogs.");
    }
}

static void follow_marks(struct page *p)
{
    if (!cc_whole_marks(p) && !g_hash_table_size(p->marks))
        return;
    GtkNotebook *book = GTK_NOTEBOOK(p->desk->books[p->desk->active]);
    int index = gtk_notebook_get_current_page(book);
    if (index >= 0 && gtk_notebook_get_nth_page(book, index) == p->box) {
        cc_usage_follow(p);
        cc_statistics_follow(p);
    }
}

/* The adjustment changes before GTK has allocated the rows at the new
 * position. Coalesce wheel, scrollbar, resize and row-recycling events.
 * The first marked key and count identify a contiguous slice of the
 * current marks, even when a scroll replaces one mark with another. */
static void marks_painted(GdkFrameClock *clock, GtkWidget *list)
{
    guint signal = g_signal_lookup("after-paint", GDK_TYPE_FRAME_CLOCK);
    g_signal_handlers_disconnect_matched(clock, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_DATA,
                                         signal, 0, NULL, NULL, list);
    if (!gtk_widget_get_mapped(list))
        return;
    struct page *p = g_object_get_data(G_OBJECT(list), "marks-owner");
    gboolean whole = cc_whole_marks(p) != NULL;
    if (p->table != list || (!whole && !g_hash_table_size(p->marks)) ||
        g_object_get_data(G_OBJECT(p->review), "all-files"))
        return;
    const char *first = NULL;
    guint visible = visible_count(p, whole, &first);
    if (visible == GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(list), "visible-marks")) &&
        !g_strcmp0(first, g_object_get_data(G_OBJECT(list), "first-mark")))
        return;
    mark_summary(p);
    if (!whole && !cc_include_hidden(p))
        follow_marks(p);
}

static void watch_marks(GtkWidget *list)
{
    if (!gtk_widget_get_mapped(list))
        return;
    struct page *p = g_object_get_data(G_OBJECT(list), "marks-owner");
    if (!cc_whole_marks(p) && !g_hash_table_size(p->marks))
        return;
    GdkFrameClock *clock = gtk_widget_get_frame_clock(list);
    guint signal = g_signal_lookup("after-paint", GDK_TYPE_FRAME_CLOCK);
    if (clock && !g_signal_handler_find(clock, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_DATA, signal, 0,
                                        NULL, NULL, list)) {
        g_signal_connect_object(clock, "after-paint", G_CALLBACK(marks_painted), list, 0);
        gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_AFTER_PAINT);
    }
}

static void list_marks(struct page *p)
{
    GtkWidget *list = p->table;
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    g_object_set_data(G_OBJECT(list), "marks-owner", p);
    g_signal_connect_object(y, "value-changed", G_CALLBACK(watch_marks), list, G_CONNECT_SWAPPED);
    g_signal_connect_object(y, "changed", G_CALLBACK(watch_marks), list, G_CONNECT_SWAPPED);
    g_signal_connect(list, "map", G_CALLBACK(watch_marks), NULL);
    mark_state(p);
    follow_marks(p);
    watch_marks(list);
}

/* GtkButton normally consumes Enter as a single click. Only intercept
 * names, leaving checkboxes, status actions and text editors to GTK. */
static gboolean activate_name(GtkEventControllerKey *keys, guint key, guint code,
                              GdkModifierType state, gpointer data)
{
    (void)code;
    if ((key != GDK_KEY_Return && key != GDK_KEY_KP_Enter) ||
        (state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK)))
        return FALSE;
    GtkWidget *table = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(table));
    if (!focus || !g_object_get_data(G_OBJECT(focus), "uuid") ||
        !g_object_get_data(G_OBJECT(focus), "path"))
        return FALSE;
    GtkWidget *item = gtk_widget_get_parent(gtk_widget_get_parent(focus));
    if (g_object_get_data(G_OBJECT(item), "name-button") != focus)
        return FALSE;
    struct page *p = data;
    if (!cc_row_visible(item)) {
        message(p->desk, "Focus a visible file or folder first");
        return TRUE;
    }
    if (!gtk_widget_has_css_class(item, "selected"))
        picked(focus, p);
    return browser_key(p, key, state);
}

static GtkWidget *file_lines(struct desk *d, struct page *p, const struct cc_listing *page,
                             GtkWidget *list, gboolean lower_bound)
{
    guint n = 0;
    GtkWidget *selected_button = NULL;
    GtkSizeGroup **widths = g_object_get_data(G_OBJECT(p->headings), "file-columns");
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_listing_item *entry = &page->items[i];
        gboolean is_find = p->type == search;
        n++;
        const char *path = entry->path;
        const char *id = entry->uuid;
        char **s = lookup(d, id);
        if (!s)
            continue;
        gboolean folder = entry->kind == CC_DIR;
        GtkWidget *line_box = row(list, 8);
        GtkWidget *name_box = stretch(row(line_box, 4));
        g_autofree char *basename = is_find ? g_strdup(path) : g_path_get_basename(path);
        g_autofree char *name = display_path(basename);
        g_autofree char *bytes = g_format_size_full(entry->key.size, G_FORMAT_SIZE_IEC_UNITS);
        {
            if (entry->reviewed || entry->rejected) {
                gboolean rejected = entry->rejected;
                caption(name_box, rejected ? "gold" : "mint", "%s",
                        rejected ? "Rejected" : "Reviewed");
            }
            GtkWidget *check = put(name_box, gtk_check_button_new(), NULL);
            char *key = mark_key(p, id, path);
            g_object_set_data_full(G_OBJECT(check), "path", key, g_free);
            g_object_set_data(G_OBJECT(line_box), "mark-check", check);
            gtk_check_button_set_active(GTK_CHECK_BUTTON(check),
                                        cc_whole_marks(p) ? cc_whole_active(p, key)
                                                          : g_hash_table_contains(p->marks, key));
            g_autofree char *mark_text = g_strdup_printf("Mark for batch review    %s", name);
            cc_control_name(check, mark_text);
            g_signal_connect(check, "toggled", G_CALLBACK(mark_toggled), p);
        }
        if (folder) {
            GtkWidget *open =
                icon_action(name_box, "go-next-symbolic", "gold", G_CALLBACK(navigate), p);
            g_object_set_data_full(G_OBJECT(open), "uuid", g_strdup(id), g_free);
            g_object_set_data_full(G_OBJECT(open), "path", g_strdup(path), g_free);
            g_autofree char *open_text = g_strdup_printf("Open folder    %s", name);
            cc_control_name(open, open_text);
        }
        GtkWidget *b =
            stretch(action(name_box, name, folder ? "gold" : "mono", G_CALLBACK(picked), p));
        cc_file_button_icon(b, path, folder);
        g_object_set_data_full(G_OBJECT(b), "uuid", g_strdup(id), g_free);
        g_object_set_data_full(G_OBJECT(b), "path", g_strdup(path), g_free);
        g_object_set_data(G_OBJECT(b), "folder", GINT_TO_POINTER(folder));
        g_object_set_data(G_OBJECT(line_box), "name-button", b);
        cc_row_context(line_box, p);
        GtkGesture *twice_click = gtk_gesture_click_new();
        gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(twice_click),
                                                   GTK_PHASE_CAPTURE);
        g_signal_connect(twice_click, "pressed", G_CALLBACK(twice), p);
        gtk_widget_add_controller(b, GTK_EVENT_CONTROLLER(twice_click));
        struct list_row *item = g_new0(struct list_row, 1);
        g_object_set_data_full(G_OBJECT(line_box), "row", item, free_row);
        item->path = g_strdup(path);
        g_object_set_data(G_OBJECT(line_box), "mark-path", item->path);
        item->source = g_strdup(id);
        g_object_set_data(G_OBJECT(line_box), "mark-source", item->source);
        gboolean empty = entry->key.size == 0;
        item->cells[0] = name_box;
        if (is_find)
            item->cells[1] = caption(line_box, "link", "%s", s[label]);
        item->cells[2] = caption(line_box, "mono", "%s", folder ? "Folder" : bytes);
        {
            gboolean valid = entry->verified && !folder;
            gboolean partial = is_find ? lower_bound : page->partial;
            const char *prefix = partial && valid ? "≥ " : "";
            char paths[24], sources[24];
            g_snprintf(paths, sizeof(paths), "%" G_GUINT64_FORMAT, (guint64)entry->paths);
            g_snprintf(sources, sizeof(sources), "%" G_GUINT64_FORMAT, (guint64)entry->sources);
            item->cells[3] =
                caption(line_box, partial ? "gold" : "link", "%s%s", prefix, valid ? paths : "—");
            item->cells[4] =
                caption(line_box, partial ? "gold" : "link", "%s%s", prefix, valid ? sources : "—");
            if (valid)
                source_labels(p, item->cells[4], n - 1, entry->sources, partial);
            gboolean planned = entry->planned;
            item->cells[5] = caption(line_box, planned ? "mint" : "sub", "%s",
                                     planned           ? "Planned"
                                     : valid || folder ? "Outside"
                                                       : "—");
        }
        /* Column IDs persist across layouts. GTK displays the insertion order,
         * which places the Files date before Status and the Find date after it. */
        if (!is_find) {
            item->dates[0] = entry->modified;
            item->dates[1] = entry->created;
            g_autofree char *stamp =
                date_text(item->dates[!!p->show_created], p->show_created, FALSE);
            item->cells[1] = caption(line_box, "mono", "%s", stamp);
        }
        item->cells[6] =
            cc_file_status(p, line_box, entry->kind, entry->verified, empty, entry->incomplete);
        if (is_find) {
            g_autofree char *modified = date_text(entry->modified, FALSE, FALSE);
            item->cells[7] = caption(line_box, "mono", "%s", modified);
            g_autofree char *stamp = date_text(entry->modified, FALSE, TRUE);
            g_autofree char *tip =
                g_strdup_printf("%s    /    %s\nModified    %s", s[label], name, stamp);
            cc_initial_tooltip(b, tip);
            cc_initial_tooltip(item->cells[7], tip);
        } else
            item->cells[7] = caption(line_box, "mono", "%04o", entry->mode & 07777);
        for (int j = 0; j < file_column_count; j++) {
            if (item->cells[j]) {
                gtk_widget_set_size_request(item->cells[j], column_pixels(p, j), -1);
                if (j)
                    gtk_label_set_max_width_chars(GTK_LABEL(item->cells[j]), 1);
                gtk_size_group_add_widget(widths[j], item->cells[j]);
            }
        }
        if (!is_find) {
            g_autofree char *modified = date_text(entry->modified, FALSE, TRUE);
            g_autofree char *created = date_text(entry->created, TRUE, TRUE);
            char hash[129] = "Unavailable";
            if (entry->verified)
                cc_hex(entry->key.sha512, 64, hash);
            g_autofree char *details =
                g_strdup_printf("%s\n%" G_GUINT64_FORMAT " %s on %" G_GUINT64_FORMAT " %s    ·    "
                                "%" G_GUINT64_FORMAT " %s\nModified    %s\nCreated     %s\n"
                                "Mode    %04o    ·    UID    %u    ·    GID    %u\n"
                                "Extended metadata    %s\nSHA-512    %.64s%s%s",
                                name, (guint64)entry->paths, entry->paths == 1 ? "path" : "paths",
                                (guint64)entry->sources, entry->sources == 1 ? "source" : "sources",
                                (guint64)entry->key.size, entry->key.size == 1 ? "byte" : "bytes",
                                modified, created, entry->mode & 07777, entry->uid, entry->gid,
                                entry->incomplete ? "partial" : "complete", hash,
                                entry->verified ? "\n" : "", entry->verified ? hash + 64 : "");
            cc_initial_tooltip(b, details);
            cc_initial_tooltip(item->cells[1], details);
            cc_initial_tooltip(item->cells[7], details);
        }
        if (!folder && !empty && entry->paths > 1)
            g_signal_connect(b, "query-tooltip", G_CALLBACK(request_hint), d);
        g_signal_connect(b, "query-tooltip", G_CALLBACK(compact_hint), p);
        g_signal_connect(item->cells[1], "query-tooltip", G_CALLBACK(compact_hint), p);
        g_signal_connect(item->cells[4], "query-tooltip", G_CALLBACK(compact_hint), p);
        g_signal_connect(item->cells[7], "query-tooltip", G_CALLBACK(compact_hint), p);
        if (!g_strcmp0(p->selection, path) && !g_strcmp0(id, p->selection_id)) {
            selected_button = b;
            gtk_widget_add_css_class(line_box, "selected");
            g_autofree char *dest = project_path(d->dest, path);
            if (list == p->table && !g_hash_table_size(p->marks) && g_utf8_validate(dest, -1, NULL))
                gtk_editable_set_text(GTK_EDITABLE(p->entry), dest);
        }
    }
    return selected_button;
}

static void more_files(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_listing *page = g_object_get_data(G_OBJECT(p->box), "listing-page");
    guint64 *matches = g_object_get_data(G_OBJECT(p->box), "result-count");
    if (error || !page || !page->ready || !matches || *matches != page->matches) {
        cc_rows_error(p, error);
        return;
    }
    GtkWidget *list = column(NULL, 0);
    file_lines(d, p, page, list, page->partial || (d->unavailable && !*p->id && !*p->path));
    cc_rows_merge(p, list, page->offset, page->length);
    watch_marks(p->table);
}

static void listing(struct desk *d, struct page *p, char **lines, const char *error)
{
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    cc_column_strip(p->scroller, NULL, 0);
    p->table = p->headings = NULL;
    g_object_set_data(G_OBJECT(p->header), "rows-window", NULL);
    clear_box(p->content);
    if (error) {
        caption(p->content, "gold", "%s", error);
        if (p->type == files)
            caption(p->content, "sub", "Reopen this folder to load it again.");
        return;
    }
    (void)lines;
    const struct cc_listing *page = g_object_get_data(G_OBJECT(p->box), "listing-page");
    if (!page || !page->ready) {
        caption(p->content, "gold", "Unable to load result totals. Refresh this tab.");
        return;
    }
    guint64 matches = page->matches;
    guint64 total = page->total;
    p->offset = page->offset;
    guint target_index =
        GPOINTER_TO_UINT(g_object_steal_data(G_OBJECT(p->entry), "keyboard-target"));
    guint64 *result_count = g_new(guint64, 1);
    *result_count = matches;
    g_object_set_data_full(G_OBJECT(p->box), "result-count", result_count, g_free);
    if (p->type == files)
        unsecured_status(p, page);
    GtkWidget *selected_button = NULL;
    gboolean lower_bound =
        page->partial ||
        (d->unavailable && (p->type == files || (p->type == search && !*p->id && !*p->path)));
    if (lower_bound)
        caption(p->content, "gold",
                "Partial coverage. Counts include only the available catalogs.");
    result_scope(p, matches == 0);
    p->headings = row(NULL, 8);
    gtk_widget_add_css_class(p->headings, "column-head");
    /* A request alone cannot make a cell narrower than its icons or grip.
     * Each heading keeps its size group alive for the mounted rows. */
    g_object_set_data_full(G_OBJECT(p->headings), "file-columns",
                           g_new0(GtkSizeGroup *, file_column_count), g_free);
    heading(p, 0, "NAME", 160);
    if (p->type == search)
        heading(p, 1, "SOURCE", 120);
    heading(p, 2, "SIZE", 90);
    heading(p, 3, "PATHS", 74);
    heading(p, 4, "SOURCES", 90);
    heading(p, 5, "PLAN", 76);
    if (p->type == search) {
        heading(p, 6, "STATUS", 116);
        heading(p, 7, "MODIFIED", 156);
    }
    if (p->type == files) {
        heading(p, 1, p->show_created ? "CREATED" : "MODIFIED", 156);
        heading(p, 6, "STATUS", 116);
        heading(p, 7, "MODE", 74);
    }
    cc_column_strip(p->scroller, p->headings, 14);
    guint n = page->length;
    /* Build the bounded page off the widget tree. Rooting every cell during
     * insertion triggers style, focus and size work for incomplete rows. */
    GtkWidget *list = p->table = column(NULL, 0);
    gtk_widget_add_css_class(list, "file-rows");
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(activate_name), p);
    gtk_widget_add_controller(list, keys);
    selected_button = file_lines(d, p, page, list, lower_bound);
    if (!selected_button) {
        replace(&p->selection, NULL);
        replace(&p->selection_id, NULL);
    }
    cc_rows_start(p, list, matches, n, more_files);
    if (g_object_steal_data(G_OBJECT(p->entry), "focus-after-sort") && selected_button &&
        can_focus_result(p)) {
        gtk_widget_grab_focus(selected_button);
    }
    guint advance = GPOINTER_TO_UINT(g_object_steal_data(G_OBJECT(p->entry), "advance-target"));
    if (target_index && can_focus_result(p)) {
        focus_result(p, target_index - 1);
    } else if (advance && p->advance && can_focus_result(p)) {
        focus_result(p, advance - 1);
    }
    if (p->type == files) {
        if (!n) {
            gboolean eligible = g_object_get_data(G_OBJECT(p->box), "pending-only") != NULL;
            const char *reason =
                eligible ? "No matching eligible entries in Unsecured only. Choose Show all "
                           "in Selection to include all statuses."
                : *folder_filter(p)
                    ? "No names match in this folder. Clear the filter to see all entries."
                    : "This folder is empty.";
            caption(list, "sub", "%s", reason);
        }
        folder_count(p, matches, total);
        list_marks(p);
        struct scroll_target *target = g_object_steal_data(G_OBJECT(p->header), "restore-scroll");
        if (target && cc_rows_restore(list, target->y))
            g_free(target);
        else if (target)
            gtk_widget_add_tick_callback(list, restore_scroll, target, g_free);
        return;
    }
    if (!n && matches)
        caption(list, "sub", "No results remain. Refresh the search.");
    folder_count(p, matches, total);
    list_marks(p);
}

void cc_decode_file(struct desk *d, struct page *p, gboolean open_external)
{
    /* Archive revalidation replaces the panel. Keep its page and controls
     * independent of the desktop's ability to launch another application. */
    cc_load_preview(d, p, NULL, NULL);
    if (open_external)
        open_live(d, p, NULL, NULL);
}

static void switch_preview(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_hex_selected(data);
}

static void hex_jump(GtkEditable *entry, gpointer data)
{
    struct page *p = data;
    const char *value = gtk_editable_get_text(entry);
    int base = g_str_has_prefix(value, "0x") ? 16 : 10;
    guint64 n;
    if (!g_ascii_string_to_unsigned(value + (base == 16 ? 2 : 0), base, 0, G_MAXINT64, &n, NULL)) {
        message(p->desk, "Enter a byte offset in decimal or 0x hexadecimal");
        return;
    }
    p->byte_offset = n;
    render(p);
}

static void read_hex(struct page *query, GtkWidget *list, guint64 block);

static void hex_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *panel = g_object_get_data(G_OBJECT(p->box), "preview-panel");
    GtkWidget *body = g_object_get_data(G_OBJECT(panel), "hex-body");
    GtkWidget *list = g_object_get_data(G_OBJECT(panel), "hex-list");
    if (!body) {
        clear_box(panel);
        GtkWidget *bar = row(panel, 4);
        caption(bar, "sub", "Jump to byte");
        g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->byte_offset);
        GtkWidget *field = input(bar, "Byte offset", offset);
        gtk_widget_set_tooltip_text(field,
                                    "Byte offset in decimal or 0x hexadecimal. Press Enter to jump.");
        g_signal_connect(field, "activate", G_CALLBACK(hex_jump), p);
        body = column(NULL, 0);
        GtkWidget *frame = scroll(panel, body);
        gtk_widget_set_size_request(frame, 420, 325);
        gtk_widget_set_vexpand(frame, FALSE);
        g_object_set_data(G_OBJECT(panel), "hex-body", body);
    }
    const struct cc_inspection *reply = d->inspection_reply;
    if (error || !reply || !reply->range) {
        const char *why = error ? error : "Cannot read this range.";
        if (list)
            cc_rows_problem(list, why);
        caption(panel, "gold", "%s", why);
        return;
    }
    guint64 size = reply->size, start = reply->offset;
    size_t count = reply->count;
    if (p->byte_offset && p->byte_offset >= size) {
        const char *why = "Offset outside the current file. Enter another offset.";
        if (list)
            cc_rows_problem(list, why);
        caption(panel, "gold", "%s", why);
        return;
    }
    if (!list) {
        caption(body, reply->changed ? "gold" : "sub",
                "Live bytes    /    %" G_GUINT64_FORMAT " bytes    ·    %s", size,
                reply->changed ? "Attributes differ from catalog" : "Content not reverified");
        struct stat *observed = g_new(struct stat, 1);
        *observed = reply->observation;
        g_object_set_data_full(G_OBJECT(body), "observed", observed, g_free);
#ifdef G_OS_UNIX
    } else if (!cc_stat_unchanged(g_object_get_data(G_OBJECT(body), "observed"),
                                  &reply->observation)) {
        cc_rows_problem(list, "File changed. Refresh the preview.");
        caption(panel, "gold", "File changed. Refresh the preview.");
        return;
#endif
    }
    guint highlight = 0;
    g_autoptr(GString) dump = g_string_new(NULL);
    for (size_t i = 0; i < count; i += 16) {
        char ascii[17] = {0};
        g_string_append_printf(dump, "%s%08" G_GINT64_MODIFIER "x  ", i ? "\n" : "",
                               start + i);
        for (size_t j = 0; j < 16; ++j) {
            if (j == 8)
                g_string_append_c(dump, ' ');
            if (i + j >= count) {
                g_string_append(dump, "   ");
                continue;
            }
            if (p->byte_offset && start + i + j == p->byte_offset)
                highlight = (guint)dump->len;
            unsigned byte = reply->bytes[i + j];
            ascii[j] = byte >= 32 && byte < 127 ? (char)byte : '.';
            g_string_append_printf(dump, "%02x ", byte);
        }
        g_string_append_printf(dump, " %s", ascii);
    }
    GtkWidget *batch = column(NULL, 0);
    GtkWidget *bytes = caption(batch, "mono", "%s", count ? dump->str : "Empty file");
    gtk_label_set_selectable(GTK_LABEL(bytes), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(bytes), PANGO_ELLIPSIZE_NONE);
    gtk_widget_set_tooltip_text(bytes, NULL);
    if (highlight) {
        g_autoptr(PangoAttrList) attrs = pango_attr_list_new();
        PangoAttribute *mark = pango_attr_weight_new(PANGO_WEIGHT_ULTRABOLD);
        mark->start_index = highlight;
        mark->end_index = highlight + 2;
        pango_attr_list_insert(attrs, mark);
        gtk_label_set_attributes(GTK_LABEL(bytes), attrs);
    }
    if (list) {
        cc_rows_update(list, batch, start / CC_HEX_BYTES, 1);
    } else {
        g_object_set_data(G_OBJECT(panel), "hex-list", batch);
        struct page *query = g_object_get_data(G_OBJECT(panel), "preview-query");
        cc_rows_hex(query, body, batch, size, read_hex);
    }
}

/* Archive checks, known locations and the viewer can all read concurrently.
 * The worker tracks the panel separately. A replacement or closed panel
 * must never deliver its bytes to the new selection. */
static void live_ready(struct desk *d, struct page *query, char **lines, const char *error)
{
    if (!gtk_widget_get_root(query->box)) {
        return;
    }
    struct page *p = g_object_get_data(G_OBJECT(query->box), "owner");
    if (!p || g_object_get_data(G_OBJECT(p->box), "preview-panel") != query->box) {
        return;
    }
    if (p->hex_view) {
        hex_ready(d, p, lines, error);
    } else {
        cc_load_preview(d, p, lines, error);
    }
}

static void read_hex(struct page *query, GtkWidget *list, guint64 block)
{
    (void)list;
    struct page *p = g_object_get_data(G_OBJECT(query->box), "owner");
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, block * CC_HEX_BYTES);
    request(p->desk, query, live_ready, "hex", p->desk->project, p->path, p->selection, start, NULL);
}

static void inspect_original(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    replace(&p->path, g_object_get_data(G_OBJECT(button), "uuid"));
    replace(&p->selection, g_object_get_data(G_OBJECT(button), "path"));
    p->byte_offset = 0;
    p->media_position = 0;
    p->pinned = TRUE;
    render(p);
}

static void catalog_details(struct page *p, GtkWidget *paths, const struct cc_inspection *info)
{
    const struct cc_entry *file = &info->file;
    g_autofree char *size = g_format_size_full(file->key.size, G_FORMAT_SIZE_IEC_UNITS);
    g_autofree char *modified = date_text(file->mtime_ns, FALSE, FALSE);
    if (info->partial)
        caption(paths, "gold", "Missing catalogs. Locations are a lower bound.");
    if (file->verified && file->key.size) {
        caption(paths, "strong", "%s    ·    %s    ·    %" G_GUINT64_FORMAT " %s on %"
                G_GUINT64_FORMAT " %s    ·    %s", cc_format_name(file->format_hint), size,
                (guint64)info->paths, info->paths == 1 ? "path" : "paths",
                (guint64)info->sources, info->sources == 1 ? "source" : "sources",
                info->planned ? "Planned" : "Outside plan");
        GtkWidget *badges = caption(paths, "link", "Sources");
        source_labels(p, badges, 0, info->sources, info->partial);
    } else {
        const char *entry_kind = file->kind == CC_FILE ? "file"
                                 : file->kind == CC_DIR ? "dir"
                                 : file->kind == CC_LINK ? "link"
                                                         : "special";
        caption(paths, "strong", "%s    ·    %s    ·    %s", entry_kind, size,
                file->verified ? "Empty file" : "No verified content");
    }
    cc_file_checksum(paths, info, FALSE);
    GtkWidget *details = put(paths, gtk_expander_new(NULL), NULL);
    g_autofree char *summary =
        g_strdup_printf("Indexed metadata    /    %s    ·    Modified %s",
                        file->meta_flags & CC_META_INCOMPLETE ? "partial" : "complete", modified);
    gtk_expander_set_label_widget(GTK_EXPANDER(details), caption(NULL, NULL, "%s", summary));
    gtk_expander_set_expanded(GTK_EXPANDER(details), p->type == file_details);
    GtkWidget *fields = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_expander_set_child(GTK_EXPANDER(details), fields);
    const char *names[] = {"Modified", "Created", "Accessed", "Metadata changed"};
    const gint64 times[] = {file->mtime_ns, file->btime_ns, file->atime_ns, file->ctime_ns};
    for (guint i = 0; i < G_N_ELEMENTS(times); ++i) {
        g_autofree char *value = date_text(times[i], i == 1, TRUE);
        cc_evidence_text(caption(fields, "mono", "%s    %s", names[i], value));
    }
    cc_evidence_text(caption(fields, "mono", "Mode %04o    UID %u    GID %u    ·    %s owner",
                             file->mode & 07777, file->uid, file->gid,
                             file->meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric"));
    cc_evidence_text(caption(fields, "sub",
                             "%" G_GUINT64_FORMAT " bytes    ·    Extended metadata    %zu bytes",
                             (guint64)file->key.size, info->attribute_bytes));
    if (file->verified && !info->planned && !info->partial) {
        g_autofree char *dest = project_path(p->desk->dest, p->selection);
        p->entry =
            input(p->actions, "Relative output path", g_utf8_validate(dest, -1, NULL) ? dest : "");
        GtkWidget *add =
            action(p->actions, "Add this original to plan", "primary", G_CALLBACK(add_clicked), p);
        gtk_widget_set_tooltip_text(add,
                                    "Use this path's metadata and the output name shown here.");
    }
}

static char *display_field(const uint8_t *bytes, size_t count)
{
    /* A field may contain arbitrary bytes, including embedded zeroes. */
    g_autoptr(GString) result = g_string_new(NULL);
    for (size_t i = 0; i < count;) {
        const uint8_t *end = memchr(bytes + i, 0, count - i);
        size_t next = end ? (size_t)(end - bytes) : count;
        g_autofree char *part = g_strndup((const char *)bytes + i, next - i);
        g_autofree char *safe = cc_display_path(part);
        g_string_append(result, safe);
        if (end)
            g_string_append(result, "\\x00");
        i = next + 1;
    }
    return g_string_free(g_steal_pointer(&result), FALSE);
}

static void observation_row(GtkWidget *list, const char *name, const char *value, gboolean warning)
{
    cc_evidence_text(caption(list, warning ? "gold" : "mono", "%s    %s", name, value));
}

static void observation_details(GtkWidget *paths, const struct cc_inspection *info,
                                gboolean expanded, gboolean embedded)
{
    const struct cc_entry *file = &info->file;
    if (embedded && file->kind != CC_FILE)
        return;
    GtkWidget *list = column(NULL, 4);
    gboolean warning;
    if (embedded) {
        warning = (file->meta_flags & CC_META_HEADER_PARTIAL) != 0;
        observation_row(list, "Coverage", info->header_scope, warning);
    } else {
        warning = (file->kind == CC_FILE && !file->verified) || *info->attribute_problem;
        if (file->kind == CC_FILE && !file->verified)
            observation_row(list, "File read", info->read_problem, TRUE);
        if (*info->attribute_problem)
            observation_row(list, "Attributes", info->attribute_problem, TRUE);
        if (!file->btime_ns)
            observation_row(list, "Creation time", "No nonzero value recorded.", FALSE);
        if (file->kind == CC_SPECIAL || file->kind == CC_LINK)
            observation_row(list, "Scope", "Descriptive metadata only. Entry not followed.", FALSE);
    }
    size_t count = embedded ? info->embedded : info->attributes;
    for (size_t i = 0; i < count; ++i) {
        const struct cc_field *field = info->fields + (embedded ? info->attributes : 0) + i;
        g_autofree char *name = field->name_size ? display_field(field->name, field->name_size)
                                                 : g_strdup("Link target");
        gboolean binary = field->type == CC_BINARY;
        gboolean omitted = !embedded && field->size > (binary ? 256u : 4096u);
        g_autofree char *value = binary || omitted
            ? g_strdup_printf("%zu bytes%s", field->size, omitted ? " in catalog" : "")
            : display_field(field->data, field->size);
        observation_row(list, name, value, field->type == CC_UNAVAILABLE);
        if (binary && !omitted && field->size) {
            g_autofree char *bytes = g_malloc(2 * field->size + 1);
            cc_hex(field->data, field->size, bytes);
            GtkWidget *toggle = put(list, gtk_expander_new("Show original bytes"), NULL);
            GtkWidget *hex = caption(NULL, "mono", "%s", bytes);
            gtk_label_set_selectable(GTK_LABEL(hex), TRUE);
            gtk_label_set_ellipsize(GTK_LABEL(hex), PANGO_ELLIPSIZE_NONE);
            gtk_label_set_wrap_mode(GTK_LABEL(hex), PANGO_WRAP_CHAR);
            gtk_label_set_max_width_chars(GTK_LABEL(hex), 64);
            gtk_label_set_wrap(GTK_LABEL(hex), TRUE);
            gtk_expander_set_child(GTK_EXPANDER(toggle), hex);
        }
    }
    if (!embedded && info->more_attributes)
        observation_row(list, "Display limit", "More attributes in the catalog.", FALSE);
    if (!gtk_widget_get_first_child(list)) {
        g_object_unref(g_object_ref_sink(list));
        return;
    }
    const char *title = embedded ? "Embedded metadata" : "File system observations";
    GtkWidget *details = put(paths, gtk_expander_new(title), NULL);
    gtk_expander_set_child(GTK_EXPANDER(details), list);
    gtk_expander_set_expanded(GTK_EXPANDER(details), expanded || warning);
}

static const char *const location_order[] = {"natural", "name",  "-name", "source",
                                             "-source", "mtime", "-mtime"};

static guint location_sort(const struct page *p)
{
    return p->sort_key >= 0 && (guint)p->sort_key < G_N_ELEMENTS(location_order)
               ? (guint)p->sort_key
               : 0;
}

static void sort_locations(GtkDropDown *choice, GParamSpec *spec, gpointer data)
{
    (void)spec;
    struct page *p = data;
    guint selected = gtk_drop_down_get_selected(choice);
    if (selected >= G_N_ELEMENTS(location_order) || selected == location_sort(p))
        return;
    p->sort_key = (int)selected;
    p->offset = 0;
    render(p);
}

static guint location_rows(struct desk *d, struct page *p, GtkWidget *paths,
                           const struct cc_inspection *info)
{
    guint count = 0;
    g_autofree char *bytes = g_format_size_full(info->file.key.size, G_FORMAT_SIZE_IEC_UNITS);
    for (size_t i = 0; i < info->length; ++i) {
        const struct cc_location *entry = info->items + i;
        char **s = lookup(d, entry->uuid);
        if (!s)
            continue;
        ++count;
        GtkWidget *r = row(paths, 10);
        caption(r, "link", "%s", s[label]);
        g_autofree char *path = display_path(entry->path);
        gboolean current = !strcmp(entry->uuid, p->path) && !strcmp(entry->path, p->selection);
        GtkWidget *inspect =
            stretch(action(r, path, current ? "mint" : "mono", G_CALLBACK(inspect_original), p));
        g_object_set_data_full(G_OBJECT(inspect), "uuid", g_strdup(entry->uuid), g_free);
        g_object_set_data_full(G_OBJECT(inspect), "path", g_strdup(entry->path), g_free);
        g_autofree char *tip = g_strdup_printf(
            "%s    /    %s\nInspect this location and pin its metadata", s[label], path);
        gtk_widget_set_tooltip_text(inspect, tip);
        caption(r, "sub", "%s", current ? "Indexed original" : "Identical catalog bytes");
        if (current)
            gtk_widget_add_css_class(r, "selected");
        caption(r, "sub", "%s", bytes);
        gboolean online = *s[root] && !binding_conflict(s);
        caption(r, online ? "mint" : "sub", online ? "Online" : "Offline");
    }
    return count;
}

static void locations_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *list = g_object_get_data(G_OBJECT(p->header), "location-rows");
    (void)lines;
    const struct cc_inspection *info = d->inspection_reply;
    const guint64 *total = g_object_get_data(G_OBJECT(list), "paths");
    if (error || !info || !info->file.path || !total || info->paths != *total) {
        cc_rows_problem(list, error ? error : "Locations changed. Refresh the view.");
        return;
    }
    GtkWidget *batch = column(NULL, 6);
    guint count = location_rows(d, p, batch, info);
    cc_rows_update(list, batch, info->offset, count);
}

static void more_locations(struct page *p, GtkWidget *list, guint64 offset)
{
    (void)list;
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, offset);
    request(p->desk, p, locations_ready, "locations", p->desk->project, p->path,
            p->selection, start, "100", "--details", location_order[location_sort(p)], NULL);
}

static void locations(struct desk *d, struct page *p, char **lines, const char *error)
{
    g_autofree char *requested = g_object_steal_data(G_OBJECT(p->box), "location-request");
    (void)lines;
    const struct cc_inspection *info = d->inspection_reply;
    if (error || !info || !info->file.path) {
        const char *why = error ? error : "Indexed metadata unavailable";
        if (p->type == preview)
            cc_preview_problem(p->content, why);
        else
            caption(p->content, "gold", "%s", why);
        return;
    }
    const struct cc_entry *file = &info->file;
    char **selected = lookup(d, p->path);
    if (p->type == preview) {
        const char *reason = file->kind != CC_FILE ? "This entry is not a regular file."
                             : !file->verified    ? info->read_problem
                             : !selected          ? "Source missing from this project."
                             : binding_conflict(selected) ? "Resolve the binding conflict in Sources."
                             : !*selected[root]   ? "Source offline. Reconnect in Sources."
                                                  : NULL;
        if (reason)
            cc_preview_problem(p->content, *reason ? reason : "A verified file read is required.");
    }
    GtkWidget *line = row(p->content, 20);
    if (p->type == file_details) {
        caption(p->header, "small", "INDEXED DETAILS");
    } else if (selected && *selected[root] && !binding_conflict(selected)) {
        if (file->kind == CC_FILE && file->verified) {
            GtkWidget *preview_box = column(line, 4);
            gtk_widget_set_hexpand(preview_box, FALSE);
            gtk_widget_set_hexpand_set(preview_box, TRUE);
            GtkWidget *switcher =
                file_action(preview_box, p->hex_view ? "Show preview" : "Show hex", "Ctrl+X",
                            "border", G_CALLBACK(switch_preview), p);
            gtk_widget_set_halign(switcher, GTK_ALIGN_START);
            GtkWidget *panel = column(preview_box, 4);
            struct page *query = g_new0(struct page, 1);
            query->desk = d;
            query->type = preview;
            query->box = query->header = panel;
            query->byte_offset = p->byte_offset;
            g_object_set_data_full(G_OBJECT(panel), "preview-query", query, g_free);
            g_object_set_data(G_OBJECT(panel), "owner", p);
            g_object_set_data(G_OBJECT(p->box), "preview-panel", panel);
            caption(panel, "sub", "Checking the live file…");
            if (p->hex_view) {
                read_hex(query, NULL, p->byte_offset / CC_HEX_BYTES);
            } else {
                request(d, query, live_ready, "live-path", d->project, p->path, p->selection, NULL);
            }
        }
    }
    GtkWidget *paths = stretch(column(line, 6));
    if (selected && *selected[root] && !binding_conflict(selected) && file->kind == CC_FILE)
        caption(paths, "gold", "Opening in another application may change the original file.");
    catalog_details(p, paths, info);
    cc_file_evidence(p, paths, info);
    observation_details(paths, info, p->type == file_details, FALSE);
    observation_details(paths, info, p->type == file_details, TRUE);
    GtkWidget *bar = row(paths, 8);
    const char *const labels[] = {"Catalog order", "Path ↑",       "Path ↓",       "Source ↑",
                                  "Source ↓",      "Oldest first", "Newest first", NULL};
    GtkWidget *choice = gtk_drop_down_new_from_strings(labels);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(choice), location_sort(p));
    cc_control_name(choice, "Sort all known locations");
    g_signal_connect(choice, "notify::selected", G_CALLBACK(sort_locations), p);
    gtk_box_append(GTK_BOX(bar), choice);
    stretch(caption(bar, "small", "KNOWN LOCATIONS"));
    GtkWidget *list = column(NULL, 6);
    g_object_set_data(G_OBJECT(p->header), "location-rows", list);
    guint64 *paths_count = g_new(guint64, 1);
    *paths_count = info->paths;
    g_object_set_data_full(G_OBJECT(list), "paths", paths_count, g_free);
    guint count = location_rows(d, p, list, info);
    guint64 total = info->paths;
    if (count != MIN(CC_VISIBLE_ROWS, MAX(total, 1))) {
        g_object_unref(g_object_ref_sink(list));
        g_object_set_data(G_OBJECT(p->header), "location-rows", NULL);
        caption(paths, "gold", "Locations changed. Refresh the view.");
        return;
    }
    cc_rows_aux(p, paths, list, total, 0, count, more_locations);
    if (requested) {
        g_autofree char *identity = g_strconcat(p->path, ":", p->selection, NULL);
        if (!strcmp(identity, requested)) {
            guint key = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(p->box), "location-key"));
            browser_key(p, key, GDK_CONTROL_MASK | GDK_ALT_MASK);
        }
    }
}

static void open_preview(GtkWidget *button, gpointer data)
{
    (void)button;
    open_selected(data);
}

static void toggle_pin(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    p->pinned = !p->pinned;
    if (!p->pinned)
        render(p);
    else
        gtk_button_set_label(GTK_BUTTON(button), "Pinned    /    Follow selection");
}

void filter_matches(struct desk *d, const char *a, const char *b)
{
    struct page *p = show(d, search, a, main_group);
    replace(&p->path, b);
    p->offset = 0;
    replace(&p->selection, NULL);
    render(p);
}

static void cancel_folder(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    stop_directory(p);
    gtk_widget_set_sensitive(button, FALSE);
    gtk_button_set_label(GTK_BUTTON(button), "Stopping…");
}

/* Preserve the entire checked UUID list behind a compact heading. Long
 * or repeated labels are unambiguous in the keyboard-accessible list. */
static void scope_heading(struct page *p, const char *title, char **ids, const char *separator,
                          GHashTable *by_id, gboolean context)
{
    guint count = g_strv_length(ids);
    g_autoptr(GString) short_names = g_string_new(NULL);
    g_autoptr(GString) names = g_string_new(NULL);
    for (guint i = 0; i < count; ++i) {
        char **source = g_hash_table_lookup(by_id, ids[i]);
        g_autofree char *name = source ? display_path(source[label]) : g_strdup("?");
        if (i < 3)
            g_string_append_printf(short_names, "%s%s", i ? separator : "", name);
        g_string_append_printf(names, "%s%s    /    %s", i ? "\n" : "", name, ids[i]);
    }
    if (count > 3)
        g_string_append_printf(short_names, "   +%u", count - 3);
    GtkWidget *widget =
        caption(p->header, context ? "sub" : "strong", "%s    %s", title, short_names->str);
    gtk_label_set_max_width_chars(GTK_LABEL(widget), context ? 40 : 32);
    if (context)
        stretch(widget);
    if (count <= 3) {
        gtk_widget_set_tooltip_text(widget, names->str);
        return;
    }
    GtkWidget *menu = put(p->header, gtk_menu_button_new(), NULL);
    g_autofree char *text = g_strdup_printf("%u sources", count);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), text);
    gtk_widget_set_tooltip_text(menu, "Show full source names and catalog IDs");
    GtkWidget *popup = gtk_popover_new();
    GtkWidget *list = caption(NULL, "mono", "%s", names->str);
    gtk_label_set_ellipsize(GTK_LABEL(list), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_selectable(GTK_LABEL(list), TRUE);
    gtk_widget_set_tooltip_text(list, NULL);
    cc_menu_content(popup, list);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popup);
    if (context)
        g_object_set_data(G_OBJECT(p->header), "comparison-sources", menu);
}

void browse(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *bar = p->header;
    char *batch = G_STRINGIFY(CC_FILE_BATCH);
    g_object_set_data(G_OBJECT(p->review), "all-files", NULL);
    g_object_set_data(G_OBJECT(p->review), "confirm-results", NULL);
    if (p->type == search || p->type == files)
        cc_marks_validate(p);
    if (p->type == search) {
        g_autofree char *token = search_publication(d);
        if (g_hash_table_size(p->marks) && (!*token || g_strcmp0(token, p->publication))) {
            g_hash_table_remove_all(p->marks);
            g_clear_pointer(&p->batch_dest, g_free);
            message(d, "Catalogs changed. Review the search before marking again.");
        }
        replace(&p->publication, token);
    }
    if (p->type == preview || p->type == file_details) {
        if (!p->pinned) {
            if (g_strcmp0(p->path, d->selected_id) || g_strcmp0(p->selection, d->selected)) {
                p->offset = 0;
                p->byte_offset = 0;
                p->media_position = 0;
            }
            replace(&p->path, d->selected_id);
            replace(&p->selection, d->selected);
        }
        char **s = lookup(d, p->path);
        if (!s) {
            caption(bar, "sub", "Select an indexed file to see its locations");
            return;
        }
        g_autofree char *display = display_path(p->selection ? p->selection : "");
        stretch(caption(bar, "strong", "%s    /    %s", s[label], display));
        if (*s[root] && !binding_conflict(s)) {
            GtkWidget *open = action(bar, "Open original", "border", G_CALLBACK(open_preview), p);
            cc_shortcut_hint(d, open, "Open original", "Ctrl+Enter", CC_HINT_TEXT);
            g_autofree char *absolute = g_build_filename(s[root], p->selection, NULL);
            g_autofree char *original = display_path(absolute);
            g_autofree char *warning = g_strdup_printf(
                "Open original    %s    /    The external application can edit this file.",
                original);
            cc_control_name(open, warning);
        } else {
            link_view(bar, d, scan, p->path, "Locate source", "link");
        }
        if (p->type == preview) {
            file_action(bar, "Details", "Ctrl+D", "link", G_CALLBACK(details_clicked), p);
        }
        action(bar, p->pinned ? "Pinned    /    Follow selection" : "Pin", "border",
               G_CALLBACK(toggle_pin), p);
        p->offset = 0;
        const char *start = "0";
        request(d, p, locations, "locations", d->project, p->path, p->selection, start, "100",
                "--inspect", location_order[location_sort(p)], NULL);
        return;
    }
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    g_autofree char *sort = p->type == search ? result_order(p) : NULL;
    if (p->type == files) {
        char **s = lookup(d, p->id);
        if (p->back->len) {
            GtkWidget *back =
                icon_action(bar, "go-previous-symbolic", "border", G_CALLBACK(step), p);
            cc_shortcut_hint(d, back, "Back", "Alt+Shift+Left", CC_HINT_TOOLTIP);
        }
        if (p->forward->len) {
            GtkWidget *forward =
                icon_action(bar, "go-next-symbolic", "border", G_CALLBACK(step), p);
            cc_shortcut_hint(d, forward, "Forward", "Alt+Shift+Right", CC_HINT_TOOLTIP);
            g_object_set_data(G_OBJECT(forward), "forward", GINT_TO_POINTER(1));
        }
        if (*p->path) {
            g_autofree char *parent = g_path_get_dirname(p->path);
            GtkWidget *up = icon_action(bar, "go-up-symbolic", "border", G_CALLBACK(navigate), p);
            cc_control_name(up, "Parent folder    Backspace");
            g_object_set_data_full(G_OBJECT(up), "path",
                                   g_strdup(!strcmp(parent, ".") ? "" : parent), g_free);
        }
        g_object_set_data_full(G_OBJECT(bar), "restore-scroll",
                               g_object_steal_data(G_OBJECT(p->box), "visit-scroll"), g_free);
        g_autofree char *location = display_path(p->path);
        g_autofree char *filter = display_path(folder_filter(p));
        GtkWidget *where =
            stretch(caption(bar, "strong", "%s    /    %s%s%s", s[label], location,
                            *filter ? "    ·    Applied name filter    /    " : "", filter));
        g_object_set_data(G_OBJECT(bar), "applied-folder", where);
        GtkWidget *location_button = put(bar, gtk_menu_button_new(), NULL);
        gtk_menu_button_set_label(GTK_MENU_BUTTON(location_button), "Path");
        GtkWidget *popover = gtk_popover_new();
        g_signal_connect(popover, "show", G_CALLBACK(open_location), p);
        g_signal_connect_object(popover, "closed", G_CALLBACK(abandon_jump), p->box, 0);
        gtk_menu_button_set_popover(GTK_MENU_BUTTON(location_button), popover);
        g_object_set_data(G_OBJECT(p->header), "location", location_button);
        folder_search(p);
        g_object_set_data(G_OBJECT(bar), "folder-count", row(bar, 5));
        cc_usage_button(bar, p);
        action(bar, "Compare folders", "link", G_CALLBACK(rank_folder), p);
        refresh_folder_controls(p, bar);
        link_view(bar, d, scan, p->id, "Scan", "link");
        GtkWidget *loading = row(p->content, 8);
        GtkWidget *progress = stretch(caption(loading, "sub", "Loading folder…"));
        g_object_set_data(G_OBJECT(p->header), "directory-progress", progress);
        action(loading, "Cancel", "border", G_CALLBACK(cancel_folder), p);
        g_autofree char *order = directory_order(p);
        gboolean eligible = g_object_get_data(G_OBJECT(p->box), "pending-only") != NULL;
        if (eligible) {
            action(bar, "Unsecured only  ×", "gold", G_CALLBACK(toggle_pending), p);
        }
        request(d, p, listing, "directory", d->project, p->id, p->path, order, folder_filter(p),
                offset, batch, eligible ? "--unsecured" : NULL,
                g_object_get_data(G_OBJECT(p->box), "unsecured-target"), NULL);
    } else if (*p->id && g_str_has_prefix(p->path, "@groups:")) {
        g_auto(GStrv) parts = g_strsplit(p->path, ":", -1);
        if (g_strv_length(parts) < 4) {
            caption(p->content, "gold", "Invalid comparison scope");
            return;
        }
        g_autoptr(GHashTable) by_id = g_hash_table_new(g_str_hash, g_str_equal);
        for (guint i = 0; i < d->sources->len; ++i) {
            char **source = g_ptr_array_index(d->sources, i);
            g_hash_table_insert(by_id, source[uuid], source);
        }
        g_autoptr(GPtrArray) args = g_ptr_array_new();
        g_ptr_array_add(args, d->cli);
        g_ptr_array_add(args, "groups");
        g_ptr_array_add(args, d->project);
        g_ptr_array_add(args, parts[1]);
        g_ptr_array_add(args, parts[2]);
        g_ptr_array_add(args, offset);
        g_ptr_array_add(args, batch);
        g_ptr_array_add(args, "--order");
        g_ptr_array_add(args, sort);
        for (guint i = 3; parts[i]; i++) {
            if (!g_hash_table_contains(by_id, parts[i])) {
                caption(p->content, "gold", "Comparison source unavailable");
                return;
            }
            g_ptr_array_add(args, parts[i]);
        }
        g_ptr_array_add(args, NULL);
        if (!strcmp(parts[1], "only") || !strcmp(parts[1], "contains") ||
            !strcmp(parts[1], "extra") || !strcmp(parts[1], "except")) {
            g_auto(GStrv) selected = g_strsplit(parts[2], ",", -1);
            const char *description = !strcmp(parts[1], "only")     ? "Only"
                                      : !strcmp(parts[1], "extra")  ? "Also on others"
                                      : !strcmp(parts[1], "except") ? "Difference"
                                                                    : "Contains";
            scope_heading(p, description, selected, !strcmp(parts[1], "except") ? " minus " : " + ",
                          by_id, FALSE);
        } else if (!strcmp(parts[1], "unplanned")) {
            caption(bar, "strong", "Single source outside plan");
        } else {
            gboolean minimum = g_str_has_prefix(parts[1], "min-");
            caption(bar, "strong", "%s %s %s", minimum ? "At least" : "Exactly", parts[2],
                    minimum ? parts[1] + 4 : parts[1]);
        }
        scope_heading(p, "Within", parts + 3, ", ", by_id, TRUE);
        report_menu(p, bar);
        submit(d, p, listing, (const char **)args->pdata);
    } else if (*p->id) {
        char **a = lookup(d, p->id), **b = lookup(d, p->path);
        caption(bar, "strong", "%s    /    %s", a[label],
                b ? b[label] : "One source, outside plan");
        report_menu(p, bar);
        if (b)
            request(d, p, listing, "pair", d->project, p->id, p->path, sort, offset, batch, NULL);
        else if (!*p->path)
            request(d, p, listing, "single", d->project, p->id, sort, offset, batch, NULL);
        else {
            caption(p->content, "gold", "Comparison source unavailable");
            return;
        }
    } else {
        GtkWidget *query = input(bar, "Search all catalogs, then press Enter", p->path);
        g_object_set_data(G_OBJECT(p->header), "query", query);
        g_signal_connect(query, "activate", G_CALLBACK(find), p);
        saved_searches(p, bar, query);
        cc_usage_button(bar, p);
        if (focused_files(p) && !p->reordering &&
            !g_object_get_data(G_OBJECT(p->header), "keyboard-scroll")) {
            gtk_widget_grab_focus(query);
        }
        report_menu(p, bar);
        if (*p->path) {
            g_autoptr(GString) expression = search_expression(p->path);
            request(d, p, listing, "search", d->project, expression->str, sort, offset, batch,
                    NULL);
        } else if (d->unavailable) {
            /* The ordinary project-wide command refuses an incomplete
             * claim. Project known groups through the available catalogs
             * and keep the expected denominator in view. */
            g_autoptr(GPtrArray) args = g_ptr_array_new();
            char *prefix[] = {d->cli, "groups", d->project, "min-sources", "1",
                              offset, batch, "--order", sort};
            for (guint i = 0; i < G_N_ELEMENTS(prefix); ++i)
                g_ptr_array_add(args, prefix[i]);
            guint available = 0;
            for (guint i = 0; i < d->sources->len; ++i) {
                char **source = g_ptr_array_index(d->sources, i);
                if (g_strcmp0(source[field_count], "missing")) {
                    ++available;
                    g_ptr_array_add(args, source[uuid]);
                }
            }
            caption(bar, "gold", "%u of %u catalogs available", available, d->sources->len);
            if (!available) {
                caption(p->content, "gold",
                        "No catalog available. Locate a catalog to browse indexed content.");
                return;
            }
            g_ptr_array_add(args, NULL);
            submit(d, p, listing, (const char **)args->pdata);
        } else {
            caption(bar, "sub", "Distinct verified files");
            request(d, p, listing, "content", d->project, sort, offset, batch, NULL);
        }
    }
    if (p->type == search) {
        g_object_set_data(G_OBJECT(bar), "folder-count", row(bar, 5));
        GtkWidget *loading = row(p->content, 8);
        GtkWidget *progress = stretch(caption(loading, "sub", "Loading results…"));
        g_object_set_data(G_OBJECT(bar), "directory-progress", progress);
        action(loading, "Cancel", "border", G_CALLBACK(cancel_folder), p);
    }
    p->entry = input(p->actions,
                     g_hash_table_size(p->marks) ? "Destination folder   /   Root"
                                                 : "Relative output path",
                     p->batch_dest);
    g_object_set_data(G_OBJECT(p->entry), "advance-target",
                      g_object_steal_data(G_OBJECT(p->header), "advance-target"));
    selection_menu(p);
    cc_legend_menu(p);
    action(p->actions, "Decisions", "border", G_CALLBACK(inspect_decisions), p);
    p->apply = action(p->actions, "Add to plan", "primary", G_CALLBACK(add_clicked), p);
    plan_action(p, "Add to plan");
    if (p->type == files || p->type == search) {
        GtkWidget *menu = put(p->review, gtk_menu_button_new(), NULL);
        gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Marked paths");
        g_object_set_data(G_OBJECT(p->review), "marked-paths", menu);
        report_menu(p, p->review);
        GtkWidget *popover = gtk_popover_new();
        gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
        g_signal_connect(popover, "show", G_CALLBACK(inspect_marks), p);
        g_object_set_data(G_OBJECT(p->review), "summary-anchor",
                          gtk_widget_get_last_child(p->review));
        p->summary = stretch(caption(p->review, "mint", " "));
        arrange_review(p);
        GtkWidget *include =
            action(p->review, "Include hidden", "border", G_CALLBACK(recover_hidden), p);
        GtkWidget *keep =
            action(p->review, "Keep visible only", "border", G_CALLBACK(recover_hidden), p);
        g_object_set_data(G_OBJECT(p->review), "include-hidden", include);
        g_object_set_data(G_OBJECT(p->review), "keep-visible", keep);
        action(p->review, "Clear", "border", G_CALLBACK(clear_marks), p);
        g_signal_connect(p->entry, "changed", G_CALLBACK(batch_destination), p);
        mark_state(p);
    }
}
