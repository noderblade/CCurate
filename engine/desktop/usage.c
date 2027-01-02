#include "usage.h"
#include "marks.h"
#include "statistics.h"

/* A chart owns a copy of the input scope. Navigating inside it cannot broaden
 * a filtered result, reassign a mark or change the current output folder. */
enum display_scope {
    LOCAL,
    WHOLE,
    VIRTUAL,
    CHECKED,
    MARKED,
    FIND_RESULTS,
    MATCHES,
    ALL_MARKS,
    CONTRIBUTORS,
    SCOPE_COUNT
};
enum { FOLLOW = 16 };
static const char *const modes[] = {"source", "project",  "plan",    "sources", "selection",
                                    "search", "compared", "matches", "matches"};
static const char *const names[] = {"Source",
                                    "Project",
                                    "Virtual output",
                                    "Selected sources",
                                    "Selection",
                                    "Search results",
                                    "Comparison results",
                                    "Marked results",
                                    "Statistics contributors"};
static const char *const orders[] = {"bytes", "files", "name", "distinct", "repeats", "unverified"};

/* A destination check is a view of one catalog publication. Share its
 * immutable bitset across dependent tabs, never across projects or saves.
 * A pin retains the point-in-time selection when Files is refreshed. */
void cc_copy_filter(struct page *dst, const struct page *src)
{
    GBytes *mask = src ? g_object_get_data(G_OBJECT(src->box), "unsecured-mask") : NULL;
    const char *root_path = !mask ? NULL
                            : src->type == files
                                ? src->path
                                : g_object_get_data(G_OBJECT(src->box), "unsecured-root");
    g_object_set_data_full(G_OBJECT(dst->box), "unsecured-root", g_strdup(root_path), g_free);
    g_object_set_data_full(G_OBJECT(dst->box), "unsecured-mask", mask ? g_bytes_ref(mask) : NULL,
                           (GDestroyNotify)g_bytes_unref);
}

static guint subject(const struct page *p)
{
    guint mode = p->usage_scope & ~FOLLOW;
    if (mode == LOCAL && !*p->id && (!p->selection_id || !*p->selection_id)) {
        return WHOLE;
    }
    return mode;
}

const char *cc_usage_source(struct page *p)
{
    if (p->selection_id && *p->selection_id) {
        return p->selection_id;
    }
    return subject(p) == LOCAL || subject(p) == MARKED ? p->id : "";
}

gboolean cc_usage_groups_enabled(const struct page *p)
{
    return subject(p) < SCOPE_COUNT;
}

const char *cc_usage_title(const struct page *p)
{
    return cc_usage_groups_enabled(p) ? names[subject(p)] : "Unknown scope";
}

gboolean cc_usage_extended(const struct page *p)
{
    guint mode = subject(p);
    return mode == VIRTUAL || mode == CHECKED || mode == MARKED || mode == MATCHES ||
           mode == ALL_MARKS || mode == CONTRIBUTORS;
}

const char *cc_usage_child(const struct page *p)
{
    return subject(p) == LOCAL && p->folder_filter && *p->folder_filter ? p->folder_filter : NULL;
}

gboolean cc_usage_editable(const struct page *p)
{
    return (subject(p) == LOCAL || subject(p) == WHOLE) && !cc_usage_child(p);
}

const char *cc_usage_expression(const struct page *p)
{
    if (subject(p) == FIND_RESULTS)
        return p->folder_filter ? p->folder_filter : "";
    return cc_usage_editable(p) && p->usage_query ? p->usage_query : "";
}

void cc_usage_reset(struct page *p)
{
    g_object_set_data(G_OBJECT(p->box), "ancestors", NULL);
    g_object_set_data(G_OBJECT(p->box), "location-id", NULL);
    g_object_set_data(G_OBJECT(p->box), "location-path", NULL);
    g_object_set_data(G_OBJECT(p->box), "expanded", NULL);
    p->offset = 0;
    g_ptr_array_set_size(p->back, 0);
    g_ptr_array_set_size(p->forward, 0);
    replace(&p->selection, "");
}

static void reset_scope(struct page *p, guint scope)
{
    cc_usage_reset(p);
    g_object_set_data(G_OBJECT(p->box), "whole-live", NULL);
    cc_copy_filter(p, NULL);
    g_hash_table_remove_all(p->omit);
    g_hash_table_remove_all(p->marks);
    g_clear_pointer(&p->publication, g_free);
    replace(&p->folder_filter, "");
    replace(&p->usage_query, "");
    replace(&p->selection_id, "");
    replace(&p->path, "");
    p->usage_scope = scope;
    p->usage_mode = 0;
    p->sort_key &= ORDER_MASK | REVERSE_ORDER;
    if (p->usage_measure > 1) {
        p->usage_measure = 0;
    }
}

