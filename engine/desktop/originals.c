#include "row_window.h"
#include "ui.h"

static const char *const rules[] = {"metadata", "name", "path"};

enum { priority_count = 4 };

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
    for (guint i = 0; i < priority_count; i++) {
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

static void prefer(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    if (p->desk->busy || p->desk->loading) {
        message(p->desk, "Wait for the project to finish updating.");
        return;
    }
    request(p->desk, NULL, changed, "prefer", p->desk->project, p->path, id, path, NULL);
}

static void propose(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkWidget *confirm = g_object_get_data(G_OBJECT(p->header), "confirmation");
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *path = g_object_get_data(G_OBJECT(button), "path");
    char **s = lookup(p->desk, id);
    clear_box(confirm);
    caption(confirm, "gold", "Take metadata from %s    /    %s", s ? s[label] : id, path);
    caption(confirm, "sub",
            "Keep the output name and content. Any current approval will be withdrawn.");
    GtkWidget *apply = action(confirm, "Use this original", "primary", G_CALLBACK(prefer), p);
    g_object_set_data_full(G_OBJECT(apply), "source", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(apply), "path", g_strdup(path), g_free);
}

static void results(struct desk *d, struct page *p, char **lines, const char *error)
{
    if (!cc_rows_fetched(p))
        clear_box(p->content);
    g_auto(GStrv) h = !error && lines && *lines ? fields(*lines, 5) : NULL;
    if (!h || strcmp(h[0], "originals")) {
        caption(p->content, "gold", "%s", error ? error : "Originals unavailable");
        return;
    }
    if (!cc_rows_fetched(p)) {
        char **selected = lookup(d, h[2]);
        g_autofree char *bytes = size_text(h[4]);
        caption(p->content, "strong", "Selected    /    %s    /    %s",
                selected ? selected[label] : h[2], h[3]);
        caption(p->content, "sub",
                "%s    ·    %s locations    ·    Identical content may be read from a different "
                "eligible source.",
                bytes, h[1]);
        GtkWidget *confirm = column(p->content, 6);
        g_object_set_data(G_OBJECT(p->header), "confirmation", confirm);
    }
    GtkWidget *batch = column(NULL, 10);
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 8);
        if (!f || strcmp(f[0], "origin"))
            continue;
        char **s = lookup(d, f[1]);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 8);
        stretch(caption(line, "strong", "%s    /    %s", s ? s[label] : f[1], f[2]));
        gboolean chosen = !strcmp(f[3], "selected"), rejected = !strcmp(f[3], "rejected");
        caption(line, chosen ? "mint" : rejected ? "gold" : "sub", "%s", f[3]);
        if (!chosen && !rejected && strcmp(f[3], "partial") && s) {
            GtkWidget *b = action(line, "Review choice", "border", G_CALLBACK(propose), p);
            g_object_set_data_full(G_OBJECT(b), "source", g_strdup(f[1]), g_free);
            g_object_set_data_full(G_OBJECT(b), "path", g_strdup(f[2]), g_free);
        }
        caption(record, "link", "%s", f[7]);
        caption(record, "mono", "Mode %s    /    Modified %s ns    /    Attributes %s B", f[4],
                f[5], f[6]);
    }
    cc_rows_present(p, p->content, batch, g_ascii_strtoull(h[1], NULL, 10), browse_origins);
}

/* A location may scroll out of the GTK window before Apply. Keep only
 * checked proposals, keyed by their exact output path. */
static void check_original(GtkCheckButton *item, gpointer data)
{
    GHashTable *choices = data;
    char **entry = g_object_get_data(G_OBJECT(item), "proposal");
    if (gtk_check_button_get_active(item))
        g_hash_table_replace(choices, g_strdup(entry[1]), g_strdupv(entry));
    else
        g_hash_table_remove(choices, entry[1]);
}

