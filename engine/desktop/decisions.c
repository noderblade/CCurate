#include "row_window.h"
#include "marks.h"
#include "coverage.h"
#include "ccurate/decision_reply.h"

G_STATIC_ASSERT(CC_VISIBLE_ROWS + 1 == CC_MEMBER_LIMIT);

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
    if (!gtk_widget_get_root(button))
        return;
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
    if (!gtk_widget_get_root(button))
        return;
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

static const struct cc_decision_reply *decision_page(struct page *p)
{
    return g_object_get_data(G_OBJECT(p->box), "decision-page");
}

static void select_label(GtkWidget *button, gpointer data);

/* Keep the compact label index, including original names, on the subject
 * tab. Scrolling reuses it without reloading the project or sorting again. */
static void label_rows(struct page *p, GtkWidget *list, guint64 offset)
{
    const struct cc_decision_reply *reply = decision_page(p);
    if (!reply || offset > reply->count) {
        if (list)
            cc_rows_problem(list, "Reopen the decision list to load its labels.");
        return;
    }
    const struct cc_label_ref *labels = reply->labels.data;
    const char *names = reply->names.data;
    GtkWidget *batch = column(NULL, 10);
    guint n = MIN(CC_VISIBLE_ROWS, reply->count - offset);
    for (guint i = 0; i < n; ++i) {
        const struct cc_label_ref *ref = labels + offset + i;
        const char *name = names + ref->name;
        g_autofree char *display = cc_display_path(name);
        gboolean tag = ref->kind == CC_TAG;
        const char *verb = tag ? "tag" : "collection";
        GtkWidget *line = row(batch, 10);
        if (!*p->id) {
            caption(line, "small", "%s", tag ? "TAG" : "COLLECTION");
            GtkWidget *open = stretch(action(line, display, "link", G_CALLBACK(select_label), p));
            g_object_set_data_full(G_OBJECT(open), "scope", g_strconcat(verb, ":", name, NULL),
                                   g_free);
        } else {
            const char *scope = ref->content ? "content" : "path";
            caption(line, "small", "%s   /   %s", verb, scope);
            stretch(caption(line, "strong", "%s", display));
            GtkWidget *remove = action(line, "Remove", "border", G_CALLBACK(set_label), p);
            g_object_set_data(G_OBJECT(remove), "verb", (gpointer)verb);
            g_object_set_data(G_OBJECT(remove), "scope", (gpointer)scope);
            g_object_set_data_full(G_OBJECT(remove), "name", g_strdup(name), g_free);
        }
    }
    if (list)
        cc_rows_update(list, batch, offset, n);
    else
        cc_rows_aux(p, p->content, batch, reply->count, offset, n, label_rows);
}

static void item_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = p->content;
    clear_box(box);
    (void)lines;
    const struct cc_decision_reply *state = decision_page(p);
    if (error || !state) {
        caption(box, "gold", "%s", error ? error : "Decision state unavailable");
        return;
    }
    gboolean reviewed = state->reviewed, rejected = state->rejected;
    char **source = lookup(d, p->id);
    caption(box, "small", "CURRENT PATH    /    %s", source ? source[label] : p->id);
    g_autofree char *display = cc_display_path(p->path);
    caption(box, "title", "%s", display);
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
    label_rows(p, NULL, 0);
}

static void set_goal(GtkWidget *button, gpointer data)
{
    if (!gtk_widget_get_root(button))
        return;
    struct page *p = data;
    GtkDropDown *list = g_object_get_data(G_OBJECT(button), "list");
    const char *choices[] = {"all", "subset", "decide"};
    guint goal = gtk_drop_down_get_selected(list);
    if (goal < G_N_ELEMENTS(choices))
        request(p->desk, NULL, changed, "set-goal", p->desk->project, choices[goal], NULL);
}

static void member_clicked(GtkWidget *button, gpointer data)
{
    if (!gtk_widget_get_root(button))
        return;
    struct page *p = data;
    open_item(p->desk, g_object_get_data(G_OBJECT(button), "uuid"),
              g_object_get_data(G_OBJECT(button), "path"));
}

static void page_members(struct page *p, GtkWidget *list, guint64 offset);

