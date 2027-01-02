#include "marks.h"
#include "row_window.h"
#include "ccurate/review_reply.h"

/* A saved path is a navigation hint until the current table confirms
 * both the source and the occurrence. Marks have a separate scope. */
gboolean cc_visible_selection(const struct page *p)
{
    if (!p->table || !p->selection || !*p->selection || !p->selection_id)
        return FALSE;
    for (GtkWidget *w = gtk_widget_get_first_child(p->table); w;
         w = gtk_widget_get_next_sibling(w)) {
        if (!g_strcmp0(p->selection, g_object_get_data(G_OBJECT(w), "mark-path")) &&
            !g_strcmp0(p->selection_id, g_object_get_data(G_OBJECT(w), "mark-source")))
            return cc_row_visible(w);
    }
    return FALSE;
}

GStrv cc_plain_scope(const struct page *p)
{
    GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup(p->desk->snapshot));
    if (p->type == files) {
        g_ptr_array_add(args, g_strdup("directory"));
        g_ptr_array_add(args, g_strdup(p->id));
        g_ptr_array_add(args, g_strdup(p->path));
        g_ptr_array_add(args, g_strdup(p->folder_filter ? p->folder_filter : ""));
        gboolean eligible = g_object_get_data(G_OBJECT(p->box), "pending-only") != NULL;
        g_ptr_array_add(args, g_strdup(eligible ? "unsecured" : "all"));
        const char *target = g_object_get_data(G_OBJECT(p->box), "unsecured-target");
        if (eligible && target) {
            const char *stamp = g_object_get_data(G_OBJECT(p->box), "unsecured-token");
            g_ptr_array_add(args, g_strdup(target));
            g_ptr_array_add(args, g_strdup(stamp ? stamp : "none"));
        }
    } else if (*p->id && g_str_has_prefix(p->path, "@groups:")) {
        g_auto(GStrv) parts = g_strsplit(p->path, ":", -1);
        g_ptr_array_add(args, g_strdup("groups"));
        for (guint i = 1; parts[i]; ++i)
            g_ptr_array_add(args, g_strdup(parts[i]));
    } else if (*p->id) {
        g_ptr_array_add(args, g_strdup(*p->path ? "pair" : "single"));
        g_ptr_array_add(args, g_strdup(p->id));
        if (*p->path)
            g_ptr_array_add(args, g_strdup(p->path));
    } else if (*p->path) {
        g_ptr_array_add(args, g_strdup("search"));
        g_ptr_array_add(args, g_string_free(search_expression(p->path), FALSE));
    } else if (p->desk->unavailable) {
        g_ptr_array_add(args, g_strdup("groups"));
        g_ptr_array_add(args, g_strdup("min-sources"));
        g_ptr_array_add(args, g_strdup("1"));
        for (guint i = 0; i < p->desk->sources->len; ++i) {
            char **s = g_ptr_array_index(p->desk->sources, i);
            if (g_strcmp0(s[field_count], "missing"))
                g_ptr_array_add(args, g_strdup(s[uuid]));
        }
    } else {
        g_ptr_array_add(args, g_strdup("content"));
    }
    g_ptr_array_add(args, NULL);
    return (GStrv)g_ptr_array_free(args, FALSE);
}

void cc_marks_reset(struct page *p)
{
    g_object_set_data(G_OBJECT(p->box), "whole-match", NULL);
    g_object_set_data(G_OBJECT(p->box), "whole-exceptions", NULL);
    g_object_set_data(G_OBJECT(p->box), "selecting-all", NULL);
    g_object_set_data(G_OBJECT(p->review), "hidden-ok", NULL);
}

char **cc_whole_marks(struct page *p)
{
    return g_object_get_data(G_OBJECT(p->box), "whole-match");
}

static gboolean same_scope(const struct page *p, char **scope)
{
    if (!scope)
        return FALSE;
    g_auto(GStrv) current = cc_plain_scope(p);
    for (guint i = 0;; ++i) {
        if (g_strcmp0(current[i], scope[i]))
            return FALSE;
        if (!scope[i])
            return TRUE;
    }
}