static char *selection_publication(struct page *p)
{
    if (!*p->id) {
        return search_publication(p->desk);
    }
    char **s = lookup(p->desk, p->id);
    return g_strdup(s && g_strv_length(s) > publication_token ? s[publication_token] : "");
}

/* Omitted filenames may contain any byte except NUL, including separators.
 * Retain the snapshot as part of the frozen query. Live destination evidence
 * remains session-local even if a named workspace is saved. */
static void save_scope(struct page *tab, struct page *src, char **result)
{
    g_autoptr(GVariant) value =
        g_variant_ref_sink(g_variant_new_bytestring_array((const char *const *)result, -1));
    g_autofree char *scope = g_variant_print(value, TRUE);
    if (g_object_get_data(G_OBJECT(src->box), "unsecured-target") ||
        g_object_get_data(G_OBJECT(src->box), "whole-live") ||
        g_object_get_data(G_OBJECT(src->box), "unsecured-mask"))
        g_object_set_data_full(G_OBJECT(tab->box), "whole-live", g_steal_pointer(&scope), g_free);
    else
        replace(&tab->folder_filter, scope);
}

void cc_capture_matches(struct page *tab, struct page *src)
{
    if (!cc_whole_valid(src))
        return;
    g_auto(GStrv) result = cc_result_scope(src);
    save_scope(tab, src, result);
}

GStrv cc_captured_matches(const struct page *p)
{
    const char *scope = g_object_get_data(G_OBJECT(p->box), "whole-live");
    if (!scope)
        scope = p->folder_filter;
    if (!scope || !*scope)
        return NULL;
    g_autoptr(GVariant) value =
        g_variant_parse(G_VARIANT_TYPE_BYTESTRING_ARRAY, scope, NULL, NULL, NULL);
    if (!value || g_variant_n_children(value) < 2)
        return NULL;
    g_auto(GStrv) result = g_variant_dup_bytestring_array(value, NULL);
    if (g_strcmp0(result[0], p->desk->snapshot))
        return NULL;
    return g_steal_pointer(&result);
}

/* Statistics stores positive source sets and fully qualified marks. Preserve
 * those identities instead of recomputing a scope from the current Files tab. */
static void from_statistics(struct page *tab, struct page *src)
{
    if (src->usage_mode || src->usage_scope == CONTRIBUTION) {
        reset_scope(tab, CONTRIBUTORS);
        tab->pinned = TRUE;
        g_auto(GStrv) args = cc_statistics_files(src);
        if (args) {
            save_scope(tab, src, args);
            cc_copy_filter(tab, src);
        }
        render(tab);
        return;
    }
    static const guint subjects[] = {[PROJECT] = WHOLE,    [SOURCE] = LOCAL,
                                     [FOLDER] = LOCAL,     [ENTRY] = MARKED,
                                     [MARKS] = MARKED,     [RESULTS] = FIND_RESULTS,
                                     [SOURCES] = CHECKED,  [PLAN] = VIRTUAL,
                                     [COMPARED] = MATCHES, [MARKED_RESULTS] = ALL_MARKS};
    guint mode = subjects[src->usage_scope];
    reset_scope(tab, mode);
    if (mode == LOCAL || mode == VIRTUAL) {
        replace(&tab->path, src->path);
        replace(&tab->selection_id, src->selection_id);
        replace(&tab->folder_filter, src->folder_filter);
        if (mode == LOCAL && src->usage_treemap) {
            tab->sort_key |= ELIGIBLE;
            cc_copy_filter(tab, src);
        }
    } else if (mode == CHECKED || mode == MARKED) {
        GHashTableIter iter;
        gpointer key;
        g_hash_table_iter_init(&iter, mode == CHECKED ? src->omit : src->marks);
        while (g_hash_table_iter_next(&iter, &key, NULL))
            g_hash_table_add(mode == CHECKED ? tab->omit : tab->marks, g_strdup(key));
        if (src->usage_scope == ENTRY) {
            g_hash_table_add(tab->marks, g_strdup_printf("%s:%s", src->selection_id, src->path));
            tab->publication = search_publication(tab->desk);
        } else if (mode == MARKED)
            replace(&tab->publication, src->publication);
    } else if (mode == FIND_RESULTS) {
        replace(&tab->folder_filter, src->path);
    } else if (mode == MATCHES) {
        g_autofree char *scope = g_str_has_prefix(src->path, "@groups:") ? g_strdup(src->path + 1)
                                 : *src->path
                                     ? g_strdup_printf("pair:%s:%s", src->selection_id, src->path)
                                     : g_strdup_printf("single:%s", src->selection_id);
        replace(&tab->folder_filter, scope);
    } else if (mode == ALL_MARKS) {
        const char *live = g_object_get_data(G_OBJECT(src->box), "whole-live");
        g_object_set_data_full(G_OBJECT(tab->box), "whole-live", g_strdup(live), g_free);
        replace(&tab->folder_filter, src->folder_filter);
    }
    render(tab);
}

