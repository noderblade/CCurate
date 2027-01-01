#include "marks.h"

static const char *selected_source(struct page *p)
{
    if (p->type == curation)
        return p->id;
    return (p->type == preview || p->type == file_details) ? p->path : p->selection_id;
}

static const char *selected_path(struct page *p)
{
    return p->type == curation ? p->path : p->selection;
}

static gboolean has_path(struct page *p)
{
    const char *id = selected_source(p), *path = selected_path(p);
    if (id && *id && path && *path && lookup(p->desk, id) &&
        ((p->type != files && p->type != search) || cc_visible_selection(p)))
        return TRUE;
    message(p->desk, "Select a file or folder first");
    return FALSE;
}

void review_action(struct page *p, const char *verb, const char *state)
{
    if (!has_path(p))
        return;
    /* Preserve pending page requests on failure. Successful mutations
     * request a new project revision and refresh all interested tabs. */
    request(p->desk, NULL, changed, verb, p->desk->project, selected_source(p), selected_path(p),
            state, NULL);
}

static void open_item(struct desk *d, const char *id, const char *path)
{
    struct page *tab = show(d, curation, id, main_group);
    replace(&tab->path, path);
    tab->offset = 0;
    render(tab);
}

void inspect_decisions(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    if (has_path(p))
        open_item(p->desk, selected_source(p), selected_path(p));
}

static void toggle_state(GtkWidget *button, gpointer data)
{
    review_action(data, g_object_get_data(G_OBJECT(button), "verb"),
                  g_object_get_data(G_OBJECT(button), "state"));
}

static void toggle(GtkWidget *parent, struct page *p, const char *text, const char *verb,
                   gboolean set)
{
    GtkWidget *b = action(parent, text, "border", G_CALLBACK(toggle_state), p);
    g_object_set_data(G_OBJECT(b), "verb", (gpointer)verb);
    g_object_set_data(G_OBJECT(b), "state", set ? "on" : "off");
}

static void set_label(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *verb = g_object_get_data(G_OBJECT(button), "verb");
    const char *name = g_object_get_data(G_OBJECT(button), "name");
    const char *scope = g_object_get_data(G_OBJECT(button), "scope");
    const char *change = name ? "off" : "on";
    if (!name) {
        name = gtk_editable_get_text(GTK_EDITABLE(p->entry));
        GtkWidget *selector = g_object_get_data(G_OBJECT(button), "selector");
        scope = gtk_drop_down_get_selected(GTK_DROP_DOWN(selector)) ? "content" : "path";
    }
    if (!name || !*name) {
        message(p->desk, "Enter a name for the tag or collection");
        return;
    }
    request(p->desk, NULL, changed, verb, p->desk->project, p->id, p->path, scope, name, change,
            NULL);
}