gboolean cc_whole_valid(struct page *p)
{
    return same_scope(p, cc_whole_marks(p));
}

static GHashTable *exceptions(const struct page *p)
{
    return g_object_get_data(G_OBJECT(p->box), "whole-exceptions");
}

guint cc_whole_excluded(const struct page *p)
{
    GHashTable *set = exceptions(p);
    return set ? g_hash_table_size(set) : 0;
}

guint64 cc_whole_count(const struct page *p)
{
    guint64 *matches = g_object_get_data(G_OBJECT(p->box), "result-count");
    guint omitted = cc_whole_excluded(p);
    return matches && *matches > omitted ? *matches - omitted : 0;
}

gboolean cc_whole_active(const struct page *p, const char *path)
{
    GHashTable *set = exceptions(p);
    return !set || !g_hash_table_contains(set, path);
}

void cc_whole_toggle(struct page *p, const char *path, gboolean active)
{
    GHashTable *set = exceptions(p);
    if (!set) {
        set = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        g_object_set_data_full(G_OBJECT(p->box), "whole-exceptions", set,
                               (GDestroyNotify)g_hash_table_unref);
    }
    if (active)
        g_hash_table_remove(set, path);
    else
        g_hash_table_add(set, g_strdup(path));
}

/* The underlying filter stays immutable. Sort just the exception keys to
 * make review, confirmation and resumed manual checks byte-identical. */
GStrv cc_result_scope(const struct page *p)
{
    GStrv base = cc_plain_scope(p);
    guint n = cc_whole_excluded(p);
    if (!n)
        return base;
    GPtrArray *args = g_ptr_array_new();
    g_ptr_array_add(args, base[0]);
    g_ptr_array_add(args, g_strdup("--except"));
    g_ptr_array_add(args, g_strdup_printf("%u", n));
    GList *keys = g_list_sort(g_hash_table_get_keys(exceptions(p)), (GCompareFunc)g_strcmp0);
    for (GList *it = keys; it; it = it->next)
        g_ptr_array_add(args, p->type == files ? g_strconcat(p->id, ":", it->data, NULL)
                                               : g_strdup(it->data));
    g_list_free(keys);
    for (guint i = 1; base[i]; ++i)
        g_ptr_array_add(args, base[i]);
    g_free(base);
    g_ptr_array_add(args, NULL);
    return (GStrv)g_ptr_array_free(args, FALSE);
}

/* Never recreate live destination evidence from a layout. Preserve raw
 * bytes, scope and omissions together, rejecting incomplete states as a unit. */
void cc_whole_save(GKeyFile *key, const char *section, const struct page *p)
{
    char **base = g_object_get_data(G_OBJECT(p->box), "whole-match");
    if (!base || !same_scope(p, base) || g_object_get_data(G_OBJECT(p->box), "unsecured-target"))
        return;
    g_auto(GStrv) scope = cc_result_scope(p);
    g_autoptr(GString) packed = g_string_new(NULL);
    for (guint i = 0; scope[i]; ++i)
        g_string_append_len(packed, scope[i], strlen(scope[i]) + 1);
    g_autofree char *data = g_base64_encode((const guchar *)packed->str, packed->len);
    g_autofree char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA256, data, -1);
    g_key_file_set_string(key, section, "whole-scope", data);
    g_key_file_set_string(key, section, "whole-check", sum);
}