static void copy_scope(struct page *tab, struct page *src, gboolean follow)
{
    gboolean marks = (src->type == files || src->type == search) && g_hash_table_size(src->marks);
    gboolean whole = (src->type == files || src->type == search) && cc_whole_marks(src);
    guint mode = whole                                           ? ALL_MARKS
                 : marks                                         ? MARKED
                 : src->type == files                            ? LOCAL
                 : src->type == compare || src->type == capacity ? CHECKED
                 : src->type == output                           ? VIRTUAL
                 : src->type == search ? (*src->id ? MATCHES : FIND_RESULTS)
                                       : WHOLE;
    guint grouping = tab->usage_mode, measure = tab->usage_measure;
    reset_scope(tab, mode | (follow ? FOLLOW : 0));
    if (follow && cc_usage_groups_enabled(tab)) {
        tab->usage_mode = grouping;
        tab->usage_measure = measure;
    }
    if (mode == ALL_MARKS) {
        cc_capture_matches(tab, src);
        if (src->type == files) {
            replace(&tab->selection_id, src->id);
            replace(&tab->path, src->path);
        }
    } else if (mode == MARKED) {
        GHashTableIter iter;
        gpointer value;
        g_autoptr(GHashTable) visible_marks = cc_visible_marks(src);
        g_hash_table_iter_init(&iter, visible_marks);
        while (g_hash_table_iter_next(&iter, &value, NULL)) {
            char *key = src->type == files && !*tab->id
                            ? g_strdup_printf("%s:%s", src->id, (char *)value)
                            : g_strdup(value);
            g_hash_table_add(tab->marks, key);
        }
        g_autofree char *current = selection_publication(src);
        if (!*current || g_strcmp0(current, src->publication)) {
            g_hash_table_remove_all(tab->marks);
        } else {
            tab->publication = selection_publication(tab);
        }
    } else if (mode == LOCAL) {
        replace(&tab->selection_id, src->id);
        replace(&tab->path, src->path);
        replace(&tab->folder_filter, src->folder_filter);
        if (g_object_get_data(G_OBJECT(src->box), "pending-only")) {
            tab->sort_key |= ELIGIBLE;
            cc_copy_filter(tab, src);
        }
    } else if (mode == CHECKED) {
        /* Persist the explicit inclusion set, so a new source cannot silently
         * enter a comparison that the user previously pinned. */
        for (guint i = 0; i < src->desk->sources->len; i++) {
            char **s = g_ptr_array_index(src->desk->sources, i);
            if (!g_hash_table_contains(src->omit, s[uuid])) {
                g_hash_table_add(tab->omit, g_strdup(s[uuid]));
            }
        }
    } else if (mode == MATCHES) {
        /* Only comparison kinds, dimensions, numeric values and UUIDs. */
        g_auto(GStrv) result = cc_result_scope(src);
        g_autofree char *scope = g_strjoinv(":", result + 1);
        replace(&tab->folder_filter, scope);
    } else if (mode == FIND_RESULTS) {
        g_autoptr(GString) query = search_expression(*src->path ? src->path : "? distinct:yes");
        replace(&tab->folder_filter, query->str);
    } else if (mode == VIRTUAL) {
        replace(&tab->path, src->path);
    }
    render(tab);
}

gboolean cc_usage_transferable(const struct page *p)
{
    if (!p)
        return FALSE;
    if (p->type == statistics) {
        const char *metric = cc_statistics_key(p->usage_mode);
        if (!metric || p->usage_scope >= N_SUBJECTS || p->usage_scope == ARCHIVE ||
            !strcmp(metric, "folders"))
            return FALSE;
        if (p->usage_scope == CHART_SCOPE) {
            g_auto(GStrv) chart = cc_captured_matches(p);
            return p->usage_mode && chart && g_strv_length(chart) >= 7 &&
                   strcmp(chart[6], "plan") &&
                   (strcmp(chart[6], "matches") || g_strcmp0(chart[7], "statistic"));
        }
        return !p->usage_mode || p->usage_scope != PLAN;
    }
    if (p->type == search) {
        return g_hash_table_size(p->marks) || *p->id ||
               g_object_get_data(G_OBJECT(p->header), "query");
    }
    return p->type == files || p->type == compare || p->type == capacity || p->type == output ||
           p->type == overview;
}

static struct page *visible(struct desk *d, int i)
{
    GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
    int selected = gtk_notebook_get_current_page(book);
    GtkWidget *w = selected < 0 ? NULL : gtk_notebook_get_nth_page(book, selected);
    return w ? g_object_get_data(G_OBJECT(w), "page") : NULL;
}

static gboolean resume_following(struct page *p)
{
    struct page *last = NULL;
    for (int i = 0; i < p->desk->n_groups; ++i) {
        struct page *candidate = visible(p->desk, i);
        if (candidate && candidate->type != statistics && cc_usage_transferable(candidate) &&
            (!last || candidate->visit_order > last->visit_order))
            last = candidate;
    }
    if (!last)
        return FALSE;
    copy_scope(p, last, TRUE);
    return TRUE;
}

