#include "row_window.h"
#include "ui.h"
#include "ccurate/originals.h"
#include <inttypes.h>

static const char *const rules[] = {"metadata", "name", "path"};

static const char *priority(struct desk *d, guint index)
{
    if (index < G_N_ELEMENTS(rules)) {
        return rules[index];
    }
    index -= G_N_ELEMENTS(rules);
    if (index < d->sources->len) {
        char **s = g_ptr_array_index(d->sources, index);
        return s[uuid];
    }
    return NULL;
}

static void choose_rule(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkDropDown **lists = g_object_get_data(G_OBJECT(button), "lists");
    g_autoptr(GString) rule = g_string_new("");
    for (guint i = 0; i < CC_ORIGIN_RULES; i++) {
        guint index = gtk_drop_down_get_selected(lists[i]);
        const char *name = index ? priority(p->desk, index - 1) : NULL;
        if (!name) {
            continue;
        }
        for (guint j = 0; j < i; j++) {
            if (index == gtk_drop_down_get_selected(lists[j])) {
                message(p->desk, "Choose each priority once.");
                return;
            }
        }
        if (rule->len) {
            g_string_append_c(rule, ',');
        }
        g_string_append(rule, name);
    }
    replace(&p->selection, rule->len ? rule->str : "metadata");
    p->offset = 0;
    render(p);
}

static void mode_clicked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    g_object_set_data(G_OBJECT(p->box), "original-batch",
                      g_object_get_data(G_OBJECT(button), "batch"));
    p->offset = 0;
    render(p);
}

static void browse_origins(struct page *p, GtkWidget *list, guint64 first);

/* Never merge two rankings or act on a choice from a previous project
 * revision. The worker checks the same snapshot at command dispatch. */
static gboolean current_ranking(struct page *p)
{
    const char *snapshot = g_object_get_data(G_OBJECT(p->header), "origin-snapshot");
    return snapshot && !strcmp(snapshot, p->desk->snapshot);
}

static const struct cc_origin_page *reply(struct page *p, gboolean batch, const char *error)
{
    GtkWidget *list = cc_rows_fetched(p);
    const struct cc_origin_page *page = g_object_get_data(G_OBJECT(p->box), "origin-page");
    if (!list)
        clear_box(p->content);
    if (!error && page && page->ready && page->batch == batch &&
        page->offset == (list ? cc_rows_requested(list) : 0) &&
        !strcmp(page->snapshot, p->desk->snapshot) && (!list || current_ranking(p))) {
        if (!list)
            g_object_set_data_full(G_OBJECT(p->header), "origin-snapshot",
                                   g_strdup(page->snapshot), g_free);
        return page;
    }
    g_object_set_data(G_OBJECT(p->header), "origin-snapshot", NULL);
    const char *reason = error ? error : "Originals unavailable. Rank the current plan again.";
    if (list)
        cc_rows_problem(list, reason);
    else
        caption(p->content, "gold", "%s", reason);
    return NULL;
}

static char *explanation(const struct cc_origin_row *item)
{
    GString *text = g_string_new(NULL);
    for (size_t i = 0; i < CC_ORIGIN_RULES && item->reasons[i]; ++i) {
        if (i)
            g_string_append(text, " / ");
        g_string_append(text, item->reasons[i]);
    }
    if (item->tied)
        g_string_append(text, " (tie)");
    return g_string_free(text, FALSE);
}

static void prefer(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    if (p->desk->busy || p->desk->loading) {
        message(p->desk, "Wait for the project to finish updating.");
        return;
    }
    if (!current_ranking(p) || !gtk_widget_is_ancestor(button, p->content)) {
        message(p->desk, "The project changed. Rank the current plan again.");
        return;
    }
    request(p->desk, NULL, changed, "prefer", p->desk->project, p->path, id, path, NULL);
}