gboolean cc_whole_restore(GKeyFile *key, const char *section, struct page *p)
{
    g_autofree char *data = g_key_file_get_string(key, section, "whole-scope", NULL);
    if (!data || !*data || (p->type != search && p->type != files))
        return FALSE;
    g_autofree char *saved = g_key_file_get_string(key, section, "whole-check", NULL);
    g_autofree char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA256, data, -1);
    if (g_strcmp0(saved, sum))
        return FALSE;
    gsize length = 0;
    g_autofree guchar *raw = g_base64_decode(data, &length);
    if (!length || raw[length - 1])
        return FALSE;
    g_autoptr(GPtrArray) words = g_ptr_array_new();
    for (gsize i = 0; i < length; i += strlen((char *)raw + i) + 1)
        g_ptr_array_add(words, raw + i);
    if (words->len < 2)
        return FALSE;
    g_ptr_array_add(words, NULL);
    char **scope = (char **)words->pdata;
    if (g_strcmp0(scope[0], p->desk->snapshot))
        return FALSE;
    guint first = 1;
    g_autoptr(GHashTable) omitted = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    if (!strcmp(scope[1], "--except")) {
        guint64 count;
        if (words->len < 6 ||
            !g_ascii_string_to_unsigned(scope[2], 10, 1, words->len - 5, &count, NULL))
            return FALSE;
        first = 3 + (guint)count;
        for (guint i = 3; i < first; ++i) {
            const char *path = scope[i];
            if (strlen(path) < 38 || path[36] != ':' ||
                (p->type == files && strncmp(p->id, path, 36)))
                return FALSE;
            if (!g_hash_table_add(omitted, g_strdup(path + (p->type == files ? 37 : 0))))
                return FALSE;
        }
    }
    g_auto(GStrv) base = cc_plain_scope(p);
    if (!g_strv_equal((const char *const *)base + 1, (const char *const *)scope + first))
        return FALSE;
    g_object_set_data_full(G_OBJECT(p->box), "whole-match", g_steal_pointer(&base),
                           (GDestroyNotify)g_strfreev);
    g_object_set_data_full(G_OBJECT(p->box), "whole-exceptions", g_steal_pointer(&omitted),
                           (GDestroyNotify)g_hash_table_unref);
    return TRUE;
}

void cc_validate_whole(struct page *p)
{
    if (cc_whole_marks(p) && !same_scope(p, cc_whole_marks(p))) {
        cc_marks_reset(p);
        message(p->desk, "Whole selection cleared because the applied scope or project changed.");
    }
}

void cc_marks_validate(struct page *p)
{
    cc_validate_whole(p);
    g_object_set_data(G_OBJECT(p->box), "selecting-all", NULL);
    gpointer recover = g_object_steal_data(G_OBJECT(p->box), "recover-all");
    g_object_set_data(G_OBJECT(p->review), "hidden-ok", recover);
}

/* No path from a late or incomplete response enters the tab's selection.
 * Check the same snapshot used for the count and keep the prior page live. */
static void ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    g_auto(GStrv) scope = g_object_steal_data(G_OBJECT(p->box), "selecting-all");
    guint64 *count = g_object_get_data(G_OBJECT(p->box), "result-count");
    p->impact_pending = FALSE;
    g_object_set_data(G_OBJECT(p->header), "directory-progress", NULL);
    gtk_widget_set_visible(p->review, FALSE);
    if (error || !reply || reply->kind != CC_REVIEW_MARKS ||
        g_strcmp0(reply->snapshot, d->snapshot) || !count || !p->table ||
        !same_scope(p, scope) || g_hash_table_size(p->marks) || cc_whole_marks(p)) {
        message(d, error ? error : "Scope changed. Review the current results.");
        return;
    }
    if (!cc_result_applied(p))
        return;
    if (reply->marks.whole) {
        g_object_set_data_full(G_OBJECT(p->box), "whole-match", g_steal_pointer(&scope),
                               (GDestroyNotify)g_strfreev);
        render(p);
        return;
    }
    g_autoptr(GHashTable) marked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (size_t i = 0; i < reply->marks.count; ++i) {
        const struct cc_review_mark *item = reply->marks.items + i;
        if (!lookup(d, item->uuid) || (p->type == files && strcmp(p->id, item->uuid)) ||
            !item->path || !*item->path) {
            message(d, "Results changed. Apply the filter and check the new count.");
            return;
        }
        char *key = p->type == files ? g_strdup(item->path)
                                     : g_strconcat(item->uuid, ":", item->path, NULL);
        g_hash_table_add(marked, key);
    }
    if (reply->marks.count != *count || g_hash_table_size(marked) != *count) {
        message(d, "Results changed. Apply the filter and check the new count.");
        return;
    }
    g_hash_table_unref(p->marks);
    p->marks = g_steal_pointer(&marked);
    replace(&p->batch_dest, d->dest);
    g_object_set_data(G_OBJECT(p->box), "recover-all", GINT_TO_POINTER(1));
    render(p);
}