void cc_usage_follow(struct page *p)
{
    struct desk *d = p->desk;
    if (d->restoring || d->loading || p->type == statistics || !cc_usage_transferable(p)) {
        return;
    }
    for (int i = 0; i < d->n_groups; ++i) {
        struct page *tab = visible(d, i);
        if (tab && tab->type == usage && !tab->pinned && !*tab->id && (tab->usage_scope & FOLLOW)) {
            copy_scope(tab, p, TRUE);
        }
    }
}

void cc_inspect_usage(struct page *p)
{
    if (!p || !cc_usage_transferable(p)) {
        if (p) {
            message(p->desk, "Choose Files, a search, a comparison or the virtual output.");
        }
        return;
    }
    if (p->type == statistics) {
        struct page *chart = cc_new_tab(p->desk, usage, NULL, main_group);
        if (chart)
            from_statistics(chart, p);
        return;
    }
    struct page *tab = show(p->desk, usage, p->type == files ? p->id : NULL, main_group);
    if (tab && tab->pinned)
        tab = cc_new_tab(p->desk, usage, p->type == files ? p->id : NULL, main_group);
    if (tab && tab != p) {
        copy_scope(tab, p, FALSE);
    }
}

static void inspect(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_inspect_usage(data);
}

void cc_usage_button(GtkWidget *box, struct page *p)
{
    GtkWidget *open = action(box, "Usage", "link", G_CALLBACK(inspect), p);
    gtk_widget_set_tooltip_text(
        open, "Measure this scope or all marked paths, including those outside the current view.");
}

static void switch_subject(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    guint mode = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "subject"));
    GtkWidget *menu = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    gtk_popover_popdown(GTK_POPOVER(menu));
    if (*p->id || p->pinned)
        p = cc_new_tab(p->desk, usage, NULL, main_group);
    p->pinned = FALSE;
    if ((mode & FOLLOW) && resume_following(p))
        return;
    reset_scope(p, mode);
    render(p);
}

static void pin(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    p->pinned = !p->pinned;
    if (p->usage_scope & FOLLOW) {
        if (p->pinned || !resume_following(p))
            render(p);
    } else {
        gtk_button_set_label(GTK_BUTTON(button), p->pinned ? "Unpin" : "Pin");
    }
}

static void candidates(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    p->sort_key ^= ELIGIBLE;
    cc_copy_filter(p, NULL);
    cc_usage_reset(p);
    render(p);
}

void cc_usage_order(struct page *p, guint order)
{
    p->sort_key = (p->sort_key & ELIGIBLE) | order;
    g_ptr_array_set_size(p->back, 0);
    g_object_set_data(G_OBJECT(p->box), "ancestors", NULL);
    render(p);
}

static void depth_changed(GtkSpinButton *spin, gpointer data)
{
    struct page *p = data;
    guint value = gtk_spin_button_get_value_as_int(spin);
    if (p->usage_depth != value) {
        p->usage_depth = value;
        render(p);
    }
}