static void item_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = p->content;
    clear_box(box);
    g_auto(GStrv) state = !error && lines && lines[0] ? fields(lines[0], 3) : NULL;
    if (!state || strcmp(state[0], "state")) {
        caption(box, "gold", "%s", error ? error : "Decision state unavailable");
        return;
    }
    gboolean reviewed = atoi(state[1]), rejected = atoi(state[2]);
    char **source = lookup(d, p->id);
    caption(box, "small", "CURRENT PATH    /    %s", source ? source[label] : p->id);
    caption(box, "title", "%s", p->path);
    caption(box, rejected ? "gold" : "mint", "%s    ·    %s",
            reviewed ? "Reviewed" : "Awaiting review",
            rejected ? "Rejected" : "Eligible for review");
    GtkWidget *buttons = row(box, 8);
    toggle(buttons, p, reviewed ? "Mark unreviewed" : "Mark reviewed", "review", !reviewed);
    toggle(buttons, p, rejected ? "Restore eligibility" : "Reject in this project", "reject",
           !rejected);
    caption(box, "sub", "Rejection covers this path and its children. The source remains intact.");
    caption(box, "sub", "Restore an inherited rejection at its parent folder.");
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(box, "strong", "Tags and collections");
    caption(box, "sub",
            "Path labels stay with this location. Content labels follow verified copies with "
            "identical bytes.");
    GtkWidget *form = row(box, 8);
    p->entry = input(form, "Label name", NULL);
    const char *scopes[] = {"This path", "Verified content", NULL};
    GtkWidget *scope = put(form, gtk_drop_down_new_from_strings(scopes), NULL);
    for (guint i = 0; i < 2; ++i) {
        GtkWidget *add =
            action(form, i ? "Add to collection" : "Add tag", "border", G_CALLBACK(set_label), p);
        g_object_set_data(G_OBJECT(add), "verb", i ? "collection" : "tag");
        g_object_set_data(G_OBJECT(add), "selector", scope);
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) label_row = fields(lines[i], 3);
        if (!label_row)
            continue;
        GtkWidget *line = row(box, 10);
        caption(line, "small", "%s   /   %s", label_row[0], label_row[1]);
        stretch(caption(line, "strong", "%s", label_row[2]));
        GtkWidget *remove = action(line, "Remove", "border", G_CALLBACK(set_label), p);
        g_object_set_data_full(G_OBJECT(remove), "verb", g_strdup(label_row[0]), g_free);
        g_object_set_data_full(G_OBJECT(remove), "scope", g_strdup(label_row[1]), g_free);
        g_object_set_data_full(G_OBJECT(remove), "name", g_strdup(label_row[2]), g_free);
    }
}

static void set_goal(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkDropDown *list = g_object_get_data(G_OBJECT(button), "list");
    const char *choices[] = {"all", "subset", "decide"};
    guint goal = gtk_drop_down_get_selected(list);
    if (goal < G_N_ELEMENTS(choices))
        request(p->desk, NULL, changed, "set-goal", p->desk->project, choices[goal], NULL);
}

static void coverage_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->header), "stats");
    if (!box)
        return;
    clear_box(box);
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    for (char **it = lines; it && *it; ++it) {
        g_auto(GStrv) v = fields(*it, 3);
        if (!v)
            continue;
        GtkWidget *line = row(box, 10);
        stretch(caption(line, "strong", "%s", v[0]));
        caption(line, "mono", "%s", v[1]);
        g_autofree char *size = size_text(v[2]);
        gboolean unknown = !strcmp(v[0], "excluded") || !strcmp(v[0], "unavailable");
        caption(line, unknown ? "gold" : "link", "%s", unknown ? "Size unknown" : size);
    }
    caption(box, "sub", "Planning decisions describe intent. Verify the migration separately.");
}

static void coverage_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    GtkWidget *stats = g_object_get_data(G_OBJECT(p->header), "stats");
    clear_box(stats);
    caption(stats, "sub", "Checking distinct content and unresolved items…");
    request(p->desk, p, coverage_result, "coverage", p->desk->project, NULL);
}

static void member_clicked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    open_item(p->desk, g_object_get_data(G_OBJECT(button), "uuid"),
              g_object_get_data(G_OBJECT(button), "path"));
}

static void page_members(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (g_object_get_data(G_OBJECT(button), "next"))
        p->offset += 100;
    else
        p->offset -= MIN(p->offset, 100);
    render(p);
}