static void propose(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (!current_ranking(p) || !gtk_widget_is_ancestor(button, p->content)) {
        message(p->desk, "The project changed. Rank the current plan again.");
        return;
    }
    GtkWidget *confirm = g_object_get_data(G_OBJECT(p->header), "confirmation");
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    char **s = lookup(p->desk, id);
    clear_box(confirm);
    g_autofree char *display = cc_display_path(path);
    caption(confirm, "gold", "Take metadata from %s    /    %s", s ? s[label] : id, display);
    caption(confirm, "sub",
            "Keep the output name and content. Any current approval will be withdrawn.");
    GtkWidget *apply = action(confirm, "Use this original", "primary", G_CALLBACK(prefer), p);
    g_object_set_data_full(G_OBJECT(apply), "source", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(apply), "path", g_strdup(path), g_free);
}

static void results(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_origin_page *page = reply(p, FALSE, error);
    if (!page)
        return;
    if (!cc_rows_fetched(p)) {
        char **selected = lookup(d, page->selected_uuid);
        g_autofree char *bytes = g_format_size_full(page->bytes, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *path = cc_display_path(page->selected_path);
        caption(p->content, "strong", "Selected    /    %s    /    %s",
                selected ? selected[label] : page->selected_uuid, path);
        caption(p->content, "sub",
                "%s    ·    %" PRIu64 " locations    ·    Identical content may be read from a "
                "different eligible source.", bytes, page->total);
        if (page->frozen)
            caption(p->content, "gold", "Metadata is frozen for the bound archive.");
        GtkWidget *confirm = column(p->content, 6);
        g_object_set_data(G_OBJECT(p->header), "confirmation", confirm);
    }
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_origin_row *item = &page->rows[i];
        char **s = lookup(d, item->uuid);
        g_autofree char *path = cc_display_path(item->path);
        g_autofree char *reason = explanation(item);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 8);
        stretch(caption(line, "strong", "%s    /    %s", s ? s[label] : item->uuid, path));
        const char *style = item->state == CC_ORIGIN_SELECTED ? "mint"
                            : item->state == CC_ORIGIN_REJECTED ? "gold" : "sub";
        caption(line, style, "%s", cc_origin_name(item->state));
        if (item->state == CC_ORIGIN_AVAILABLE && !page->frozen && s) {
            GtkWidget *b = action(line, "Review choice", "border", G_CALLBACK(propose), p);
            g_object_set_data_full(G_OBJECT(b), "source", g_strdup(item->uuid), g_free);
            g_object_set_data_full(G_OBJECT(b), "path", g_strdup(item->path), g_free);
        }
        caption(record, "link", "%s", reason);
        caption(record, "mono", "Mode %04o    /    Modified %" PRId64 " ns    /    Attributes %zu B",
                item->mode, item->modified, item->attributes);
    }
    cc_rows_present(p, p->content, batch, page->total, browse_origins);
}

/* A location may scroll out of the GTK window before Apply. Keep only
 * checked proposals, keyed by their exact output path. */
struct proposal {
    char *dest, *uuid, *path;
};

static void clear_proposal(gpointer data)
{
    struct proposal *item = data;
    g_free(item->dest);
    g_free(item->uuid);
    g_free(item->path);
}

static void drop_proposal(gpointer data)
{
    g_rc_box_release_full(data, clear_proposal);
}

static void check_original(GtkCheckButton *item, gpointer data)
{
    GHashTable *choices = g_object_get_data(G_OBJECT(data), "choices");
    struct proposal *entry = g_object_get_data(G_OBJECT(item), "proposal");
    if (gtk_check_button_get_active(item))
        g_hash_table_replace(choices, entry->dest, g_rc_box_acquire(entry));
    else
        g_hash_table_remove(choices, entry->dest);
}

static void apply_preferences(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    if (d->busy || d->loading || !current_ranking(p) ||
        !gtk_widget_is_ancestor(button, p->content)) {
        message(d, "The project changed. Rank the current plan again.");
        return;
    }
    GHashTable *choices = g_object_get_data(G_OBJECT(button), "choices");
    if (g_hash_table_size(choices) > (G_MAXINT - 4) / 3) {
        message(d, "Too many changes for a single review. Apply a smaller selection.");
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "prefer-many");
    g_ptr_array_add(args, d->project);
    GHashTableIter iter;
    gpointer value;
    g_hash_table_iter_init(&iter, choices);
    while (g_hash_table_iter_next(&iter, NULL, &value)) {
        struct proposal *entry = value;
        g_ptr_array_add(args, entry->dest);
        g_ptr_array_add(args, entry->uuid);
        g_ptr_array_add(args, entry->path);
    }
    if (args->len == 3) {
        message(d, "Tick one or more proposed changes first.");
        return;
    }
    g_ptr_array_add(args, NULL);
    gtk_widget_set_sensitive(button, FALSE);
    submit(d, p, changed, (const char **)args->pdata);
}