void cc_usage_controls(struct page *p)
{
    if (!p->usage_scope && subject(p) == WHOLE) {
        p->usage_scope = WHOLE;
    }
    if (subject(p) >= SCOPE_COUNT) {
        caption(p->header, "gold", "Unknown scope");
        return;
    }
    if (p->usage_depth < 1 || p->usage_depth > 5) {
        p->usage_depth = 3;
        /* Open large project charts at the source boundary. Only an explicit
         * drill-down or a saved deeper view should rank millions of leaves. */
        if (!*p->id && (subject(p) == WHOLE || subject(p) == CHECKED)) {
            guint64 files_in_project = 0;
            for (guint i = 0; i < p->desk->sources->len; ++i) {
                char **source = g_ptr_array_index(p->desk->sources, i);
                files_in_project += g_ascii_strtoull(source[n_files], NULL, 10);
                if (files_in_project >= 1000000) {
                    p->usage_depth = 1;
                    break;
                }
            }
        }
    }
    if ((guint)(p->sort_key & ORDER_MASK) >= G_N_ELEMENTS(orders)) {
        p->sort_key = 0;
    }
    GtkWidget *picker = put(p->header, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(picker), !p->pinned && (p->usage_scope & FOLLOW)
                                                           ? "Following"
                                                           : names[subject(p)]);
    GtkWidget *menu = gtk_popover_new();
    GtkWidget *box = column(NULL, 4);
    cc_menu_content(menu, box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(picker), menu);
    g_object_set_data(G_OBJECT(p->header), "usage-menu", box);
    const guint actions[] = {WHOLE, VIRTUAL, WHOLE | FOLLOW};
    for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
        const char *title = actions[i] & FOLLOW ? "Follow navigation" : names[actions[i]];
        GtkWidget *choice = action(box, title, "link", G_CALLBACK(switch_subject), p);
        g_object_set_data(G_OBJECT(choice), "subject", GUINT_TO_POINTER(actions[i]));
    }
    if (subject(p) == CONTRIBUTORS) {
        g_auto(GStrv) details = cc_captured_matches(p);
        if (details && g_strv_length(details) >= 4) {
            caption(p->header, "strong", "%s", cc_statistics_metric(details[2]));
            caption(box, "sub", "%s    /    %s", details[3], cc_statistics_metric(details[2]));
            if (!strcmp(details[3], "contribution"))
                for (guint i = 4; details[i]; ++i) {
                    char **s = lookup(p->desk, details[i]);
                    caption(box, "sub", "%s    /    %s", i == 4 ? "Source" : "Reference",
                            s ? s[label] : details[i]);
                }
        }
    }
    caption(box, "sub", "Use Usage in Files, Find or Compare for a specific scope.");
    action(p->header, p->pinned ? "Unpin" : "Pin", "border", G_CALLBACK(pin), p);
    if (subject(p) != VIRTUAL) {
        GtkWidget *filter = action(p->header, p->sort_key & ELIGIBLE ? "Eligible" : "All", "border",
                                   G_CALLBACK(candidates), p);
        cc_shortcut_hint(p->desk, filter, "Include or exclude project rejections", "Ctrl+F",
                         CC_HINT_TOOLTIP);
    }
    if (g_object_get_data(G_OBJECT(p->box), "unsecured-mask"))
        caption(p->header, "gold", "Unsecured at Files check");
    if (!p->usage_mode) {
        GtkWidget *depth = put(p->header, gtk_spin_button_new_with_range(1, 5, 1), NULL);
        gtk_widget_set_tooltip_text(depth, "Chart depth    /    1 to 5 levels    /    [ and ]");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(depth), p->usage_depth);
        g_signal_connect(depth, "value-changed", G_CALLBACK(depth_changed), p);
    }
}

void cc_usage_open(struct page *p, const char *id, const char *path)
{
    if (subject(p) == VIRTUAL && p->usage_mode) {
        cc_usage_reveal_at(p, "", path);
        return;
    }
    if (!*id || !lookup(p->desk, id)) {
        message(p->desk, "Original source unavailable.");
        return;
    }
    g_object_set_data_full(G_OBJECT(p->box), "location-id", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(p->box), "location-path", g_strdup(path), g_free);
    replace(&p->desk->selected_id, id);
    replace(&p->desk->selected, path);
    show_preview(p->desk, TRUE);
}

/* Save the page boundary as well as the scroll position. A parent can have
 * millions of children. Loading the first page cannot restore a deep visit. */
struct visit {
    char *source, *path, *filter;
    double y;
};

static void free_visit(gpointer data)
{
    struct visit *v = data;
    g_free(v->source);
    g_free(v->path);
    g_free(v->filter);
    g_free(v);
}

void cc_usage_navigate(struct page *p, const char *id, const char *path)
{
    GPtrArray *history = g_object_get_data(G_OBJECT(p->box), "ancestors");
    if (!history) {
        history = g_ptr_array_new_with_free_func(free_visit);
        g_object_set_data_full(G_OBJECT(p->box), "ancestors", history,
                               (GDestroyNotify)g_ptr_array_unref);
    }
    const char *current_id = cc_usage_source(p);
    g_autofree char *to_id = g_strdup(id);
    g_autofree char *to_path = g_strdup(path);
    g_autofree char *child = g_strdup(p->path);
    gboolean descending =
        (*id && !*current_id) ||
        (*path && (!*child || (g_str_has_prefix(path, child) && path[strlen(child)] == '/')));
    if (descending) {
        struct visit *v = g_new0(struct visit, 1);
        v->source = g_strdup(current_id);
        v->path = g_strdup(child);
        v->filter = g_strdup(p->folder_filter);
        v->y = cc_usage_scroll(p);
        if (history->len == 128) {
            g_ptr_array_remove_index(history, 0);
        }
        g_ptr_array_add(history, v);
    }
    if (subject(p) == LOCAL && strcmp(child, path)) {
        replace(&p->folder_filter, "");
        const char *origin = g_object_get_data(G_OBJECT(p->box), "unsecured-root");
        if (origin && *origin && strcmp(origin, path) &&
            (!g_str_has_prefix(path, origin) || path[strlen(origin)] != '/')) {
            cc_copy_filter(p, NULL);
            message(p->desk, "Left the checked folder. Destination filter removed.");
        }
    }
    g_object_set_data(G_OBJECT(p->box), "location-id", NULL);
    g_object_set_data(G_OBJECT(p->box), "location-path", NULL);
    replace(&p->selection_id, to_id);
    replace(&p->path, to_path);
    p->offset = 0;
    g_ptr_array_set_size(p->back, 0);
    replace(&p->selection, "");
    if (!descending) {
        while (history->len) {
            struct visit *v = g_ptr_array_index(history, history->len - 1);
            gboolean found = !strcmp(v->source, to_id) && !strcmp(v->path, to_path);
            if (found) {
                replace(&p->folder_filter, v->filter);
                replace(&p->selection, child);
                p->offset = (guint64)MAX(v->y, 0);
            }
            g_ptr_array_remove_index(history, history->len - 1);
            if (found) {
                break;
            }
        }
    }
    render(p);
}