gboolean cc_result_applied(struct page *p)
{
    for (GtkWidget *w = gtk_widget_get_first_child(p->header); w;
         w = gtk_widget_get_next_sibling(w)) {
        if (!GTK_IS_ENTRY(w))
            continue;
        const char *applied = p->type == search ? p->path : p->folder_filter;
        if (strcmp(gtk_editable_get_text(GTK_EDITABLE(w)), applied ? applied : "")) {
            message(p->desk, "Press Enter to apply the edited filter first.");
            return FALSE;
        }
    }
    return TRUE;
}

void cc_mark_matches(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkWidget *menu = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    if (menu)
        gtk_popover_popdown(GTK_POPOVER(menu));
    guint64 *count = g_object_get_data(G_OBJECT(p->box), "result-count");
    if (p->desk->busy || p->desk->loading || p->impact_pending || !p->table || !count || !*count ||
        g_object_get_data(G_OBJECT(p->review), "all-files") || g_hash_table_size(p->marks) ||
        cc_whole_marks(p)) {
        message(p->desk, "Apply a nonempty result and clear prior marks first.");
        return;
    }
    if (!cc_result_applied(p))
        return;
    GStrv scope = cc_plain_scope(p);
    /* Large scopes remain constant-size even on the first and last pages of
     * an index with millions of paths. No full result scan on this action. */
    if (*count > 512) {
        g_object_set_data_full(G_OBJECT(p->box), "whole-match", scope, (GDestroyNotify)g_strfreev);
        render(p);
        return;
    }
    g_object_set_data_full(G_OBJECT(p->box), "selecting-all", scope, (GDestroyNotify)g_strfreev);
    p->impact_pending = TRUE;
    p->impact_valid = FALSE;
    gtk_widget_set_visible(p->review, TRUE);
    gtk_label_set_text(GTK_LABEL(p->summary), "Marking all matches…");
    g_object_set_data(G_OBJECT(p->header), "directory-progress", p->summary);
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, p->desk->cli);
    g_ptr_array_add(args, "scope");
    g_ptr_array_add(args, p->desk->project);
    g_ptr_array_add(args, "--mark");
    for (guint i = 1; scope[i]; ++i)
        g_ptr_array_add(args, scope[i]);
    g_ptr_array_add(args, NULL);
    submit(p->desk, p, ready, (const char **)args->pdata);
}

gboolean cc_include_hidden(const struct page *p)
{
    return g_object_get_data(G_OBJECT(p->review), "hidden-ok") != NULL;
}

gboolean cc_marks_ready(struct page *p)
{
    if (cc_whole_marks(p)) {
        message(p->desk,
                "Use F5 to review marked matches or clear them before a path-only operation.");
        return FALSE;
    }
    if (cc_hidden_marks(p) && !cc_include_hidden(p)) {
        message(p->desk, "Choose Include hidden or Keep visible only in this tab first.");
        return FALSE;
    }
    return TRUE;
}

GHashTable *cc_visible_marks(struct page *p)
{
    if (cc_include_hidden(p))
        return g_hash_table_ref(p->marks);
    GHashTable *visible = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GtkWidget *first = p->table ? gtk_widget_get_first_child(p->table) : NULL;
    for (GtkWidget *w = first; w; w = gtk_widget_get_next_sibling(w)) {
        GtkWidget *check = g_object_get_data(G_OBJECT(w), "mark-check");
        const char *key = check ? g_object_get_data(G_OBJECT(check), "path") : NULL;
        if (key && g_hash_table_contains(p->marks, key) && cc_row_visible(w))
            g_hash_table_add(visible, g_strdup(key));
    }
    return visible;
}