static void batch_results(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_origin_page *page = reply(p, TRUE, error);
    if (!page)
        return;
    GtkWidget *apply = g_object_get_data(G_OBJECT(p->header), "apply-originals");
    if (!cc_rows_fetched(p)) {
        caption(p->content, "strong", "Review preferred originals    /    %" PRIu64 " placements",
                page->total);
        caption(p->content, "sub",
                "Only checked rows change. Output paths and content stay fixed.");
        caption(p->content, "gold",
                "Changing metadata withdraws approval. Ties need individual review.");
        GtkWidget *nav = row(p->content, 8);
        apply =
            action(nav, "Use checked originals", "primary", G_CALLBACK(apply_preferences), p);
        action(nav, "Cancel", "border", G_CALLBACK(mode_clicked), p);
        GHashTable *options = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, drop_proposal);
        g_object_set_data_full(G_OBJECT(apply), "choices", options, (GDestroyNotify)g_hash_table_unref);
        gtk_widget_set_sensitive(apply, FALSE);
        g_object_set_data(G_OBJECT(p->header), "apply-originals", apply);
    }
    GHashTable *choices = g_object_get_data(G_OBJECT(apply), "choices");
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_origin_row *item = &page->rows[i];
        g_autofree char *dest = cc_display_path(item->dest);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 6);
        gboolean offer = item->state == CC_ORIGIN_OFFER;
        GtkWidget *check = put(line, gtk_check_button_new(), NULL);
        gtk_widget_set_sensitive(check, offer);
        gtk_widget_set_tooltip_text(check, "Use this proposed original");
        stretch(caption(line, "strong", "/%s", dest));
        caption(line, offer ? "mint" : "sub", "%s", cc_origin_name(item->state));
        if (!item->path) {
            caption(record, "sub", "Only nonempty files have ranked originals.");
            continue;
        }
        char **from = lookup(d, item->current_uuid);
        char **to = lookup(d, item->uuid);
        g_autofree char *current_path = cc_display_path(item->current_path);
        g_autofree char *path = cc_display_path(item->path);
        g_autofree char *reason = explanation(item);
        GtkWidget *review = action(line, "Inspect", "border", G_CALLBACK(inspect_originals), p);
        g_object_set_data_full(G_OBJECT(review), "dest", g_strdup(item->dest), g_free);
        caption(record, "mono", "%s / %s    →    %s / %s", from ? from[label] : item->current_uuid,
                current_path, to ? to[label] : item->uuid, path);
        caption(record, "sub", "%s    /    Mode %04o    /    Modified %" PRId64
                " ns    /    Attributes %zu B", reason, item->mode, item->modified, item->attributes);
        if (offer) {
            gtk_widget_set_sensitive(apply, TRUE);
            gtk_check_button_set_active(GTK_CHECK_BUTTON(check),
                                        g_hash_table_contains(choices, item->dest));
            struct proposal *entry = g_rc_box_new(struct proposal);
            entry->dest = g_strdup(item->dest);
            entry->uuid = g_strdup(item->uuid);
            entry->path = g_strdup(item->path);
            g_object_set_data_full(G_OBJECT(check), "proposal", entry, drop_proposal);
            g_signal_connect_object(check, "toggled", G_CALLBACK(check_original), apply, 0);
        }
    }
    cc_rows_present(p, p->content, batch, page->total, browse_origins);
    if (page->total <= CC_VISIBLE_ROWS && !gtk_widget_get_sensitive(apply))
        caption(p->content, "sub", "No unambiguous replacements.");
}