void cc_usage_reveal(struct page *p)
{
    const char *id = cc_usage_source(p);
    const char *selected = p->selection && *p->selection ? p->selection : NULL;
    /* Expanding a source inline keeps the combined root. Its selected file
     * has an exact catalog identity even when several sources share a path. */
    if (!*id && selected && subject(p) != VIRTUAL) {
        const char *source = g_object_get_data(G_OBJECT(p->box), "location-id");
        const char *path = g_object_get_data(G_OBJECT(p->box), "location-path");
        if (source && !g_strcmp0(selected, path))
            id = source;
    }
    cc_usage_reveal_at(p, id, selected);
}

void cc_usage_reveal_at(struct page *p, const char *id, const char *selection)
{
    gboolean virtual_tree = subject(p) == VIRTUAL;
    if (!virtual_tree && (!*id || !lookup(p->desk, id))) {
        message(p->desk, "Open a contributing source first.");
        return;
    }
    g_autofree char *folder = g_strdup(selection && !*selection ? "" : p->path);
    g_autofree char *selected = g_strdup(selection);
    g_autofree char *source = g_strdup(id);
    gboolean pinned = p->pinned;
    p->pinned = TRUE;
    struct page *tab = cc_new_tab(p->desk, virtual_tree ? output : files,
                                  virtual_tree ? NULL : source, main_group);
    if (tab) {
        replace(&tab->path, folder);
        if (selected && *selected) {
            g_autofree char *dir = g_path_get_dirname(selected);
            replace(&tab->path, strcmp(dir, ".") ? dir : "");
            replace(&tab->selection, selected);
            replace(&tab->selection_id, source);
            if (!virtual_tree) {
                g_autofree char *name = g_path_get_basename(selected);
                replace(&tab->folder_filter, name);
            }
        }
        render(tab);
    }
    p->pinned = pinned;
}

static void jump(GtkWidget *button, gpointer data)
{
    cc_usage_navigate(data, g_object_get_data(G_OBJECT(button), "source"),
                      g_object_get_data(G_OBJECT(button), "path"));
}

static void crumb(GtkWidget *line, struct page *p, const char *title, const char *id,
                  const char *path)
{
    GtkWidget *b = action(line, title, "link", G_CALLBACK(jump), p);
    g_object_set_data_full(G_OBJECT(b), "source", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(b), "path", g_strdup(path), g_free);
}

static void up_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_usage_key(data, GDK_KEY_BackSpace, 0);
}

static void breadcrumbs(struct page *p)
{
    GtkWidget *line = row(p->content, 6);
    const char *id = cc_usage_source(p);
    if (*p->path || (*id && subject(p) != LOCAL))
        action(line, "Up", "link", G_CALLBACK(up_clicked), p);
    if (subject(p) != LOCAL) {
        crumb(line, p, names[subject(p)], "", "");
    }
    char **s = lookup(p->desk, id);
    if (s) {
        crumb(line, p, s[label], id, "");
    }
    if (*p->path) {
        g_auto(GStrv) parts = g_strsplit(p->path, "/", -1);
        guint count = g_strv_length(parts);
        g_autoptr(GString) prefix = g_string_new(NULL);
        for (guint i = 0; parts[i]; ++i) {
            if (i) {
                g_string_append_c(prefix, '/');
            }
            g_string_append(prefix, parts[i]);
            if (i + 4 >= count) {
                crumb(line, p, parts[i], id, prefix->str);
            } else if (i + 5 == count) {
                crumb(line, p, "…", id, prefix->str);
            }
        }
    }
    if (subject(p) == MARKED) {
        caption(line, "gold", "%u marks including items outside the current view", g_hash_table_size(p->marks));
    } else if (subject(p) == CHECKED) {
        caption(line, "sub", "%u selected", g_hash_table_size(p->omit));
    } else if (subject(p) == LOCAL && p->folder_filter && *p->folder_filter) {
        stretch(caption(line, "mono", "Child names containing %s", p->folder_filter));
    } else if (*cc_usage_expression(p)) {
        stretch(caption(line, "mono", "%s", cc_usage_expression(p)));
    }
    if (p->sort_key & ELIGIBLE) {
        caption(line, "gold", "Project rejections excluded");
    }
}