static void apply_preferences(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    if (d->busy || d->loading ||
        g_strcmp0(d->snapshot, g_object_get_data(G_OBJECT(button), "snapshot"))) {
        message(d, "The project changed. Rank the current plan again.");
        return;
    }
    GHashTable *choices = g_object_get_data(G_OBJECT(button), "choices");
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "prefer-many");
    g_ptr_array_add(args, d->project);
    GHashTableIter iter;
    gpointer value;
    g_hash_table_iter_init(&iter, choices);
    while (g_hash_table_iter_next(&iter, NULL, &value)) {
        char **entry = value;
        g_ptr_array_add(args, entry[1]);
        g_ptr_array_add(args, entry[5]);
        g_ptr_array_add(args, entry[6]);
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
    if (!cc_rows_fetched(p))
        clear_box(p->content);
    g_auto(GStrv) h = !error && lines && *lines ? fields(*lines, 2) : NULL;
    if (!h || strcmp(h[0], "review")) {
        caption(p->content, "gold", "%s", error ? error : "Originals unavailable");
        return;
    }
    GtkWidget *apply = g_object_get_data(G_OBJECT(p->header), "apply-originals");
    if (!cc_rows_fetched(p)) {
        caption(p->content, "strong", "Review preferred originals    /    %s placements", h[1]);
        caption(p->content, "sub",
                "Only checked rows change. Output paths and content stay fixed.");
        caption(p->content, "gold",
                "Changing metadata withdraws approval. Ties need individual review.");
        GtkWidget *nav = row(p->content, 8);
        apply =
            action(nav, "Use checked originals", "primary", G_CALLBACK(apply_preferences), p);
        action(nav, "Cancel", "border", G_CALLBACK(mode_clicked), p);
        GHashTable *options = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                                    (GDestroyNotify)g_strfreev);
        g_object_set_data_full(G_OBJECT(apply), "choices", options, (GDestroyNotify)g_hash_table_unref);
        gtk_widget_set_sensitive(apply, FALSE);
        g_object_set_data_full(G_OBJECT(apply), "snapshot", g_strdup(d->snapshot), g_free);
        g_object_set_data(G_OBJECT(p->header), "apply-originals", apply);
    }
    GHashTable *choices = g_object_get_data(G_OBJECT(apply), "choices");
    GtkWidget *batch = column(NULL, 10);
    for (guint i = 1; lines[i]; i++) {
        g_auto(GStrv) entry = fields(lines[i], 11);
        if (!entry || strcmp(entry[0], "choice")) {
            continue;
        }
        char **from = lookup(d, entry[3]);
        char **to = lookup(d, entry[5]);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 6);
        gboolean offer = !strcmp(entry[2], "offer");
        GtkWidget *check = put(line, gtk_check_button_new(), NULL);
        gtk_widget_set_sensitive(check, offer);
        gtk_widget_set_tooltip_text(check, "Use this proposed original");
        stretch(caption(line, "strong", "/%s", entry[1]));
        caption(line, offer ? "mint" : "sub", "%s", entry[2]);
        GtkWidget *review = action(line, "Inspect", "border", G_CALLBACK(inspect_originals), p);
        g_object_set_data_full(G_OBJECT(review), "dest", g_strdup(entry[1]), g_free);
        caption(record, "mono", "%s / %s    →    %s / %s", from ? from[label] : entry[3],
                entry[4], to ? to[label] : entry[5], entry[6]);
        caption(record, "sub",
                "%s    /    Mode %s    /    Modified %s ns    /    Attributes %s B", entry[10],
                entry[7], entry[8], entry[9]);
        if (offer) {
            gtk_widget_set_sensitive(apply, TRUE);
            gtk_check_button_set_active(GTK_CHECK_BUTTON(check),
                                        g_hash_table_contains(choices, entry[1]));
            g_object_set_data_full(G_OBJECT(check), "proposal", g_steal_pointer(&entry),
                                   (GDestroyNotify)g_strfreev);
            g_signal_connect(check, "toggled", G_CALLBACK(check_original), choices);
        }
    }
    guint64 total = g_ascii_strtoull(h[1], NULL, 10);
    cc_rows_present(p, p->content, batch, total, browse_origins);
    if (total <= 100 && !gtk_widget_get_sensitive(apply))
        caption(p->content, "sub", "No unambiguous replacements.");
}

static void browse_origins(struct page *p, GtkWidget *list, guint64 first)
{
    (void)list;
    struct desk *d = p->desk;
    gboolean batch = g_object_get_data(G_OBJECT(p->box), "original-batch") != NULL;
    const char *rule = p->selection && *p->selection ? p->selection : "metadata";
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    if (batch) {
        request(d, p, batch_results, "review-originals", d->project, rule, offset, "100", NULL);
    } else {
        request(d, p, results, "originals", d->project, p->path, rule, offset, "100", NULL);
    }
}

void originals_page(struct page *p)
{
    struct desk *d = p->desk;
    gboolean batch = g_object_get_data(G_OBJECT(p->box), "original-batch") != NULL;
    caption(p->header, "strong", "Preferred original");
    stretch(caption(p->header, "mono", "/%s", batch ? "" : p->path));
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
    GtkWidget *box = column(NULL, 6);
    cc_menu_content(popover, box);
    caption(box, "small", "FIRST PRIORITY TO LAST");
    const char *rule = p->selection && *p->selection ? p->selection : "metadata";
    g_auto(GStrv) parts = g_strsplit(rule, ",", -1);
    guint n = g_strv_length(parts);
    GtkDropDown **lists = g_new0(GtkDropDown *, priority_count);
    g_autoptr(GString) summary = g_string_new("");
    for (guint i = 0; i < priority_count; i++) {
        GtkWidget *list =
            put(box, gtk_drop_down_new(G_LIST_MODEL(g_object_ref(names)), NULL), NULL);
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