static void members_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    clear_box(p->content);
    if (error) {
        caption(p->content, "gold", "%s", error);
        return;
    }
    GtkWidget *nav = row(p->content, 8);
    if (p->offset)
        action(nav, "Previous", "border", G_CALLBACK(page_members), p);
    caption(nav, "sub", "Page %" G_GUINT64_FORMAT, p->offset / 100 + 1);
    guint n = 0;
    for (char **it = lines; it && *it; ++it) {
        g_auto(GStrv) v = fields(*it, 4);
        if (!v || strcmp(v[0], "match"))
            continue;
        if (++n > 100) {
            GtkWidget *next = action(nav, "Next", "border", G_CALLBACK(page_members), p);
            g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
            break;
        }
        char **source = lookup(d, v[1]);
        GtkWidget *line = row(p->content, 10);
        caption(line, "sub", "%s", source ? source[label] : v[1]);
        GtkWidget *view = stretch(action(line, v[2], "link", G_CALLBACK(member_clicked), p));
        g_object_set_data_full(G_OBJECT(view), "uuid", g_strdup(v[1]), g_free);
        g_object_set_data_full(G_OBJECT(view), "path", g_strdup(v[2]), g_free);
        g_autofree char *size = size_text(v[3]);
        caption(line, "mono", "%s", size);
    }
    if (!n)
        caption(p->content, "sub", "No current members on this page.");
}

static void select_label(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    replace(&p->path, g_object_get_data(G_OBJECT(button), "scope"));
    p->offset = 0;
    render(p);
}

static void labels_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    clear_box(p->content);
    g_auto(GStrv) first = !error && lines && lines[0] ? fields(lines[0], 2) : NULL;
    if (!first || strcmp(first[0], "goal")) {
        caption(p->content, "gold", "%s", error ? error : "Project decisions unavailable");
        return;
    }
    caption(p->content, "title", "%s", d->name);
    caption(p->content, "small", "PROJECT GOAL");
    GtkWidget *bar = row(p->content, 10);
    const char *names[] = {"All distinct content", "Selected subset", "Decide as I go", NULL};
    GtkWidget *choices = put(bar, gtk_drop_down_new_from_strings(names), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(choices), !strcmp(first[1], "all")      ? 0
                                                       : !strcmp(first[1], "subset") ? 1
                                                                                     : 2);
    GtkWidget *save = action(bar, "Set goal", "border", G_CALLBACK(set_goal), p);
    g_object_set_data(G_OBJECT(save), "list", choices);
    action(bar, "Calculate coverage", "primary", G_CALLBACK(coverage_clicked), p);
    GtkWidget *stats = column(p->content, 6);
    g_object_set_data(G_OBJECT(p->header), "stats", stats);
    put(p->content, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(p->content, "strong", "Tags and collections");
    caption(p->content, "sub",
            "In Files or Find, select a row and open Decisions. Ctrl+P toggles review, F8 rejects "
            "and Shift+F8 restores.");
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) v = fields(lines[i], 2);
        if (!v)
            continue;
        GtkWidget *line = row(p->content, 12);
        caption(line, "small", "%s", !strcmp(v[0], "tag") ? "TAG" : "COLLECTION");
        GtkWidget *open = stretch(action(line, v[1], "link", G_CALLBACK(select_label), p));
        g_object_set_data_full(G_OBJECT(open), "scope", g_strconcat(v[0], ":", v[1], NULL), g_free);
    }
}

static void all_labels(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *tab = show(data, curation, NULL, main_group);
    replace(&tab->path, "");
    tab->offset = 0;
    render(tab);
}

void decisions_page(struct page *p)
{
    struct desk *d = p->desk;
    g_object_set_data(G_OBJECT(p->header), "stats", NULL);
    if (*p->id) {
        action(p->header, "Project decisions", "border", G_CALLBACK(all_labels), d);
        if (*p->path)
            request(d, p, item_result, "decisions", d->project, p->id, p->path, NULL);
    } else if (*p->path) {
        action(p->header, "All labels", "border", G_CALLBACK(all_labels), d);
        g_auto(GStrv) scope = g_strsplit(p->path, ":", 2);
        if (scope[0] && scope[1]) {
            caption(p->header, "strong", "%s    /    %s", scope[0], scope[1]);
            g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
            request(d, p, members_result, "members", d->project, scope[0], scope[1], start, "101",
                    NULL);
        }
    } else {
        caption(p->header, "strong", "Project decisions");
        request(d, p, labels_result, "labels", d->project, NULL);
    }
}