static void tree_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    clear_box(p->content);
    breadcrumbs(p);
    if (error || !g_object_get_data(G_OBJECT(p->content), "usage-index")) {
        caption(p->content, "gold", "Incomplete    /    %s", error ? error : "No results");
        return;
    }
    cc_usage_render_tree(p, lines);
    report_menu(p, p->header);
}

static gboolean append_scope(struct page *p, GPtrArray *args)
{
    GHashTableIter iter;
    gpointer value;
    switch (subject(p)) {
    case LOCAL:
        if (p->folder_filter && *p->folder_filter) {
            g_ptr_array_add(args, g_strdup(p->folder_filter));
        }
        break;
    case CHECKED:
        g_hash_table_iter_init(&iter, p->omit);
        while (g_hash_table_iter_next(&iter, &value, NULL)) {
            g_ptr_array_add(args, g_strdup(value));
        }
        return g_hash_table_size(p->omit) > 0;
    case MARKED: {
        g_autofree char *current = selection_publication(p);
        if (!*current || g_strcmp0(current, p->publication)) {
            g_hash_table_remove_all(p->marks);
            return FALSE;
        }
        g_hash_table_iter_init(&iter, p->marks);
        while (g_hash_table_iter_next(&iter, &value, NULL)) {
            const char *key = value;
            if (*p->id) {
                g_ptr_array_add(args, g_strdup(p->id));
                g_ptr_array_add(args, g_strdup(key));
            } else {
                if (strlen(key) < 38 || key[36] != ':') {
                    return FALSE;
                }
                g_ptr_array_add(args, g_strndup(key, 36));
                g_ptr_array_add(args, g_strdup(key + 37));
            }
        }
        return g_hash_table_size(p->marks) > 0;
    }
    case CONTRIBUTORS:
    case ALL_MARKS: {
        g_auto(GStrv) result = cc_captured_matches(p);
        if (!result)
            return FALSE;
        for (guint i = 1; result[i]; ++i)
            g_ptr_array_add(args, g_strdup(result[i]));
        break;
    }
    case MATCHES: {
        if (!p->folder_filter || !*p->folder_filter)
            return FALSE;
        g_auto(GStrv) result = g_strsplit(p->folder_filter, ":", -1);
        for (guint i = 0; result[i]; ++i)
            g_ptr_array_add(args, g_strdup(result[i]));
        break;
    }
    case FIND_RESULTS:
        if (!p->folder_filter || !*p->folder_filter) {
            return FALSE;
        }
        g_ptr_array_add(args, g_strdup(p->folder_filter));
        break;
    }
    return TRUE;
}

void cc_capture_chart(struct page *tab, struct page *src)
{
    if (!cc_usage_groups_enabled(src))
        return;
    const char *id = cc_usage_source(src);
    const char *expression = cc_usage_expression(src);
    const char *bucket = src->usage_mode && src->selection ? src->selection : "";
    const char *values[] = {src->desk->snapshot,
                            *id ? id : "-",
                            src->path,
                            cc_usage_dimension(src),
                            src->sort_key & ELIGIBLE ? "eligible" : "all",
                            bucket,
                            *expression ? modes[FIND_RESULTS] : modes[subject(src)]};
    g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < G_N_ELEMENTS(values); ++i)
        g_ptr_array_add(args, g_strdup(values[i]));
    if (*expression)
        g_ptr_array_add(args, g_strdup(expression));
    else if (!append_scope(src, args))
        return;
    g_ptr_array_add(args, NULL);
    save_scope(tab, src, (char **)args->pdata);
    cc_copy_filter(tab, src);
}

gboolean cc_usage_scope_args(struct page *p, GPtrArray *args)
{
    if (!cc_usage_extended(p))
        return FALSE;
    g_ptr_array_add(args, g_strdup(modes[subject(p)]));
    return append_scope(p, args);
}

void cc_usage_start(struct page *p)
{
    if (subject(p) >= SCOPE_COUNT) {
        caption(p->content, "gold", "Select an available scope");
        return;
    }
    struct desk *d = p->desk;
    const char *id = cc_usage_source(p);
    g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
    g_autofree char *depth = g_strdup_printf("%u", p->usage_depth);
    g_autofree char *order = g_strconcat(p->sort_key & REVERSE_ORDER ? "reverse-" : "",
                                         orders[p->sort_key & ORDER_MASK], NULL);
    const char *expression = cc_usage_expression(p);
    const char *values[] = {d->cli,
                            "usage",
                            d->project,
                            "--tree",
                            depth,
                            order,
                            p->sort_key & ELIGIBLE ? "eligible" : "all",
                            "-",
                            *expression ? modes[FIND_RESULTS] : modes[subject(p)],
                            *id ? id : "-",
                            p->path};
    for (guint i = 0; i < G_N_ELEMENTS(values); ++i) {
        g_ptr_array_add(args, g_strdup(values[i]));
    }
    if (*expression) {
        g_ptr_array_add(args, g_strdup(expression));
    } else if (!append_scope(p, args)) {
        clear_box(p->content);
        caption(p->content, "gold", "Selection unavailable. Choose the scope again.");
        return;
    }
    g_ptr_array_add(args, NULL);
    submit(d, p, tree_ready, (const char **)args->pdata);
}