static void browse_origins(struct page *p, GtkWidget *list, guint64 first)
{
    if (list && !current_ranking(p)) {
        cc_rows_problem(list, "The project changed. Rank the current plan again.");
        return;
    }
    struct desk *d = p->desk;
    gboolean batch = g_object_get_data(G_OBJECT(p->box), "original-batch") != NULL;
    const char *rule = p->selection && *p->selection ? p->selection : "metadata";
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    if (batch) {
        request(d, p, batch_results, "review-originals", d->project, rule, offset,
                G_STRINGIFY(CC_VISIBLE_ROWS), NULL);
    } else {
        request(d, p, results, "originals", d->project, p->path, rule, offset,
                G_STRINGIFY(CC_VISIBLE_ROWS), NULL);
    }
}

void originals_page(struct page *p)
{
    struct desk *d = p->desk;
    gboolean batch = g_object_get_data(G_OBJECT(p->box), "original-batch") != NULL;
    g_object_set_data(G_OBJECT(p->header), "origin-snapshot", NULL);
    g_object_set_data(G_OBJECT(p->header), "apply-originals", NULL);
    g_object_set_data(G_OBJECT(p->header), "confirmation", NULL);
    g_autofree char *display = cc_display_path(batch ? "" : p->path);
    caption(p->header, "strong", "Preferred original");
    stretch(caption(p->header, "mono", "/%s", display));
    if (!*p->path) {
        return;
    }
    GtkWidget *bar = row(p->actions, 8);
    const char *choices[] = {"No priority", "Metadata present", "Name", "Path", NULL};
    g_autoptr(GtkStringList) names = gtk_string_list_new(choices);
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        g_autofree char *name = g_strdup_printf("Source    /    %s", s[label]);
        gtk_string_list_append(names, name);
    }
    GtkWidget *menu = put(bar, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Priorities");
    GtkWidget *popover = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
    g_object_set_data(G_OBJECT(p->header), "priority-menu", menu);
    GtkWidget *box = column(NULL, 6);
    cc_menu_content(popover, box);
    caption(box, "small", "FIRST PRIORITY TO LAST");
    const char *rule = p->selection && *p->selection ? p->selection : "metadata";
    g_auto(GStrv) parts = g_strsplit(rule, ",", -1);
    guint n = g_strv_length(parts);
    GtkDropDown **lists = g_new0(GtkDropDown *, CC_ORIGIN_RULES);
    g_autoptr(GString) summary = g_string_new("");
    for (guint i = 0; i < CC_ORIGIN_RULES; i++) {
        GtkWidget *line = row(box, 8);
        caption(line, "mono", "%u", i + 1);
        GtkWidget *list = stretch(put(line, gtk_drop_down_new(G_LIST_MODEL(g_object_ref(names)),
                                                             NULL), NULL));
        g_autofree char *title = g_strdup_printf("Priority %u", i + 1);
        gtk_accessible_update_property(GTK_ACCESSIBLE(list), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                       title, -1);
        gtk_drop_down_set_enable_search(GTK_DROP_DOWN(list), TRUE);
        lists[i] = GTK_DROP_DOWN(list);
        for (guint j = 0; i < n && j < G_N_ELEMENTS(rules) + d->sources->len; j++) {
            if (!strcmp(priority(d, j), parts[i])) {
                gtk_drop_down_set_selected(lists[i], j + 1);
                if (summary->len) {
                    g_string_append(summary, " → ");
                }
                g_string_append(summary, gtk_string_list_get_string(names, j + 1));
                break;
            }
        }
    }
    GtkWidget *rank = action(box, "Rank originals", "primary", G_CALLBACK(choose_rule), p);
    g_object_set_data_full(G_OBJECT(rank), "lists", lists, g_free);
    GtkWidget *mode =
        action(bar, batch ? "Back to file" : "Review plan", "border", G_CALLBACK(mode_clicked), p);
    if (!batch) {
        g_object_set_data(G_OBJECT(mode), "batch", GINT_TO_POINTER(1));
    }
    stretch(caption(bar, "sub", "%s", summary->str));
    browse_origins(p, NULL, 0);
}

void inspect_originals(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    g_autofree char *dest = g_strdup(g_object_get_data(G_OBJECT(button), "dest"));
    struct page *tab = show(p->desk, originals, NULL, main_group);
    g_object_set_data(G_OBJECT(tab->box), "original-batch", NULL);
    replace(&tab->path, dest);
    tab->offset = 0;
    render(tab);
}