static void members_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_decision_reply *reply = decision_page(p);
    GtkWidget *list = cc_rows_fetched(p);
    if (error || !reply) {
        if (!list)
            caption(p->content, "gold", "%s", error ? error : "Member list unavailable");
        return;
    }
    GtkWidget *batch = column(NULL, 10);
    guint n = MIN(CC_VISIBLE_ROWS, reply->length);
    gboolean more = reply->length > n;
    for (guint i = 0; i < n; ++i) {
        const struct cc_label_member *item = reply->members + i;
        char **source = lookup(d, item->uuid);
        GtkWidget *line = row(batch, 10);
        caption(line, "sub", "%s", source ? source[label] : item->uuid);
        g_autofree char *display = cc_display_path(item->path);
        GtkWidget *view = stretch(action(line, display, "link", G_CALLBACK(member_clicked), p));
        g_object_set_data_full(G_OBJECT(view), "uuid", g_strdup(item->uuid), g_free);
        g_object_set_data_full(G_OBJECT(view), "path", g_strdup(item->path), g_free);
        g_autofree char *size = g_format_size_full(item->bytes, G_FORMAT_SIZE_IEC_UNITS);
        caption(line, "mono", "%s", size);
    }
    g_object_set_data(G_OBJECT(p->box), "decision-page", NULL);
    if (list) {
        cc_rows_extend(list, batch, cc_rows_requested(list), n, more);
    } else {
        cc_rows_stream(p, p->content, batch, n, more, page_members);
        if (!n)
            caption(p->content, "sub", "No current members.");
    }
}

static void page_members(struct page *p, GtkWidget *list, guint64 offset)
{
    g_auto(GStrv) scope = g_strsplit(p->path, ":", 2);
    if (!scope[0] || !scope[1])
        return;
    if (!list) {
        g_autofree char *display = cc_display_path(scope[1]);
        caption(p->header, "strong", "%s    /    %s", scope[0], display);
    }
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, offset);
    request(p->desk, p, members_result, "members", p->desk->project, scope[0], scope[1],
            start, "101", NULL);
}

static void select_label(GtkWidget *button, gpointer data)
{
    if (!gtk_widget_get_root(button))
        return;
    struct page *p = data;
    replace(&p->path, g_object_get_data(G_OBJECT(button), "scope"));
    p->offset = 0;
    render(p);
}

static void labels_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    clear_box(p->content);
    (void)lines;
    const struct cc_decision_reply *reply = decision_page(p);
    if (error || !reply) {
        caption(p->content, "gold", "%s", error ? error : "Project decisions unavailable");
        return;
    }
    caption(p->content, "title", "%s", d->name);
    caption(p->content, "small", "PROJECT GOAL");
    GtkWidget *bar = row(p->content, 10);
    const char *names[] = {"All distinct content", "Selected subset", "Decide as I go", NULL};
    GtkWidget *choices = put(bar, gtk_drop_down_new_from_strings(names), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(choices), reply->goal);
    GtkWidget *save = action(bar, "Set goal", "border", G_CALLBACK(set_goal), p);
    g_object_set_data(G_OBJECT(save), "list", choices);
    cc_coverage_controls(p, member_clicked);
    put(p->content, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    caption(p->content, "strong", "Tags and collections");
    caption(p->content, "sub",
            "In Files or Find, select a row and open Decisions. Ctrl+P toggles review, F8 rejects "
            "and Shift+F8 restores.");
    label_rows(p, NULL, 0);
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
    g_object_set_data(G_OBJECT(p->box), "decision-page", NULL);
    g_object_set_data(G_OBJECT(p->box), "coverage-evidence", NULL);
    g_object_set_data(G_OBJECT(p->header), "coverage-controls", NULL);
    if (!*p->id && *p->path)
        cc_file_scroll(p->scroller);
    else
        cc_panel_scroll(p->scroller);
    if (*p->id) {
        action(p->header, "Project decisions", "border", G_CALLBACK(all_labels), d);
        if (*p->path)
            request(d, p, item_result, "decisions", d->project, p->id, p->path, NULL);
    } else if (*p->path) {
        action(p->header, "All labels", "border", G_CALLBACK(all_labels), d);
        page_members(p, NULL, 0);
    } else {
        caption(p->header, "strong", "Project decisions");
        request(d, p, labels_result, "labels", d->project, NULL);
    }
}