gboolean cc_usage_key(struct page *p, guint key, GdkModifierType state)
{
    if (*p->id && !lookup(p->desk, p->id)) {
        return FALSE;
    }
    gboolean ctrl = state & GDK_CONTROL_MASK;
    gboolean alt = state & GDK_ALT_MASK;
    guint lower = gdk_keyval_to_lower(key);
    if (key == GDK_KEY_Escape && p->directory_request) {
        stop_directory(p);
        message(p->desk, "Stopping Disk Usage…");
    } else if (ctrl && !alt && lower == GDK_KEY_f && subject(p) != VIRTUAL) {
        candidates(NULL, p);
    } else if (!ctrl && !alt && (key == GDK_KEY_r || key == GDK_KEY_t)) {
        GtkWidget *button = g_object_get_data(G_OBJECT(p->header), "chart-toggle");
        if (!button || p->directory_request)
            return FALSE;
        if ((key == GDK_KEY_t) != p->usage_treemap) {
            g_signal_emit_by_name(button, "clicked");
        }
    } else if (ctrl && alt && (key == GDK_KEY_Page_Down || key == GDK_KEY_Page_Up)) {
        const char *id = g_object_get_data(G_OBJECT(p->box), "location-id");
        const char *path = g_object_get_data(G_OBJECT(p->box), "location-path");
        if (id && path && lookup(p->desk, id)) {
            replace(&p->desk->selected_id, id);
            replace(&p->desk->selected, path);
            g_autofree char *request_id = g_strconcat(id, ":", path, NULL);
            struct page *detail = show_preview(p->desk, TRUE);
            if (detail && !detail->pinned) {
                g_object_set_data_full(G_OBJECT(detail->box), "location-request",
                                       g_steal_pointer(&request_id), g_free);
                g_object_set_data(G_OBJECT(detail->box), "location-key", GUINT_TO_POINTER(key));
            }
        } else {
            message(p->desk, "Select a file for its current locations.");
        }
    } else if (p->usage_mode) {
        return FALSE;
    } else if (alt && !ctrl && key == GDK_KEY_Left) {
        GPtrArray *history = g_object_get_data(G_OBJECT(p->box), "ancestors");
        if (!history || !history->len)
            return cc_usage_key(p, GDK_KEY_BackSpace, 0);
        const struct visit *previous = g_ptr_array_index(history, history->len - 1);
        cc_usage_navigate(p, previous->source, previous->path);
    } else if (cc_usage_tree_key(p, key, state)) {
        return TRUE;
    } else if (ctrl && alt && (lower == GDK_KEY_l || lower == GDK_KEY_c || lower == GDK_KEY_w)) {
        cc_usage_chart_action(p, lower);
    } else if (alt) {
        return FALSE;
    } else if (ctrl && lower == GDK_KEY_s) {
        if (state & GDK_SHIFT_MASK) {
            cc_usage_order(p, (p->sort_key ^ REVERSE_ORDER) & (REVERSE_ORDER | ORDER_MASK));
        } else {
            cc_usage_chart_action(p, lower);
        }
    } else if (!ctrl && key == GDK_KEY_F3) {
        cc_usage_reveal(p);
    } else if (ctrl && key == GDK_KEY_Home) {
        cc_usage_navigate(p, subject(p) == LOCAL ? cc_usage_source(p) : "", "");
    } else if (ctrl && (key == GDK_KEY_Page_Down || key == GDK_KEY_Page_Up)) {
        GtkWidget *list = g_object_get_data(G_OBJECT(p->content), "usage-scroll");
        if (!p->directory_request && list) {
            GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(list));
            double direction = key == GDK_KEY_Page_Down ? 1 : -1;
            gtk_adjustment_set_value(y, gtk_adjustment_get_value(y) +
                                           direction * gtk_adjustment_get_page_increment(y));
        }
    } else if (!ctrl && key == GDK_KEY_BackSpace) {
        g_autofree char *dir = g_path_get_dirname(p->path);
        if (!*p->path && subject(p) != LOCAL) {
            cc_usage_navigate(p, "", "");
        } else {
            cc_usage_navigate(p, cc_usage_source(p), strcmp(dir, ".") ? dir : "");
        }
    } else if (!ctrl && (key == GDK_KEY_bracketleft || key == GDK_KEY_bracketright)) {
        int depth = p->usage_depth;
        p->usage_depth = CLAMP(depth + (key == GDK_KEY_bracketleft ? -1 : 1), 1, 5);
        render(p);
    } else {
        return FALSE;
    }
    return TRUE;
}
