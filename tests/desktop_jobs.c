/* Exercise the production GTK callbacks without relying on pointer coordinates.
 * The Python driver provides an isolated cwd, state directory and display. */
#define main desktop_entry
#include "../engine/desktop/main.c"
#undef main
#include "../engine/desktop/path_check.h"
#ifdef G_OS_UNIX
#include <sys/file.h>
#endif

static struct desk *desktop;
static gint64 deadline;
static gint64 first_paint(GtkWidget *widget);

static void pump(const char *state)
{
    if (g_get_monotonic_time() > deadline)
        g_error("Timed out waiting for %s. Last activity\n%s", state,
                desktop ? desktop->log->str : "Startup");
    if (!g_main_context_iteration(NULL, FALSE))
        g_usleep(2000);
}

static void settle(void)
{
    while (desktop->busy || desktop->loading || desktop->restoring || desktop->path_checks)
        pump("job completion");
}

static GtkWidget *find_widget(GtkWidget *w, const char *text, gboolean button)
{
    if (!text && g_object_get_data(G_OBJECT(w), "page"))
        return w;
    if (text && button && GTK_IS_BUTTON(w)) {
        const char *title = gtk_button_get_label(GTK_BUTTON(w));
        GtkWidget *line = gtk_button_get_child(GTK_BUTTON(w));
        if (!title && GTK_IS_BOX(line)) {
            GtkWidget *label_widget = gtk_widget_get_last_child(line);
            if (GTK_IS_LABEL(label_widget))
                title = gtk_label_get_text(GTK_LABEL(label_widget));
        }
        if (title && g_str_has_prefix(title, text) && gtk_widget_is_sensitive(w))
            return w;
    }
    if (text && !button && GTK_IS_LABEL(w) &&
        g_str_has_prefix(gtk_label_get_text(GTK_LABEL(w)), text))
        return w;
    for (GtkWidget *child = gtk_widget_get_first_child(w); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *match = find_widget(child, text, button);
        if (match)
            return match;
    }
    return NULL;
}

static GtkWidget *await_widget(struct page *p, const char *text, gboolean button)
{
    GtkWidget *match;
    while (!(match = find_widget(p->content, text, button)))
        pump(text);
    return match;
}

static GtkWidget *scroll_to_widget(struct page *p, const char *text, gboolean button)
{
    GtkWidget *match;
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    while (!(match = find_widget(p->content, text, button))) {
        gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
        pump(text);
    }
    return match;
}

static void click(struct page *p, const char *title)
{
    GtkWidget *button = await_widget(p, title, TRUE);
    g_signal_emit_by_name(button, "clicked");
}

static void check_intersection(struct page *graph, const char *title)
{
    click(graph, title);
    struct page *result = current(desktop, main_group);
    g_assert_cmpint(result->type, ==, search);
    while (!result->table)
        pump("group query");
    GtkWidget *row_widget = gtk_widget_get_first_child(result->table);
    g_assert_nonnull(row_widget);
    const char *path = g_object_get_data(G_OBJECT(row_widget), "mark-path");
    g_assert_nonnull(path);
    g_assert_true(!strcmp(path, "original") || !strcmp(path, "alias"));
    g_assert_null(gtk_widget_get_next_sibling(row_widget));
}

/* Submit all optional arguments together, including a live archive and
 * the category/offset pair. Changing the folder must drop its evidence. */
static void check_folder_coverage(struct desk *d, const char *target)
{
    struct page *p = show(d, curation, NULL, main_group);
    GtkWidget *heading = await_widget(p, "COVERAGE", FALSE);
    GtkWidget *scope_line = gtk_widget_get_next_sibling(heading);
    GtkWidget *scope = gtk_widget_get_first_child(scope_line);
    GtkWidget *folder = gtk_widget_get_next_sibling(scope);
    GtkWidget *live = gtk_widget_get_first_child(gtk_widget_get_next_sibling(scope_line));
    GtkWidget *location = gtk_widget_get_next_sibling(live);
    g_assert_false(gtk_widget_get_sensitive(folder));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(scope), 2);
    g_assert_true(gtk_widget_get_sensitive(folder));
    gtk_editable_set_text(GTK_EDITABLE(folder), "refresh-test");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(live), TRUE);
    gtk_editable_set_text(GTK_EDITABLE(location), target);
    click(p, "Calculate coverage");
    click(p, "Missing or unverified in archive");
    await_widget(p, "Missing or unverified in archive   ·   1–2 of 2", FALSE);
    g_assert_nonnull(find_widget(p->content, "refresh-test/arrival", TRUE));
    g_assert_nonnull(find_widget(p->content, "refresh-test/anchor", TRUE));
    g_assert_nonnull(g_object_get_data(G_OBJECT(p->box), "coverage-evidence"));
    gtk_editable_set_text(GTK_EDITABLE(folder), "");
    g_assert_null(g_object_get_data(G_OBJECT(p->box), "coverage-evidence"));
    g_assert_null(find_widget(p->content, "Missing or unverified in archive", TRUE));
    close_tab(NULL, p);
}

static void check_decisions(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *source = show(d, files, first[uuid], main_group);
    GtkWidget *rank = find_widget(source->header, "Compare folders", TRUE);
    g_assert_nonnull(rank);
    g_signal_emit_by_name(rank, "clicked");
    struct page *folders = current(d, main_group);
    g_assert_cmpint(folders->type, ==, folder_compare);
    await_widget(folders, "Distinct content", FALSE);
    click(folders, "Compare");
    await_widget(folders, "Matching paths", FALSE);
    close_tab(NULL, folders);
    source = show(d, files, first[uuid], main_group);
    click(source, "original");
    first_paint(source->table);
    g_assert_true(cc_visible_selection(source));
    g_assert_cmpstr(source->selection, ==, "original");
    GtkWidget *decisions = find_widget(source->actions, "Decisions", TRUE);
    g_assert_nonnull(decisions);
    g_signal_emit_by_name(decisions, "clicked");
    struct page *item = current(d, main_group);
    g_assert_cmpint(item->type, ==, curation);
    click(item, "Mark reviewed");
    settle();
    await_widget(item, "Mark unreviewed", TRUE);
    GtkWidget *add = await_widget(item, "Add tag", TRUE);
    gtk_editable_set_text(GTK_EDITABLE(item->entry), "Family");
    GtkDropDown *scope = g_object_get_data(G_OBJECT(add), "selector");
    gtk_drop_down_set_selected(scope, 1);
    g_signal_emit_by_name(add, "clicked");
    settle();
    await_widget(item, "Family", FALSE);
    GtkWidget *project = find_widget(item->header, "Project decisions", TRUE);
    g_assert_nonnull(project);
    g_signal_emit_by_name(project, "clicked");
    struct page *labels = current(d, main_group);
    g_assert_true(item != labels && labels->type == curation && !*labels->id);
    click(labels, "Calculate coverage");
    await_widget(labels, "Plan only. No archive checked.", FALSE);
    click(labels, "Planned");
    scroll_to_widget(labels, "Planned   ·   1–101 of 101", FALSE);
    click(labels, "Family");
    await_widget(labels, "original", TRUE);
    click(labels, "alias");
    struct page *twin = current(d, main_group);
    g_assert_cmpstr(twin->path, ==, "alias");
    await_widget(twin, "Family", FALSE);
    await_widget(twin, "Mark reviewed", TRUE);
    close_tab(NULL, twin);
    close_tab(NULL, labels);
    close_tab(NULL, item);
    close_tab(NULL, source);
    close_tab(NULL, current(d, lower_group));
}

static void check_usage(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    struct page *tab = show(d, usage, first[uuid], main_group);
    GtkWidget *apply = find_widget(tab->header, "Apply", TRUE);
    g_assert_nonnull(apply);
    gtk_drop_down_set_selected(g_object_get_data(G_OBJECT(apply), "mode"), 5);
    gtk_drop_down_set_selected(g_object_get_data(G_OBJECT(apply), "measure"), 2);
    g_signal_emit_by_name(apply, "clicked");
    await_widget(tab, "102 files", FALSE);
    click(tab, "Treemap");
    g_assert_true(tab->usage_treemap);
    click(tab, "2 sources");
    click(tab, "original");
    struct page *inspector = current(d, lower_group);
    g_assert_cmpstr(inspector->selection, ==, "original");
    close_tab(NULL, inspector);
    click(tab, "Back to groups");
    await_widget(tab, "Rings", TRUE);
    apply = find_widget(tab->header, "Apply", TRUE);
    gtk_drop_down_set_selected(g_object_get_data(G_OBJECT(apply), "measure"), 4);
    GtkEditable *expr = g_object_get_data(G_OBJECT(apply), "usage-query");
    gtk_editable_set_text(expr, "? sources:2 plan:out");
    g_signal_emit_by_name(expr, "activate");
    await_widget(tab, "1 files", FALSE);
    click(tab, "2 sources");
    await_widget(tab, "original", TRUE);
    close_tab(NULL, tab);
}

#include "usage_group_scroll.h"

static void check_nested_usage(struct desk *d)
{
    g_autofree char *before = g_strdup(d->dest);
    guint64 count = d->placements;
    struct page *tab = show(d, usage, NULL, main_group);
    await_widget(tab, "Primary/", TRUE);
    g_assert_true(cc_usage_key(tab, GDK_KEY_bracketright, 0));
    g_assert_true(cc_usage_key(tab, GDK_KEY_bracketright, 0));
    g_assert_cmpuint(tab->usage_depth, ==, 5);
    click(tab, "Treemap");
    g_assert_true(tab->usage_treemap);
    GtkWidget *secondary = await_widget(tab, "Secondary/", TRUE);
    GtkRoot *window_root = gtk_widget_get_root(secondary);
    g_assert_true(gtk_widget_grab_focus(secondary));
    g_assert_true(cc_usage_key(tab, GDK_KEY_Right, 0));
    g_assert_true(cc_usage_key(tab, GDK_KEY_Right, 0));
    g_assert_true(secondary != gtk_root_get_focus(window_root));
    g_assert_true(cc_usage_key(tab, GDK_KEY_Left, 0));
    g_assert_true(secondary == gtk_root_get_focus(window_root));
    g_assert_true(cc_usage_key(tab, GDK_KEY_Left, 0));
    g_assert_true(cc_usage_key(tab, GDK_KEY_space, 0));
    g_assert_true(cc_usage_key(tab, GDK_KEY_d, GDK_CONTROL_MASK));
    GtkWidget *info = gtk_root_get_focus(window_root);
    g_assert_true(GTK_IS_LABEL(info));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(info)), "% of parent"));
    g_assert_true(cc_usage_key(tab, GDK_KEY_Tab, 0));
    g_assert_true(secondary == gtk_root_get_focus(window_root));
    g_assert_true(cc_usage_key(tab, GDK_KEY_Return, 0));
    click(tab, "refresh-test/");
    GtkWidget *arrival = await_widget(tab, "arrival", TRUE);
    g_assert_true(gtk_widget_grab_focus(arrival));
    g_assert_true(cc_usage_key(tab, GDK_KEY_Return, GDK_CONTROL_MASK));
    struct page *source_tab = current(d, main_group);
    g_assert_cmpint(source_tab->type, ==, files);
    g_assert_cmpstr(source_tab->path, ==, "refresh-test");
    g_assert_cmpstr(source_tab->selection, ==, "refresh-test/arrival");
    close_tab(NULL, source_tab);
    g_assert_true(cc_usage_key(tab, GDK_KEY_Left, GDK_ALT_MASK));
    await_widget(tab, "refresh-test/", TRUE);
    g_assert_cmpstr(tab->selection, ==, "refresh-test");
    g_assert_true(cc_usage_key(tab, GDK_KEY_S, GDK_CONTROL_MASK | GDK_SHIFT_MASK));
    /* The selected folder sorts beyond the initial ranking when the whole directory is reversed. */
    await_widget(tab, "alias", TRUE);
    g_assert_cmpstr(tab->selection, ==, "refresh-test");
    g_assert_cmpint(tab->sort_key, ==, 8);
    g_assert_false(cc_usage_key(tab, GDK_KEY_f, GDK_CONTROL_MASK | GDK_ALT_MASK));
    g_assert_true(cc_usage_key(tab, GDK_KEY_w, GDK_CONTROL_MASK | GDK_ALT_MASK));
    g_assert_true(cc_usage_key(tab, GDK_KEY_l, GDK_CONTROL_MASK | GDK_ALT_MASK));
    g_assert_cmpuint(tab->usage_layout, ==, 1);
    g_assert_true(cc_usage_key(tab, GDK_KEY_S, GDK_CONTROL_MASK | GDK_SHIFT_MASK));
    click(tab, "refresh-test/");
    click(tab, "arrival");
    struct page *preview_tab = current(d, lower_group);
    g_assert_cmpint(preview_tab->type, ==, preview);
    g_assert_cmpstr(preview_tab->selection, ==, "refresh-test/arrival");
    close_tab(NULL, preview_tab);
    g_assert_true(cc_usage_key(tab, GDK_KEY_F3, 0));
    struct page *revealed = current(d, main_group);
    g_assert_cmpint(revealed->type, ==, files);
    g_assert_cmpstr(revealed->path, ==, "refresh-test");
    g_assert_cmpstr(revealed->selection, ==, "refresh-test/arrival");
    close_tab(NULL, revealed);
    g_assert_true(cc_usage_key(tab, GDK_KEY_Home, GDK_CONTROL_MASK));
    click(tab, "Primary/");
    await_widget(tab, "Rings", TRUE);
    g_assert_null(find_widget(tab->content, "Next", TRUE));
    g_assert_null(find_widget(tab->content, "Previous", TRUE));
    click(tab, "Rings");
    g_assert_false(tab->usage_treemap);
    close_tab(NULL, tab);
    struct page *out_tab = show(d, output, NULL, side_group);
    cc_inspect_usage(out_tab);
    tab = current(d, main_group);
    g_assert_cmpint(tab->type, ==, usage);
    click(tab, "Sorted/");
    click(tab, "result-100");
    preview_tab = current(d, lower_group);
    g_assert_cmpstr(preview_tab->selection, ==, "private-100");
    close_tab(NULL, preview_tab);
    close_tab(NULL, tab);
    close_tab(NULL, out_tab);
    g_assert_cmpstr(before, ==, d->dest);
    g_assert_cmpuint(count, ==, d->placements);
}


static GtkWidget *review_button(struct page *p, const char *title)
{
    for (;;) {
        GtkWidget *dialog = g_object_get_data(G_OBJECT(p->box), "plan-choices");
        if (dialog && gtk_widget_get_visible(dialog)) {
            GtkWidget *button = find_widget(dialog, title, TRUE);
            if (button) {
                return button;
            }
        }
        pump(title);
    }
}

static void check_choices(struct page *plan)
{
    struct desk *d = plan->desk;
    char **first = g_ptr_array_index(d->sources, 0);
    cc_plan_single(plan, first[uuid], "original", "Sorted/result-000");
    GtkWidget *check = review_button(plan, "Check destinations");
    GtkWidget *dialog = g_object_get_data(G_OBJECT(plan->box), "plan-choices");
    g_assert_nonnull(find_widget(dialog, "Resolve output conflicts", FALSE));
    GtkWidget *entry = g_object_get_data(G_OBJECT(dialog), "first-request");
    g_assert_nonnull(entry);
    gtk_editable_set_text(GTK_EDITABLE(entry), "shared");
    g_signal_emit_by_name(check, "clicked");
    g_signal_emit_by_name(review_button(plan, "Add and keep"), "clicked");
    settle();
    g_assert_cmpuint(d->placements, ==, 102);

    await_widget(plan, "Originals", TRUE);
    char **second = g_ptr_array_index(d->sources, 1);
    cc_plan_single(plan, second[uuid], "alias", "proposed");
    g_signal_emit_by_name(review_button(plan, "Move to requested path"), "clicked");
    g_signal_emit_by_name(review_button(plan, "Confirm move only"), "clicked");
    settle();
    await_widget(plan, "proposed", TRUE);
    click(plan, "Undo");
    settle();
    await_widget(plan, "shared", TRUE);

    first = g_ptr_array_index(d->sources, 0);
    cc_plan_single(plan, first[uuid], "private-100", "another");
    g_signal_emit_by_name(review_button(plan, "Reveal in plan"), "clicked");
    await_widget(plan, "result-100", TRUE);
    g_assert_cmpuint(plan->offset, ==, 100);
    click(plan, "Up");
    await_widget(plan, "shared", TRUE);
}

static GtkCheckButton *original_offer(GtkWidget *widget)
{
    if (GTK_IS_CHECK_BUTTON(widget) && g_object_get_data(G_OBJECT(widget), "proposal"))
        return GTK_CHECK_BUTTON(widget);
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkCheckButton *offer = original_offer(child);
        if (offer)
            return offer;
    }
    return NULL;
}

#include "origins_ui.h"
#include "review_paths_ui.h"

static void check_priorities(struct page *plan, struct page *choice)
{
    char **second = g_ptr_array_index(plan->desk->sources, 1);
    g_autofree char *rule = g_strconcat(second[uuid], ",metadata,path", NULL);
    replace(&choice->selection, rule);
    for (int attempt = 0; attempt < 2; ++attempt) {
        GtkWidget *review = find_widget(choice->actions, "Review plan", TRUE);
        g_assert_nonnull(review);
        g_signal_emit_by_name(review, "clicked");
        GtkWidget *apply = scroll_to_widget(choice, "Use checked originals", TRUE);
        GHashTable *choices = g_object_get_data(G_OBJECT(apply), "choices");
        g_assert_cmpuint(g_hash_table_size(choices), ==, 0);
        GtkCheckButton *item = original_offer(choice->content);
        g_assert_nonnull(item);
        g_assert_false(gtk_check_button_get_active(item));
        gtk_check_button_set_active(item, TRUE);
        g_assert_cmpuint(g_hash_table_size(choices), ==, 1);
        if (!attempt) {
            click(choice, "Cancel");
        } else {
            g_signal_emit_by_name(apply, "clicked");
            settle();
            click(choice, "Cancel");
            await_widget(choice, "Selected    /    Secondary    /    alias", FALSE);
            click(plan, "Undo");
            settle();
        }
        await_widget(choice, "Selected    /    Primary    /    original", FALSE);
    }
}

static void check_originals(struct page *plan)
{
    struct desk *d = plan->desk;
    await_widget(plan, "›   Sorted", TRUE);
    check_choices(plan);
    click(plan, "Originals");
    struct page *choice = current(d, main_group);
    g_assert_cmpint(choice->type, ==, originals);
    g_assert_cmpstr(choice->path, ==, "shared");
    await_widget(choice, "Selected    /    Primary    /    original", FALSE);
    check_priorities(plan, choice);
    click(choice, "Review choice");
    await_widget(choice, "Take metadata from Secondary    /    alias", FALSE);
    click(choice, "Use this original");
    settle();
    await_widget(choice, "Selected    /    Secondary    /    alias", FALSE);
    click(plan, "Undo");
    settle();
    await_widget(choice, "Selected    /    Primary    /    original", FALSE);
    close_tab(NULL, choice);
    click(plan, "Undo");
    settle();
    g_assert_cmpuint(d->placements, ==, 101);
}

static void check_replacement(struct page *plan, const char *id)
{
    struct desk *d = plan->desk;
    request(d, NULL, changed, "add", d->project, id, "future-000", "corrected", NULL);
    settle();
    g_assert_cmpuint(d->placements, ==, 102);
    guint64 original = d->planned;
    g_assert_true(g_file_set_contents("two/future-000", "current bytes", -1, NULL));
    request(d, NULL, changed, "refresh", d->project, id, NULL);
    settle();
    click(plan, "Validate plan");
    GtkWidget *edit = await_widget(plan, "Review originals", TRUE);
    GtkWidget *menu = gtk_widget_get_prev_sibling(edit);
    g_assert_true(GTK_IS_MENU_BUTTON(menu));
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *review = find_widget(popover, "Review current file", TRUE);
    g_assert_nonnull(review);
    g_signal_emit_by_name(review, "clicked");
    GtkWidget *accept = NULL;
    while (!(accept = find_widget(popover, "Use current file", TRUE))) {
        pump("replacement proposal");
    }
    g_assert_cmpuint(d->planned, ==, original);
    g_signal_emit_by_name(accept, "clicked");
    settle();
    g_assert_cmpuint(d->planned, ==, original + 5);
    click(plan, "Undo");
    settle();
    g_assert_cmpuint(d->planned, ==, original);
    click(plan, "Undo");
    settle();
    g_assert_cmpuint(d->placements, ==, 101);
    g_assert_true(g_file_set_contents("two/future-000", "future-0", -1, NULL));
    request(d, NULL, changed, "refresh", d->project, id, NULL);
    settle();
}

static struct page *choose_command(struct desk *d, gboolean typed, const char *query);

static void check_virtual_edits(struct page *plan)
{
    struct desk *d = plan->desk;
    show(d, output, NULL, side_group);
    g_assert_true(output_edit_key(d, GDK_KEY_F7));
    GtkMenuButton *create = g_object_get_data(G_OBJECT(plan->box), "folder-menu");
    GtkWidget *form = GTK_WIDGET(gtk_menu_button_get_popover(create));
    GtkEditable *name = g_object_get_data(G_OBJECT(form), "folder-name");
    g_assert_nonnull(name);
    gtk_editable_set_text(name, "Standalone");
    g_signal_emit_by_name(name, "activate");
    settle();
    await_widget(plan, "›   Standalone", TRUE);
    g_assert_cmpuint(d->placements, ==, 102);
    click(plan, "Undo");
    settle();
    g_assert_cmpuint(d->placements, ==, 101);
    GtkWidget *folder = await_widget(plan, "›   Sorted", TRUE);
    GtkWidget *menu = gtk_widget_get_last_child(gtk_widget_get_parent(folder));
    g_assert_true(GTK_IS_MENU_BUTTON(menu));
    gtk_widget_grab_focus(folder);
    struct page *picker = choose_command(d, FALSE, "Move or rename");
    g_assert_true(current(d, d->active) == plan);
    GtkPopover *edit = gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu));
    g_assert_nonnull(edit);
    g_assert_true(gtk_widget_get_visible(GTK_WIDGET(edit)));
    gtk_menu_button_popdown(GTK_MENU_BUTTON(menu));
    close_tab(NULL, picker);
    show(d, output, NULL, side_group);
    gtk_widget_grab_focus(folder);
    g_assert_true(output_edit_key(d, GDK_KEY_F6));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    g_assert_nonnull(find_widget(popover, "101 planned entries affected", FALSE));
    GtkWidget *move = find_widget(popover, "Move or rename", TRUE);
    g_assert_nonnull(move);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(move), "entry"), "Moved");
    g_signal_emit_by_name(move, "clicked");
    g_assert_false(desktop->busy);
    while (!find_widget(popover, "Confirm move", TRUE)) {
        pump("move impact");
    }
    g_assert_nonnull(find_widget(popover, "101 placements", FALSE));
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(move)), ==, "Confirm move");
    g_signal_emit_by_name(move, "clicked");
    settle();
    await_widget(plan, "›   Moved", TRUE);
    click(plan, "Undo");
    settle();
    await_widget(plan, "›   Sorted", TRUE);
}

static GtkWidget *folder_dialog(void);

static GtkWidget *prepare_source(struct page *form, const char *path, const char *catalog_file,
                                 const char *name)
{
    GtkWidget *start = await_widget(form, "Scan entire source", TRUE);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(start), "root"), path);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(start), "catalog"), catalog_file);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(start), "name"), name);
    g_assert_true(gtk_widget_get_sensitive(start));
    return start;
}

static void add_drive(struct desk *d, const char *path, const char *catalog_file)
{
    struct page *form = show(d, add_source, NULL, main_group);
    GtkWidget *start = prepare_source(form, path, catalog_file, "Secondary");
    GtkEditable *draft = g_object_get_data(G_OBJECT(start), "exclusion");
    g_autofree char *outside = g_strconcat(path, "-other/invalid", NULL);
    const char *invalid[] = {path, outside, "../escape", "folder/../escape"};
    for (guint i = 0; i < G_N_ELEMENTS(invalid); ++i) {
        gtk_editable_set_text(draft, invalid[i]);
        click(form, "Add");
        g_assert_nonnull(find_widget(form->content, "Enter a file or folder inside", FALSE));
        g_assert_nonnull(find_widget(form->content, "No exclusions.", FALSE));
    }
    click(form, "Scan entire source");
    g_assert_nonnull(find_widget(form->content, "Add the pending exclusion", FALSE));
    g_assert_false(d->busy);
    gtk_editable_set_text(draft, "");
    click(form, "Browse paths");
    g_autoptr(GtkWidget) dialog = folder_dialog();
    GtkEditable *field = g_object_get_data(G_OBJECT(dialog), "folder-path");
    g_assert_cmpstr(gtk_editable_get_text(field), ==, path);
    g_autofree char *file = g_build_filename(path, "skip", "nested", NULL);
    GtkListView *list = g_object_get_data(G_OBJECT(dialog), "folder-list");
    while (!gtk_list_view_get_model(list))
        pump("source listing");
    GListModel *items = G_LIST_MODEL(gtk_list_view_get_model(list));
    guint i;
    for (i = 0; i < g_list_model_get_n_items(items); ++i) {
        g_autoptr(GFileInfo) info = g_list_model_get_item(items, i);
        if (!strcmp(g_file_info_get_name(info), "skip"))
            break;
    }
    g_assert_cmpuint(i, <, g_list_model_get_n_items(items));
    g_signal_emit_by_name(list, "activate", i);
    while (!gtk_list_view_get_model(list))
        pump("exclusion folder listing");
    items = G_LIST_MODEL(gtk_list_view_get_model(list));
    g_assert_cmpuint(g_list_model_get_n_items(items), ==, 1);
    g_signal_emit_by_name(list, "activate", 0u);
    while (gtk_widget_get_visible(dialog))
        pump("file exclusion chooser");
    g_assert_cmpstr(gtk_editable_get_text(draft), ==, file);
    g_assert_nonnull(find_widget(form->content, "No exclusions.", FALSE));
    click(form, "Add");
    g_assert_nonnull(find_widget(form->content, "skip/nested", FALSE));
    gtk_editable_set_text(draft, "skip/nested");
    click(form, "Add");
    g_assert_nonnull(find_widget(form->content, "This path is already listed.", FALSE));
    gtk_editable_set_text(draft, "skip");
    g_signal_emit_by_name(draft, "activate");
    g_assert_nonnull(find_widget(form->content, "Covered by parent", FALSE));
    g_assert_nonnull(find_widget(form->content, "Active exclusions    1", FALSE));
    click(form, "Remove");
    g_assert_nonnull(find_widget(form->content, "skip/nested", FALSE));
    g_assert_null(find_widget(form->content, "Covered by parent", FALSE));
    gtk_editable_set_text(draft, "skip");
    click(form, "Add");
    g_assert_false(d->busy);
    click(form, "Scan with exclusions");
}

static void check_project_notes(struct desk *d)
{
    gtk_popover_popup(GTK_POPOVER(d->project_menu));
    GtkWidget *box = cc_menu_get_content(d->project_menu);
    struct page *p = g_object_get_data(G_OBJECT(box), "page");
    while (!gtk_widget_get_sensitive(p->apply)) {
        pump("note editor");
    }
    g_assert_cmpstr(p->selection, ==, "");
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(p->content));
    const char *text = "One set of originals\t100%\nTwo suppliers · zdjęcia";
    gtk_text_buffer_set_text(buffer, text, -1);
    gtk_text_buffer_set_modified(buffer, TRUE);
    g_assert_true(cc_notes_pending(d));
    g_signal_emit_by_name(p->apply, "clicked");
    settle();
    g_assert_false(cc_notes_pending(d));
    g_assert_cmpstr(p->selection, ==, text);
    GtkWidget *reload = find_widget(box, "Reload", TRUE);
    gtk_text_buffer_set_text(buffer, "Uncommitted", -1);
    gtk_text_buffer_set_modified(buffer, TRUE);
    g_signal_emit_by_name(reload, "clicked");
    g_assert_true(gtk_widget_get_sensitive(p->apply));
    g_signal_emit_by_name(reload, "clicked");
    /* A status refresh can change revision before the read callback. */
    char previous = d->source_revision[0];
    d->source_revision[0] = '!';
    while (!gtk_widget_get_sensitive(p->content))
        pump("stale notes reply");
    d->source_revision[0] = previous;
    g_assert_true(gtk_text_buffer_get_modified(buffer));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), "revision changed"));
    g_signal_emit_by_name(reload, "clicked");
    g_signal_emit_by_name(reload, "clicked");
    while (!gtk_widget_get_sensitive(p->apply))
        pump("reloaded project notes");
    g_assert_false(gtk_text_buffer_get_modified(buffer));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    g_autofree char *value = gtk_text_buffer_get_text(buffer, &start, &end, TRUE);
    g_assert_cmpstr(value, ==, text);
    g_assert_null(d->status_reply);
    gtk_popover_popdown(GTK_POPOVER(d->project_menu));
}

static void check_unallocated_dock(void)
{
    g_autoptr(GtkWidget) dock = g_object_ref_sink(gtk_paned_new(GTK_ORIENTATION_VERTICAL));
    g_assert_cmpint(gtk_widget_get_width(dock), ==, 0);
    int width, height;
    dock_size(dock, 1600, 900, &width, &height);
    g_assert_cmpint(width, >, 0);
    g_assert_cmpint(height, >, 0);
    double x = dock_scale(1600, 1220, 880);
    double y = dock_scale(900, 730, 640);
    remember_extent(dock, 880 * x, 640 * y);
    dock_size(dock, 1600, 900, &width, &height);
    g_assert_cmpint(width, ==, 1260);
    g_assert_cmpint(height, ==, 810);
    g_assert_cmpfloat_with_epsilon((440 * x) / width, 0.5, 0.0001);
    g_assert_cmpfloat_with_epsilon((320 * y) / height, 0.5, 0.0001);
}

static GtkWidget *source_heading(struct desk *d, const char *id)
{
    GtkWidget *source = gtk_widget_get_first_child(d->tree);
    while (source && g_strcmp0(id, g_object_get_data(G_OBJECT(source), "source-id")))
        source = gtk_widget_get_next_sibling(source);
    g_assert_true(GTK_IS_BOX(source));
    g_assert_true(GTK_IS_BUTTON(gtk_widget_get_first_child(source)));
    return source;
}

static void check_explorer(struct desk *d)
{
    char **second = g_ptr_array_index(d->sources, 1);
    GtkWidget *source = source_heading(d, second[uuid]);
    GtkWidget *open = gtk_widget_get_first_child(source);
    GtkWidget *toggle = gtk_widget_get_next_sibling(open);
    g_assert_true(GTK_IS_TOGGLE_BUTTON(toggle));
    GtkWidget *stats = g_hash_table_lookup(d->stats, second[uuid]);
    struct page *before = current(d, d->active);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle), FALSE);
    g_assert_false(gtk_widget_get_visible(gtk_widget_get_parent(stats)));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle), TRUE);
    g_assert_true(gtk_widget_get_visible(gtk_widget_get_parent(stats)));
    g_assert_true(before == current(d, d->active));
    GtkMenuButton *menu = GTK_MENU_BUTTON(gtk_widget_get_last_child(source));
    GtkWidget *options = GTK_WIDGET(gtk_menu_button_get_popover(menu));
    GtkWidget *inspect = find_widget(options, "Details", TRUE);
    g_assert_nonnull(inspect);
    g_signal_emit_by_name(inspect, "clicked");
    struct page *info = current(d, d->active);
    g_assert_cmpint(info->type, ==, source_details);
    g_assert_cmpstr(info->id, ==, second[uuid]);
    g_assert_nonnull(find_widget(info->content, second[catalog], FALSE));
    g_assert_nonnull(find_widget(info->content, "Catalog inventory", FALSE));
    g_assert_null(find_widget(info->content, "Refresh", TRUE));
    GtkWidget *beside = gtk_widget_get_next_sibling(inspect);
    g_signal_emit_by_name(beside, "clicked");
    struct page *other = current(d, d->active);
    g_assert_cmpint(other->type, ==, source_details);
    g_assert_true(other != info);
    g_assert_cmpstr(other->id, ==, info->id);
    close_tab(NULL, other);
    close_tab(NULL, info);
    g_assert_null(find_widget(d->tree, "refresh-test", TRUE));
    g_signal_emit_by_name(open, "clicked");
    struct page *p = current(d, d->active);
    g_assert_cmpint(p->type, ==, files);
    g_assert_cmpstr(p->id, ==, second[uuid]);
    g_assert_cmpstr(p->path, ==, "");
    g_assert_true(gtk_widget_has_css_class(open, "selected"));
    await_widget(p, "refresh-test", TRUE);
    first_paint(p->table);
    click(p, "refresh-test");
    g_assert_true(browser_key(p, GDK_KEY_Return, 0));
    g_assert_cmpstr(p->path, ==, "refresh-test");
    g_assert_true(gtk_widget_has_css_class(open, "selected"));
    GtkWidget *owner = g_object_get_data(G_OBJECT(d->window), "view-owner");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(owner)), "B    Files"));
    g_assert_nonnull(strstr(gtk_widget_get_tooltip_text(owner), second[uuid]));
    g_assert_nonnull(strstr(gtk_widget_get_tooltip_text(owner), "/refresh-test"));
    settle();
    move_explorer(d);
    g_assert_true(gtk_paned_get_end_child(GTK_PANED(d->panes[0])) == d->tree_scroll);
    g_autoptr(GKeyFile) key = capture_layout(d, TRUE);
    g_assert_true(g_key_file_get_boolean(key, "ui", "explorer-right", NULL));
    g_assert_false(g_key_file_has_group(key, "folders"));
    g_assert_true(g_key_file_get_boolean(key, "expanded", second[uuid], NULL));
    undo_layout(d);
    g_assert_true(gtk_paned_get_start_child(GTK_PANED(d->panes[0])) == d->tree_scroll);
}

static void check_edge_drop(struct desk *d)
{
    struct page *target = current(d, d->active);
    GtkNotebook *book = GTK_NOTEBOOK(gtk_widget_get_ancestor(target->box, GTK_TYPE_NOTEBOOK));
    int group = d->active == side_group ? main_group : side_group;
    struct page *moving = new_tab(d, overview, NULL, group);
    GtkNotebook *from = GTK_NOTEBOOK(d->books[group]);
    g_auto(GValue) value = G_VALUE_INIT;
    g_value_init(&value, GTK_TYPE_NOTEBOOK_PAGE);
    g_value_set_object(&value, gtk_notebook_get_page(from, moving->box));
    while (gtk_widget_get_width(target->box) < 4 || gtk_widget_get_height(target->box) < 4) {
        pump("docked view allocation");
    }
    int width = gtk_widget_get_width(target->box), height = gtk_widget_get_height(target->box);
    g_assert_cmpint(edge_at(target->box, 1, height / 2), ==, split_left);
    g_assert_cmpint(edge_at(target->box, width - 1, height / 2), ==, split_right);
    g_assert_cmpint(edge_at(target->box, width / 2, 1), ==, split_above);
    g_assert_cmpint(edge_at(target->box, width / 2, height - 1), ==, split_below);
    g_assert_false(dock_drop(NULL, &value, width / 2, height / 2, target));
    g_assert_true(dock_drop(NULL, &value, 1, height / 2, target));
    g_assert_true(current(d, d->active) == moving);
    g_assert_true(GTK_WIDGET(book) == gtk_widget_get_ancestor(target->box, GTK_TYPE_NOTEBOOK));
    g_assert_true(GTK_WIDGET(from) != gtk_widget_get_ancestor(moving->box, GTK_TYPE_NOTEBOOK));
    undo_layout(d);
    g_assert_true(GTK_WIDGET(from) == gtk_widget_get_ancestor(moving->box, GTK_TYPE_NOTEBOOK));
}

#include "retry_selection.h"

static void check_scan_exclusion(struct desk *d)
{
    char **second = g_ptr_array_index(d->sources, 1);
    g_autofree char *id = g_strdup(second[uuid]);
    struct page *tab = show(d, scan, id, main_group);
    await_widget(tab, "Review exclusion", TRUE);
    gtk_editable_set_text(GTK_EDITABLE(tab->entry), "refresh-test");
    click(tab, "Review exclusion");
    await_widget(tab, "Confirm exclusion", TRUE);
    g_assert_nonnull(find_widget(tab->summary, "3 paths", FALSE));
    gtk_editable_set_text(GTK_EDITABLE(tab->entry), "refresh-test/arrival");
    g_assert_null(find_widget(tab->content, "Confirm exclusion", TRUE));
    click(tab, "Review exclusion");
    click(tab, "Confirm exclusion");
    settle();
    await_widget(tab, "Remove rule", TRUE);
    GtkWidget *remove = NULL;
    for (GtkWidget *line = gtk_widget_get_first_child(tab->content); line;
         line = gtk_widget_get_next_sibling(line)) {
        GtkWidget *button = find_widget(line, "Remove rule", TRUE);
        if (button &&
            !g_strcmp0(g_object_get_data(G_OBJECT(button), "rule"), "refresh-test/arrival")) {
            remove = button;
            break;
        }
    }
    g_assert_nonnull(remove);
    g_signal_emit_by_name(remove, "clicked");
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(remove)), ==, "Confirm removal");
    g_signal_emit_by_name(remove, "clicked");
    settle();
    await_widget(tab, "Scan required", FALSE);
    g_assert_cmpstr(lookup(d, id)[scan_timestamp], ==, "0");
    GtkWidget *attention = g_object_get_data(G_OBJECT(d->window), "attention");
    g_assert_true(gtk_widget_get_visible(attention));
    struct page *activity = show(d, jobs, NULL, main_group);
    GtkWidget *notice = find_widget(activity->content, "Scan required", FALSE);
    g_assert_nonnull(notice);
    GtkWidget *open = find_widget(gtk_widget_get_parent(notice), "Open Scan", TRUE);
    g_assert_nonnull(open);
    g_signal_emit_by_name(open, "clicked");
    g_assert_true(current(d, d->active) == tab);
    guint linked = d->sources->len;
    char **previous = lookup(d, id);
    click(tab, "Incremental");
    explorer(d);
    GtkWidget *refreshing = find_widget(d->tree, "Refreshing", TRUE);
    g_assert_nonnull(refreshing);
    g_assert_cmpstr(g_object_get_data(G_OBJECT(refreshing), "id"), ==, id);
    g_assert_true(lookup(d, id) == previous);
    g_assert_cmpuint(d->sources->len, ==, linked);
    g_signal_emit_by_name(refreshing, "clicked");
    g_assert_true(current(d, d->active) == tab);
    settle();
    g_assert_null(find_widget(d->tree, "Refreshing", TRUE));
    g_assert_cmpstr(lookup(d, id)[scan_timestamp], !=, "0");
#ifdef G_OS_UNIX
    FILE *locked = fopen("two/refresh-test/arrival", "rb");
    g_assert_nonnull(locked);
    g_assert_cmpint(flock(fileno(locked), LOCK_EX), ==, 0);
    click(tab, "Refresh");
    settle();
    g_assert_cmpstr(lookup(d, id)[pending], ==, "1");
    await_widget(tab, "Retry file", TRUE);
    check_retry_selection(tab);
    g_assert_cmpint(fclose(locked), ==, 0);
    click(tab, "Retry file");
    settle();
    g_assert_cmpstr(lookup(d, id)[pending], ==, "0");
    g_assert_false(gtk_widget_get_visible(attention));

    /* Exercise metadata-only warnings without depending on the test
     * filesystem's support for extended attributes or ACLs. */
    char **record = lookup(d, id);
    g_assert_cmpuint(g_strv_length(record), >, partial_metadata);
    char *saved = record[partial_metadata];
    record[partial_metadata] = "2";
    source_attention(d);
    g_assert_true(gtk_widget_get_visible(attention));
    GtkWidget *menu = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(attention)));
    g_assert_nonnull(find_widget(menu, "2 incomplete metadata records", FALSE));
    g_autofree char *review = g_strdup_printf("%s    /    Review metadata", record[label]);
    g_assert_nonnull(find_widget(menu, review, TRUE));
    struct page *info = show(d, source_details, id, main_group);
    g_assert_nonnull(find_widget(info->content, "2 incomplete metadata records", FALSE));
    click(info, "Review scan issues");
    g_assert_true(current(d, d->active) == tab);
    close_tab(NULL, info);
    record[partial_metadata] = saved;
    source_attention(d);
    g_assert_false(gtk_widget_get_visible(attention));
#endif
}

static GtkWidget *home_form(struct desk *d, const char *title, const char *submit_text,
                            const char *subject, const char *project_path)
{
    GtkWidget *action_button = find_widget(d->home, title, TRUE);
    g_assert_nonnull(action_button);
    g_signal_emit_by_name(action_button, "clicked");
    GtkWidget *submit_button = find_widget(d->home, submit_text, TRUE);
    g_assert_nonnull(submit_button);
    GtkEditable *item = g_object_get_data(G_OBJECT(submit_button), "subject");
    gtk_editable_set_text(item, subject);
    if (project_path) {
        GtkEditable *name = g_object_get_data(G_OBJECT(submit_button), "name");
        GtkEditable *location = g_object_get_data(G_OBJECT(submit_button), "file");
        gtk_editable_set_text(name, "Quick start");
        gtk_editable_set_text(location, project_path);
    }
    return submit_button;
}

static GtkWidget *folder_dialog(void);

static struct page *open_file_tab(struct desk *d)
{
    unsigned generation = d->generation;
    struct page *previous = current(d, d->active);
    g_assert_nonnull(previous);
    GtkWidget *file = g_object_get_data(G_OBJECT(d->window), "file-button");
    GtkWidget *brand = g_object_get_data(G_OBJECT(d->window), "brand-button");
    g_signal_emit_by_name(file, "clicked");
    struct page *tab = current(d, d->active);
    g_assert_cmpint(tab->type, ==, file_menu_view);
    g_signal_emit_by_name(brand, "clicked");
    g_assert_true(current(d, d->active) == tab);
    g_assert_cmpuint(d->generation, ==, generation);
    g_assert_true(gtk_widget_get_visible(d->workspace));
    g_assert_false(gtk_widget_get_visible(d->home));
    g_assert_nonnull(gtk_widget_get_root(previous->box));
    g_assert_false(d->busy);
    return tab;
}

static void check_file_tab(struct desk *d)
{
    settle();
    g_autofree char *original = g_strdup(d->project);
    unsigned generation = d->generation;
    struct page *tab = open_file_tab(d);
    click(tab, "Open project");
    GtkWidget *run = await_widget(tab, "Save and switch", TRUE);
    GtkEditable *entry = g_object_get_data(G_OBJECT(run), "file");
    g_autofree char *invalid = g_canonicalize_filename("one/original", NULL);
    gtk_editable_set_text(entry, invalid);
    g_signal_emit_by_name(run, "clicked");
    settle();
    g_assert_cmpstr(d->project, ==, original);
    g_assert_cmpuint(d->generation, ==, generation);
    g_assert_true(gtk_widget_is_sensitive(d->body));
    g_assert_cmpstr(gtk_editable_get_text(entry), ==, invalid);
    GtkLabel *warning = g_object_get_data(G_OBJECT(run), "status");
    g_assert_true(*gtk_label_get_text(warning));
    click(tab, "Cancel");
    click(tab, "Close project");
    click(tab, "Cancel");
    close_tab(NULL, tab);
    g_assert_cmpstr(d->project, ==, original);
    g_assert_cmpuint(d->generation, ==, generation);
    tab = open_file_tab(d);
    click(tab, "Close project");
    click(tab, "Save and close");
    settle();
    g_assert_true(gtk_widget_get_visible(d->home));
    g_assert_cmpstr(d->project, ==, "");
}

static void check_home_shortcuts(struct desk *d, const char *target)
{
    check_file_tab(d);
    const guint keys[] = {GDK_KEY_s, GDK_KEY_d};
    const char *modes[] = {"--source", "--archive"};
    for (guint i = 0; i < G_N_ELEMENTS(keys); ++i) {
        g_assert_true(home_key(d, keys[i], GDK_ALT_MASK));
        g_autoptr(GtkWidget) chooser = folder_dialog();
        g_assert_cmpstr(g_object_get_data(G_OBJECT(d->home), "home-mode"), ==, modes[i]);
        g_signal_emit_by_name(find_widget(chooser, "Cancel", TRUE), "clicked");
        g_assert_true(gtk_widget_get_visible(d->home));
        g_assert_false(d->busy);
    }
    GtkWidget *open = home_form(d, "Open archive", "Inspect archive", target, NULL);
    /* Even a cached path must go through the asynchronous check. An edit
     * made before completion cancels the submitted intent, including when
     * the user edits back to the original value or dismisses the form. */
    g_signal_emit_by_name(open, "clicked");
    g_assert_cmpuint(d->path_checks, ==, 1);
    GtkEditable *subject = g_object_get_data(G_OBJECT(open), "subject");
    gtk_editable_set_text(subject, "/");
    gtk_editable_set_text(subject, target);
    settle();
    g_assert_true(gtk_widget_get_visible(d->home));
    g_signal_emit_by_name(open, "clicked");
    g_assert_true(home_key(d, GDK_KEY_Escape, 0));
    settle();
    g_assert_true(gtk_widget_get_visible(d->home));
    g_assert_null(g_object_get_data(G_OBJECT(d->home), "form-status"));
    open = home_form(d, "Open archive", "Inspect archive", target, NULL);
    g_signal_emit_by_name(open, "clicked");
    settle();
    struct page *physical = current(d, d->active);
    g_assert_cmpint(physical->type, ==, archive);
    g_assert_cmpstr(d->project, ==, "");
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(physical->entry)), ==, target);
    click(physical, "Verify archive database");
    await_widget(physical, "Archive database verified", FALSE);
    close_tab(NULL, physical);
    g_assert_true(gtk_widget_get_visible(d->home));

    g_autofree char *catalog_file = g_canonicalize_filename("second.cci", NULL);
    g_autofree char *project_path = g_canonicalize_filename("catalog-project.ccp", NULL);
    g_autofree char *bad = g_canonicalize_filename("one/original", NULL);
    GtkWidget *create =
        home_form(d, "Open catalog", "Create project and open catalog", bad, project_path);
    g_signal_emit_by_name(create, "clicked");
    settle();
    g_assert_false(g_file_test(project_path, G_FILE_TEST_EXISTS));
    GtkLabel *warning = g_object_get_data(G_OBJECT(create), "status");
    g_assert_true(*gtk_label_get_text(warning));
    GtkEditable *item = g_object_get_data(G_OBJECT(create), "subject");
    g_assert_cmpstr(gtk_editable_get_text(item), ==, bad);
    gtk_editable_set_text(item, catalog_file);
    g_signal_emit_by_name(create, "clicked");
    settle();
    struct page *browser = current(d, d->active);
    g_assert_cmpint(browser->type, ==, files);
    await_widget(browser, "alias", TRUE);
    g_assert_cmpstr(lookup(d, browser->id)[root], ==, "");
    struct page *file_tab = open_file_tab(d);
    click(file_tab, "Open project");
    GtkWidget *switch_button = await_widget(file_tab, "Save and switch", TRUE);
    g_autofree char *old_project = g_canonicalize_filename("collection.ccp", NULL);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(switch_button), "file"), old_project);
    g_signal_emit_by_name(switch_button, "clicked");
    settle();
    g_assert_cmpstr(d->project, ==, old_project);
    file_tab = open_file_tab(d);
    click(file_tab, "Close project");
    click(file_tab, "Save and close");
    settle();

    g_autofree char *folder = g_canonicalize_filename("two", NULL);
    g_autofree char *scan_project = g_canonicalize_filename("scan-project.ccp", NULL);
    GtkWidget *start = home_form(d, "Index a mounted source", "Create project and review scope",
                                 folder, scan_project);
    g_signal_emit_by_name(start, "clicked");
    settle();
    struct page *new_source = current(d, d->active);
    g_assert_cmpint(new_source->type, ==, add_source);
    GtkWidget *review = await_widget(new_source, "Scan entire source", TRUE);
    GtkEditable *root_entry = g_object_get_data(G_OBJECT(review), "root");
    g_assert_cmpstr(gtk_editable_get_text(root_entry), ==, folder);
    g_assert_cmpuint(d->sources->len, ==, 0);
    g_assert_false(d->busy);
}

static void check_preset_work(struct desk *d)
{
    char **second = g_ptr_array_index(d->sources, 1);
    struct page *marked = show(d, files, second[uuid], main_group);
    await_widget(marked, "anchor", TRUE);
    g_autoptr(GKeyFile) key = capture_layout(d, FALSE);
    g_hash_table_replace(d->layouts, g_strdup("Keep work"), g_key_file_to_data(key, NULL, NULL));
    g_hash_table_add(marked->marks, g_strdup("refresh-test/anchor"));
    marked->sort_key = -3;
    struct page *form = show(d, add_source, NULL, main_group);
    GtkWidget *review = await_widget(form, "Scan entire source", TRUE);
    GtkEditable *root_entry = g_object_get_data(G_OBJECT(review), "root");
    gtk_editable_set_text(root_entry, "/pending");
    g_autoptr(GtkWidget) apply = g_object_ref_sink(gtk_button_new());
    g_object_set_data(G_OBJECT(apply), "name", "Keep work");
    apply_preset(apply, d);
    g_assert_true(gtk_widget_get_root(marked->box) == GTK_ROOT(d->window));
    g_assert_true(gtk_widget_get_root(form->box) == GTK_ROOT(d->window));
    g_assert_cmpstr(gtk_editable_get_text(root_entry), ==, "/pending");
    g_assert_true(g_hash_table_contains(marked->marks, "refresh-test/anchor"));
    g_assert_cmpint(marked->sort_key, ==, -3);
    undo_layout(d);
    g_assert_true(gtk_widget_get_root(marked->box) == GTK_ROOT(d->window));
    g_assert_true(g_hash_table_contains(marked->marks, "refresh-test/anchor"));
    g_hash_table_remove_all(marked->marks);
    g_hash_table_remove(d->layouts, "Keep work");
    close_tab(NULL, form);
}

static void check_preferences(struct desk *d)
{
    struct page *tab = show(d, search, NULL, main_group);
    GtkWidget *menu = NULL, *entry = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(tab->header); w;
         w = gtk_widget_get_next_sibling(w)) {
        if (GTK_IS_MENU_BUTTON(w) &&
            !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Saved"))
            menu = w;
        if (GTK_IS_ENTRY(w))
            entry = w;
    }
    g_assert_nonnull(menu);
    g_assert_nonnull(entry);
    gtk_editable_set_text(GTK_EDITABLE(entry), "folder;name");
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *save = find_widget(popover, "Save current search", TRUE);
    g_assert_nonnull(save);
    g_signal_emit_by_name(save, "clicked");
    settle();
    g_assert_true(g_hash_table_contains(d->searches, "folder;name"));
    for (guint palette = 0; palette < CC_PRESET_COUNT; ++palette) {
        d->palette = palette;
        theme(d);
        g_autoptr(GKeyFile) state = capture_layout(d, TRUE);
        d->palette = 0;
        restore_appearance(d, state);
        g_assert_cmpuint(d->palette, ==, palette);
    }
    cc_open_appearance(d, "scale");
    struct page *styles = current(d, d->active);
    g_assert_cmpint(styles->type, ==, appearance_view);
    GtkWidget *popup = styles->box;
    GtkSpinButton *scale = g_object_get_data(G_OBJECT(popup), "scale");
    while (!gtk_widget_get_mapped(GTK_WIDGET(scale))) {
        pump("appearance preview");
    }
    gtk_spin_button_set_value(scale, 137.5);
    g_assert_cmpfloat(d->scale, ==, 137.5);
    close_tab(NULL, styles);
    while (d->scale != 100) {
        pump("discard preview");
    }
    d->palette = 3;
    d->family = 1;
    d->compact = TRUE;
    zoom(d, 300);
    g_autoptr(GKeyFile) key = capture_layout(d, TRUE);
    zoom(d, -500);
    g_assert_cmpuint(d->scale, ==, 50);
    g_hash_table_remove_all(d->searches);
    restore_searches(d, key);
    restore_appearance(d, key);
    g_assert_cmpuint(d->scale, ==, 400);
    g_assert_cmpuint(d->palette, ==, 3);
    g_assert_true(d->compact);
    g_assert_true(g_hash_table_contains(d->searches, "folder;name"));
    zoom(d, 0);
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *recall = find_widget(popover, "folder;name", TRUE);
    g_assert_nonnull(recall);
    g_signal_emit_by_name(recall, "clicked");
    g_assert_cmpstr(tab->path, ==, "folder;name");
    settle();
}

static void check_reports(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *menu = NULL;
    while (!menu) {
        for (GtkWidget *w = gtk_widget_get_first_child(p->header); w;
             w = gtk_widget_get_next_sibling(w))
            if (GTK_IS_MENU_BUTTON(w) &&
                !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Report"))
                menu = w;
        if (!menu)
            pump("report menu");
    }
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *export;
    while (!(export = find_widget(popover, "Export jsonl", TRUE)))
        pump("validated report scope");
    g_assert_nonnull(find_widget(popover, "Up to five example paths", FALSE));
    if (p->type == search) {
        g_assert_nonnull(find_widget(popover, "101 files    /", FALSE));
        g_assert_nonnull(find_widget(popover, "Primary    /    private-000", FALSE));
    }
    GtkEditable *file = g_object_get_data(G_OBJECT(export), "file");
    g_autofree char *path =
        g_canonicalize_filename(p->type == search ? "search.jsonl" : "project.jsonl", NULL);
    gtk_editable_set_text(file, path);
    g_signal_emit_by_name(export, "clicked");
    settle();
    g_autofree char *report = NULL;
    g_assert_true(g_file_get_contents(path, &report, NULL, NULL));
    g_assert_nonnull(strstr(report, "total"));
    if (p->type == search) {
        g_assert_nonnull(strstr(report, "private-000"));
        g_assert_nonnull(strstr(report, "private-100"));
        g_assert_null(strstr(report, "future-"));
        return;
    }
    const char *args[] = {d->cli, "report", d->project, "html", NULL};
    project_report(d, path, args);
    settle();
    g_assert_false(d->busy);
    g_autofree char *bad_path = g_canonicalize_filename("one/report.html", NULL);
    project_report(d, bad_path, args);
    settle();
    g_assert_false(d->busy);
    g_assert_false(g_file_test(bad_path, G_FILE_TEST_EXISTS));
    g_autofree char *bad = g_canonicalize_filename("invalid.html", NULL);
    const char *invalid[] = {d->cli, "report", d->project, "html", "missing", NULL};
    project_report(d, bad, invalid);
    settle();
    g_assert_false(g_file_test(bad, G_FILE_TEST_EXISTS));
}

static void check_table_columns(struct page *p)
{
    GtkWidget *row = gtk_widget_get_first_child(p->table);
    GtkWidget *cell = gtk_widget_get_first_child(row);
    for (GtkWidget *h = gtk_widget_get_first_child(p->headings); h;
         h = gtk_widget_get_next_sibling(h)) {
        g_assert_nonnull(cell);
        int heading_width, cell_width;
        gtk_widget_get_size_request(h, &heading_width, NULL);
        gtk_widget_get_size_request(cell, &cell_width, NULL);
        g_assert_cmpint(cell_width, ==, heading_width);
        GObject *header = g_object_get_data(G_OBJECT(h), "header");
        int key = GPOINTER_TO_INT(g_object_get_data(header, "column"));
        if (key == 7)
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(cell)), ==, "Verified");
        if (key == (p->type == files ? 2 : 8))
            g_assert_nonnull(strchr(gtk_label_get_text(GTK_LABEL(cell)), ':'));
        cell = gtk_widget_get_next_sibling(cell);
    }
    g_assert_null(cell);
}

#include "typography_ui.h"

static void check_search(struct desk *d)
{
    struct page *p = show(d, search, NULL, main_group);
    GtkWidget *menu = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(p->header); w;
         w = gtk_widget_get_next_sibling(w))
        if (GTK_IS_MENU_BUTTON(w) &&
            !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Filters"))
            menu = w;
    g_assert_nonnull(menu);
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *pop = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    GtkWidget *form = cc_menu_get_content(pop);
    GtkWidget *field =
        gtk_widget_get_next_sibling(gtk_widget_get_next_sibling(gtk_widget_get_first_child(form)));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(field), 3);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(field), 10);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(p->header), "query"), "private-");
    g_signal_emit_by_name(find_widget(pop, "Add filter and search", TRUE), "clicked");
    g_assert_cmpstr(p->path, ==, "? path:\"private-\" plan:\"in\"");
    await_widget(p, "private-000", TRUE);
    await_widget(p, "Verified", FALSE);
    check_table_columns(p);
    check_typography(p);
    check_reports(p);
    await_widget(p, "private-000", TRUE);
    GtkWidget *all = find_widget(p->actions, "Review all matching files", TRUE);
    g_assert_nonnull(all);
    g_signal_emit_by_name(all, "clicked");
    while (p->impact_pending) {
        pump("whole query preview");
    }
    g_assert_true(p->impact_valid);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(p->summary)), "101 duplicates"));
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 0);
    GtkWidget *cancel = find_widget(p->review, "Cancel", TRUE);
    g_signal_emit_by_name(cancel, "clicked");
    await_widget(p, "private-000", TRUE);
    first_paint(p->table);
    GtkWidget *start = gtk_widget_get_first_child(p->table);
    gtk_widget_grab_focus(g_object_get_data(G_OBJECT(start), "name-button"));
    g_assert_true(browser_key(p, GDK_KEY_Home, 0));
    g_assert_true(browser_key(p, GDK_KEY_Insert, 0));
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 1);
    g_assert_true(browser_key(p, GDK_KEY_End, 0));
    await_widget(p, "private-100", TRUE);
    g_assert_cmpstr(p->selection, ==, "private-100");
    while (!cc_visible_selection(p))
        pump("last visible search result");
    g_assert_true(browser_key(p, GDK_KEY_space, 0));
    g_assert_cmpuint(g_hash_table_size(p->marks), ==, 2);
    g_assert_true(browser_key(p, GDK_KEY_Home, 0));
    await_widget(p, "private-000", TRUE);
    g_signal_emit_by_name(find_widget(p->review, "Clear", TRUE), "clicked");
    await_widget(p, "private-000", TRUE);
    g_signal_emit_by_name(find_widget(p->headings, "NAME", TRUE), "clicked");
    await_widget(p, "private-000", TRUE);
    g_assert_null(find_widget(p->content, "private-100", TRUE));
    g_assert_cmpstr(p->selection, ==, "private-000");
    g_signal_emit_by_name(find_widget(p->headings, "NAME", TRUE), "clicked");
    GtkWidget *retained = await_widget(p, "private-000", TRUE);
    g_assert_cmpuint(p->offset, ==, 100);
    g_assert_cmpstr(p->selection, ==, "private-000");
    g_assert_null(find_widget(p->content, "private-100", TRUE));
    gtk_widget_grab_focus(retained);
    g_assert_true(browser_key(p, GDK_KEY_Home, 0));
    await_widget(p, "private-100", TRUE);
    g_assert_cmpuint(p->offset, ==, 0);
    g_assert_null(find_widget(p->content, "private-000", TRUE));
    g_assert_cmpstr(g_object_get_data(G_OBJECT(gtk_widget_get_first_child(p->table)), "mark-path"),
                    ==, "private-100");
    gtk_widget_grab_focus(await_widget(p, "private-100", TRUE));
    g_assert_true(browser_key(p, GDK_KEY_Page_Down, GDK_CONTROL_MASK));
    scroll_to_widget(p, "private-000", TRUE);
    g_assert_nonnull(find_widget(p->content, "private-100", TRUE));
    GtkEditable *entry = g_object_get_data(G_OBJECT(p->header), "query");
    gtk_editable_set_text(entry, "? sources:2 paths:2 status:verified");
    g_signal_emit_by_name(entry, "activate");
    await_widget(p, "original", TRUE);
    await_widget(p, "alias", TRUE);
    g_assert_null(find_widget(p->content, "private-", TRUE));
    GtkWidget *hit = await_widget(p, "original", TRUE);
    GtkWidget *badges = find_widget(p->content, "2   A B", FALSE);
    g_assert_nonnull(badges);
    const char *names = gtk_widget_get_tooltip_text(badges);
    g_assert_nonnull(strstr(names, "A    Primary    /    Offline"));
    g_assert_nonnull(strstr(names, "B    Secondary    /    Online"));
    guint serial = p->serial;
    gboolean shown = FALSE;
    g_autoptr(GObject) tooltip = g_object_new(GTK_TYPE_TOOLTIP, NULL);
    g_signal_emit_by_name(hit, "query-tooltip", 1, 1, FALSE, tooltip, &shown);
    while (!strstr(gtk_widget_get_tooltip_text(hit), "Secondary    /    alias"))
        pump("offline location tooltip");
    g_assert_cmpstr(g_object_get_data(G_OBJECT(hit), "other-location"), ==, "Secondary / alias");
    g_assert_cmpuint(p->serial, ==, serial);
    g_assert_true(!p->selection || !*p->selection);
    request_locations_hint(d, await_widget(p, "alias", TRUE));
    click(p, "original");
    struct page *inspector = current(d, lower_group);
    g_assert_cmpint(inspector->type, ==, preview);
    await_widget(inspector, "unknown", FALSE);
    click(inspector, "alias");
    await_widget(inspector, "KNOWN LOCATIONS", FALSE);
    g_assert_true(inspector->pinned);
    g_assert_cmpstr(inspector->selection, ==, "alias");
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(inspector->entry)), ==, "alias");
    g_assert_cmpstr(d->selected, ==, "original");
    g_assert_cmpstr(inspector->path, !=, d->selected_id);
    click(inspector, "Show hex");
    GtkWidget *bytes = await_widget(inspector, "00000000  73 68 61 72 65 64", FALSE);
    GtkWidget *hex_frame = gtk_widget_get_ancestor(bytes, GTK_TYPE_SCROLLED_WINDOW);
    g_assert_true(hex_frame != inspector->scroller);
    GtkAdjustment *hex_y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(hex_frame));
    while (!find_widget(hex_frame, "00000200  00 00", FALSE)) {
        gtk_adjustment_set_value(hex_y, gtk_adjustment_get_upper(hex_y));
        pump("continuous hex preview");
    }
    g_assert_true(bytes == find_widget(hex_frame, "00000000  73 68", FALSE));
    g_assert_null(find_widget(hex_frame, "Loading…", TRUE));
    click(inspector, "Show preview");
    await_widget(inspector, "Show hex", TRUE);
    g_assert_cmpstr(inspector->selection, ==, "alias");
    GtkWidget *details = find_widget(inspector->header, "Details", TRUE);
    g_assert_nonnull(details);
    g_signal_emit_by_name(details, "clicked");
    struct page *detail = current(d, d->active);
    g_assert_cmpint(detail->type, ==, file_details);
    await_widget(detail, "KNOWN LOCATIONS", FALSE);
    g_assert_cmpstr(detail->selection, ==, "alias");
    g_assert_nonnull(find_widget(detail->content, "Sources   A B", FALSE));
    close_tab(NULL, detail);
    close_tab(NULL, inspector);
    g_autoptr(GString) escaped = search_expression("?? A\"\\B");
    g_assert_cmpstr(escaped->str, ==, "? path:\"? A\\\"\\\\B\"");
    close_tab(NULL, p);
}

static void filter_files(struct page *source, const char *name)
{
    GtkWidget *entry = gtk_widget_get_first_child(source->header);
    while (entry && !GTK_IS_ENTRY(entry))
        entry = gtk_widget_get_next_sibling(entry);
    g_assert_nonnull(entry);
    gtk_editable_set_text(GTK_EDITABLE(entry), name);
    g_signal_emit_by_name(entry, "activate");
}

static void check_folder_focus(struct page *source)
{
    GtkWidget *first = await_widget(source, "future-000", TRUE);
    gtk_widget_grab_focus(first);
    g_assert_true(browser_key(source, GDK_KEY_Page_Down, GDK_CONTROL_MASK));
    scroll_to_widget(source, "future-100", TRUE);
    click(source, "future-100");
    g_assert_nonnull(find_widget(source->content, "future-000", TRUE));
    g_assert_true(browser_key(source, GDK_KEY_F6, GDK_CONTROL_MASK));
    await_widget(source, "future-100", TRUE);
    g_assert_cmpuint(source->offset, ==, 0);
    g_assert_cmpstr(source->selection, ==, "future-100");
    g_assert_true(browser_key(source, GDK_KEY_F3, GDK_CONTROL_MASK));
    await_widget(source, "future-100", TRUE);
    g_assert_cmpuint(source->offset, ==, 100);
    filter_files(source, "future-100");
    await_widget(source, "future-100", TRUE);
    g_assert_cmpuint(source->offset, ==, 0);
    filter_files(source, "");
    await_widget(source, "future-100", TRUE);
    g_assert_cmpuint(source->offset, ==, 100);
    g_assert_cmpstr(source->selection, ==, "future-100");
    filter_files(source, "future-00");
    g_assert_null(source->table);
    guint busy = source->desk->busy;
    review_action(source, "reject", "on");
    g_assert_cmpuint(source->desk->busy, ==, busy);
    await_widget(source, "future-000", TRUE);
    g_assert_cmpstr(source->selection, ==, "");
    g_assert_null(find_widget(source->content, "future-100", TRUE));
    filter_files(source, "future-");
}

static void check_advance(struct desk *d, const char *id)
{
    struct page *source = show(d, files, id, main_group);
    replace(&source->folder_filter, "future-");
    render(source);
    check_folder_focus(source);
    /* Advance across the first mounted batch, then undo across the boundary. */
    GtkWidget *last = await_widget(source, "future-049", TRUE);
    first_paint(source->table);
    GtkAdjustment *scroll_y =
        gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(source->scroller));
    graphene_rect_t area;
    g_assert_true(gtk_widget_compute_bounds(last, source->content, &area));
    double position = area.origin.y - 60;
    gtk_adjustment_set_value(scroll_y, position);
    first_paint(source->table);
    click(source, "future-049");
    g_assert_true(cc_visible_selection(source));
    g_assert_nonnull(find_widget(source->content, "1   B", FALSE));
    GtkCheckButton *advance = g_object_get_data(G_OBJECT(source->actions), "advance");
    g_assert_false(gtk_check_button_get_active(advance));
    gtk_check_button_set_active(advance, TRUE);
    g_assert_true(source->advance);
    g_autoptr(GKeyFile) key = capture_layout(d, TRUE);
    int tab = gtk_notebook_get_current_page(GTK_NOTEBOOK(d->books[main_group]));
    g_autofree char *group = g_strdup_printf("tab0.%d", tab);
    g_assert_true(g_key_file_get_boolean(key, group, "advance", NULL));
    gtk_editable_set_text(GTK_EDITABLE(source->entry), "Sorted/result-000");
    add_selected(source);
    g_signal_emit_by_name(review_button(source, "Cancel"), "clicked");
    g_assert_cmpstr(source->selection, ==, "future-049");
    g_assert_cmpuint(d->placements, ==, 101);

    gtk_adjustment_set_value(scroll_y, position);
    first_paint(source->table);
    g_assert_true(cc_visible_selection(source));
    gtk_editable_set_text(GTK_EDITABLE(source->entry), "future-049");
    add_selected(source);
    while (d->placements == 101) {
        pump("single item plan addition");
    }
    await_widget(source, "future-050", TRUE);
    g_assert_cmpuint(d->placements, ==, 102);
    g_assert_cmpuint(source->offset, ==, CC_FILE_BATCH);
    g_assert_cmpstr(source->selection, ==, "future-050");
    g_assert_cmpstr(d->selected, ==, "future-050");
    replace(&source->path, "refresh-test");
    replace(&source->folder_filter, "");
    source->offset = 0;
    render(source);
    await_widget(source, "arrival", TRUE);
    request(d, NULL, changed, "undo", d->project, NULL);
    settle();
    await_widget(source, "future-049", TRUE);
    g_assert_cmpstr(source->selection, ==, "future-049");
    g_assert_cmpstr(source->path, ==, "");
    g_assert_cmpstr(source->folder_filter, ==, "future-");
    while (gtk_adjustment_get_value(scroll_y) != position) {
        pump("review scroll after undo");
    }
    g_assert_cmpuint(source->offset, ==, 0);
    g_assert_cmpuint(d->placements, ==, 101);
    g_assert_true(browser_key(source, GDK_KEY_f, GDK_CONTROL_MASK));
    click(source, "future-000");
    gtk_adjustment_set_value(scroll_y, 0);
    first_paint(source->table);
    g_assert_true(cc_visible_selection(source));
    add_selected(source);
    while (d->placements == 101) {
        pump("eligible plan addition");
    }
    await_widget(source, "future-001", TRUE);
    g_assert_cmpstr(source->selection, ==, "future-001");
    request(d, NULL, changed, "undo", d->project, NULL);
    settle();
    await_widget(source, "future-000", TRUE);
    g_assert_cmpstr(source->selection, ==, "future-000");
    replace(&source->folder_filter, "missing-entry");
    render(source);
    await_widget(source, "No matching eligible entries", FALSE);
    g_assert_cmpuint(d->placements, ==, 101);
    close_tab(NULL, source);
    struct page *inspector = current(d, lower_group);
    if (inspector && inspector->type == preview) {
        close_tab(NULL, inspector);
    }
}

static void check_workspace_scale(struct page *source)
{
    struct desk *d = source->desk;
    GtkWidget *first = gtk_widget_get_first_child(source->headings);
    const int scales[] = {50, 100, 150, 200, 400, 100};
    int logical_width = source->widths[0];
    guint serial = source->serial;
    for (guint i = 0; i < G_N_ELEMENTS(scales); ++i) {
        zoom(d, scales[i] - (int)d->scale);
        int pixels, width, height;
        gtk_widget_get_size_request(first, &pixels, NULL);
        g_assert_cmpint(pixels, ==, (logical_width * scales[i] + 50) / 100);
        g_assert_cmpint(source->widths[0], ==, logical_width);
        check_table_columns(source);
        gtk_widget_measure(d->body, GTK_ORIENTATION_HORIZONTAL, -1, &width, NULL, NULL, NULL);
        gtk_widget_measure(d->body, GTK_ORIENTATION_VERTICAL, 1280, &height, NULL, NULL, NULL);
        g_assert_cmpint(width, <=, 1280);
        g_assert_cmpint(height, <=, 800);
        if (scales[i] == 400) {
            GtkWidget *frame = gtk_widget_get_ancestor(source->header, GTK_TYPE_SCROLLED_WINDOW);
            GtkPolicyType horizontal;
            g_assert_nonnull(frame);
            gtk_scrolled_window_get_policy(GTK_SCROLLED_WINDOW(frame), &horizontal, NULL);
            g_assert_cmpint(horizontal, ==, GTK_POLICY_AUTOMATIC);
        }
    }
    g_assert_cmpuint(source->serial, ==, serial);
}

static void check_folder_updates(struct desk *d, const char *id)
{
    struct page *source = show(d, files, id, main_group);
    GtkWidget *folder = await_widget(source, "refresh-test", TRUE);
    g_signal_emit_by_name(gtk_widget_get_prev_sibling(folder), "clicked");
    await_widget(source, "anchor", TRUE);
    g_assert_cmpstr(source->path, ==, "refresh-test");
    check_typography(source);
    check_workspace_scale(source);
    g_assert_true(g_file_set_contents("two/refresh-test/arrival", "new arrival", -1, NULL));
    g_autofree char *snapshot = g_strdup(d->snapshot);
    g_autofree char *token = g_strdup(lookup(d, id)[publication_token]);
    g_autofree char *before = NULL;
    gsize length = 0;
    g_assert_true(g_file_get_contents("second.cci", &before, &length, NULL));
    GtkWidget *menu = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(source->header); w;
         w = gtk_widget_get_next_sibling(w))
        if (GTK_IS_MENU_BUTTON(w) &&
            !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Refresh folder"))
            menu = w;
    g_assert_nonnull(menu);
    gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
    GtkWidget *pop = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu)));
    g_signal_emit_by_name(find_widget(pop, "Check direct children", TRUE), "clicked");
    g_assert_false(d->busy);
    GtkLabel *result = g_object_get_data(G_OBJECT(source->header), "child-check-label");
    while (!strstr(gtk_label_get_text(result), "1 added    /    0 missing"))
        pump("immediate children check");
    GtkCheckButton *watch = g_object_get_data(G_OBJECT(menu), "periodic-check");
    g_assert_nonnull(watch);
    guint serial = source->serial;
    gtk_check_button_set_active(watch, TRUE);
    while (!strstr(gtk_label_get_text(result), "Checked at")) {
        pump("background folder check");
    }
    g_assert_cmpuint(source->serial, ==, serial);
    g_assert_true(gtk_widget_has_css_class(menu, "gold"));
    gtk_check_button_set_active(watch, FALSE);
    g_autofree char *after = NULL;
    gsize size = 0;
    g_assert_true(g_file_get_contents("second.cci", &after, &size, NULL));
    g_assert_cmpmem(before, length, after, size);
    g_assert_cmpstr(snapshot, ==, d->snapshot);
    g_assert_null(find_widget(source->content, "arrival", TRUE));
    g_signal_emit_by_name(find_widget(pop, "Update folder", TRUE), "clicked");
    struct page *job = current(d, main_group);
    g_assert_cmpint(job->type, ==, scan);
    g_assert_true(gtk_widget_get_sensitive(job->stop));
    settle();
    g_assert_cmpstr(token, !=, lookup(d, id)[publication_token]);
    g_assert_cmpuint(d->placements, ==, 101);
    source = show(d, files, id, main_group);
    await_widget(source, "arrival", TRUE);
    close_tab(NULL, source);
}

static void check_pinned_previews(struct desk *d)
{
    forget_layout(d);
    close_views(d);
    char **first = g_ptr_array_index(d->sources, 0);
    replace(&d->selected_id, first[uuid]);
    replace(&d->selected, "original");
    struct page *left = show(d, preview, NULL, lower_group);
    click(left, "alias");
    g_assert_true(left->pinned);
    place_tab(left, main_group);
    split_view(d, split_right);
    struct page *right = current(d, base_groups);
    g_assert_true(right->pinned);
    click(right, "original");
    g_assert_cmpstr(right->path, !=, left->path);

    /* Browsing leaves both pins visible. Explicit F3 opens a follower.
     * The follower is deliberately between two pins in restore order. */
    struct page *source = show(d, files, first[uuid], side_group);
    click(source, "private-000");
    first_paint(source->table);
    g_assert_null(current(d, lower_group));
    preview_selected(source);
    struct page *follower = current(d, lower_group);
    g_assert_nonnull(follower);
    g_assert_false(follower->pinned);
    g_assert_cmpstr(follower->selection, ==, "private-000");
    click(source, "private-001");
    g_assert_cmpstr(follower->selection, ==, "private-001");
    g_assert_cmpstr(left->selection, ==, "alias");
    g_assert_cmpstr(right->selection, ==, "original");
    preview_selected(right);
    g_assert_cmpint(d->active, ==, base_groups);
    /* A logical selection can change without another GTK focus-enter event. */
    d->active = lower_group;
    preview_selected(right);
    g_assert_cmpint(d->active, ==, base_groups);
    g_assert_true(current(d, d->active) == right);
    g_assert_cmpstr(right->selection, ==, "original");
    g_assert_cmpstr(follower->selection, ==, "private-001");
    set_tab_pin(left, TRUE);
    close_tab(NULL, left);
    g_assert_true(current(d, main_group) == left);
    left->media_position = 3;
    g_autoptr(GKeyFile) key = capture_layout(d, TRUE);
    forget_layout(d);
    close_views(d);
    replace(&d->selected, "");
    replace(&d->selected_id, "");
    apply_snapshot(d, key, FALSE);
    g_assert_cmpstr(d->selected, ==, "private-001");
    g_assert_cmpstr(d->selected_id, ==, first[uuid]);
    g_assert_cmpstr(current(d, main_group)->selection, ==, "alias");
    g_assert_true(current(d, main_group)->tab_pinned);
    g_assert_cmpuint(current(d, main_group)->media_position, ==, 3);
    g_assert_cmpstr(current(d, base_groups)->selection, ==, "original");
    follower = current(d, lower_group);
    render(follower);
    g_assert_cmpstr(follower->selection, ==, "private-001");
    await_widget(follower, "KNOWN LOCATIONS", FALSE);
    close_views(d);
    restore_tree(d, base_groups, NULL);
    show(d, overview, NULL, main_group);

    /* Deliver consecutive splits before GTK gets a chance to allocate
     * the first child. Each divider needs a usable initial position. */
    g_assert_true(split_at(d, main_group, split_right, NULL));
    g_assert_true(split_at(d, base_groups, split_below, NULL));
    g_assert_true(split_at(d, base_groups + 1, split_left, NULL));
    g_assert_true(split_at(d, base_groups + 2, split_above, NULL));
    for (int i = base_groups; i < base_groups + 4; ++i)
        g_assert_cmpint(gtk_paned_get_position(GTK_PANED(d->panes[i])), >, 10);
    forget_layout(d);
    close_views(d);
    restore_tree(d, base_groups, NULL);
    show(d, overview, NULL, main_group);
}

static gint64 started;

static struct page *restored_tab(struct desk *d, int group, int pos)
{
    GtkWidget *w = gtk_notebook_get_nth_page(GTK_NOTEBOOK(d->books[group]), pos);
    g_assert_nonnull(w);
    return g_object_get_data(G_OBJECT(w), "page");
}

static void painted(GdkFrameClock *clock, gpointer data)
{
    (void)clock;
    *(gint64 *)data = g_get_monotonic_time();
}

static gint64 first_paint(GtkWidget *widget)
{
    while (!gtk_widget_get_mapped(widget))
        pump("visible widget");
    GdkFrameClock *clock = gtk_widget_get_frame_clock(widget);
    gint64 stamp = 0;
    gulong signal = g_signal_connect(clock, "after-paint", G_CALLBACK(painted), &stamp);
    gtk_widget_queue_draw(widget);
    while (!stamp)
        pump("first paint");
    g_signal_handler_disconnect(clock, signal);
    return stamp;
}

/* Prove that shutdown waits even for a request whose main-context
 * callback cannot run until after gtk_window_destroy() returns. */
static gboolean drained;

static void finish_after_close(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    (void)data;
    (void)cancel;
    g_task_return_boolean(task, TRUE);
}

static void check_drained(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    struct desk *d = data;
    g_assert_true(d->stopped);
    drained = g_task_propagate_boolean(G_TASK(result), NULL);
}

static void check_accessible_controls(struct desk *d)
{
    GtkWidget *rail = g_object_get_data(G_OBJECT(d->window), "rail");
    GtkWidget *find = g_object_get_data(G_OBJECT(rail), "find");
    g_assert_nonnull(find);
    gtk_test_accessible_assert_property(find, GTK_ACCESSIBLE_PROPERTY_LABEL, "Find");
    GtkNotebook *book = GTK_NOTEBOOK(d->books[main_group]);
    struct page *p = current(d, main_group);
    GtkWidget *tab_label = gtk_notebook_get_tab_label(book, p->box);
    GtkWidget *close = gtk_widget_get_last_child(tab_label);
    gtk_test_accessible_assert_property(close, GTK_ACCESSIBLE_PROPERTY_LABEL,
                                        "Close tab    Ctrl+W");
    set_tab_pin(p, TRUE);
    gtk_test_accessible_assert_property(close, GTK_ACCESSIBLE_PROPERTY_LABEL,
                                        "Unpin tab    Ctrl+Alt+P");
    set_tab_pin(p, FALSE);
    GtkWidget *form = column(NULL, 4);
    g_object_ref_sink(form);
    GtkWidget *entry = input(form, "Destination folder", "Sorted");
    gtk_test_accessible_assert_property(entry, GTK_ACCESSIBLE_PROPERTY_LABEL, "Destination folder");
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Relative output path");
    gtk_test_accessible_assert_property(entry, GTK_ACCESSIBLE_PROPERTY_LABEL,
                                        "Relative output path");
    g_object_unref(form);
}

static void tooltip_visibility(GtkWidget *widget, GParamSpec *property, gpointer data)
{
    (void)widget;
    (void)property;
    ++*(unsigned *)data;
}

static void check_restored_hints(struct desk *d)
{
    struct page *p = current(d, main_group);
    char **source = lookup(d, p->id);
    g_assert_nonnull(source);
    g_assert_true(g_uuid_string_is_valid(source[publication_token]));
    g_assert_cmpstr(p->publication, ==, source[publication_token]);
    GtkWidget *line = gtk_widget_get_first_child(p->table);
    GtkWidget *name = g_object_get_data(G_OBJECT(line), "name-button");
    GtkWidget *mark = g_object_get_data(G_OBJECT(line), "mark-check");
    g_assert_true(gtk_widget_get_mapped(name));
    g_assert_true(gtk_widget_get_visible(mark));
    g_assert_nonnull(strstr(gtk_widget_get_tooltip_text(name), "SHA-512"));
    GtkWidget *name_label = gtk_button_get_child(GTK_BUTTON(name));
    if (GTK_IS_BOX(name_label))
        name_label = gtk_widget_get_last_child(name_label);
    g_assert_nonnull(strstr(gtk_widget_get_tooltip_text(mark),
                            gtk_label_get_text(GTK_LABEL(name_label))));
    unsigned changes = 0;
    gulong signal =
        g_signal_connect(name, "notify::visible", G_CALLBACK(tooltip_visibility), &changes);
    g_autofree char *tip = g_strdup(gtk_widget_get_tooltip_text(name));
    cc_initial_tooltip(name, tip);
    g_signal_handler_disconnect(name, signal);
    g_assert_cmpuint(changes, ==, 0);
    g_autoptr(GtkWidget) hidden = g_object_ref_sink(caption(NULL, NULL, "Detail"));
    g_assert_true(gtk_widget_get_visible(hidden));
    gtk_widget_set_visible(hidden, FALSE);
    cc_initial_tooltip(hidden, "Updated help");
    g_assert_false(gtk_widget_get_visible(hidden));
    g_assert_cmpstr(gtk_widget_get_tooltip_text(hidden), ==, "Updated help");
    g_assert_cmpuint(g_hash_table_size(d->stats), ==, d->sources->len);
}

static void check_large_marks(struct page *p);

static int compare_switch_times(const void *a, const void *b)
{
    gint64 left = *(const gint64 *)a, right = *(const gint64 *)b;
    return (left > right) - (left < right);
}

/* Include tab activation, resolving any deferred query and painting real rows.
 * Keep the first use of a folder separate from repeat visits. */
static void measure_file_tabs(struct desk *d, GtkNotebook *book)
{
    const int first[] = {7, 2, 6, 3, 5, 1, 8, 4, 9};
    guint samples = g_getenv("CC_WORKSPACE_PROFILE") ? 1000 : 100;
    g_autofree gint64 *repeat = g_new(gint64, samples);
    gint64 slowest = 0;
    guint32 seed = 0x5ca1e;
    int previous = 0;
    for (guint i = 0; i < G_N_ELEMENTS(first) + samples; i++) {
        seed = seed * 1664525u + 1013904223u;
        int target = i < G_N_ELEMENTS(first) ? first[i] : (previous + 1 + (int)(seed % 9)) % 10;
        struct page *p = restored_tab(d, main_group, target);
        gint64 start = g_get_monotonic_time();
        gtk_notebook_set_current_page(book, target);
        g_assert_true(current(d, main_group) == p);
        while (!p->table || p->directory_request)
            pump("active source rows");
        gint64 ready = g_get_monotonic_time();
        gint64 elapsed = first_paint(p->table) - start;
        if (i < G_N_ELEMENTS(first))
            g_print("Source %d first visit, rows %.1f ms, painted %.1f ms.\n", target,
                    (ready - start) / 1000., elapsed / 1000.);
        g_assert_nonnull(gtk_widget_get_first_child(p->table));
        if (i < G_N_ELEMENTS(first))
            slowest = MAX(slowest, elapsed);
        else
            repeat[i - G_N_ELEMENTS(first)] = elapsed;
        previous = target;
    }
    qsort(repeat, samples, sizeof(*repeat), compare_switch_times);
    g_print("Files tab to painted rows, 9 first visits max %.1f ms, "
            "%u repeats p50 %.1f ms, p95 %.1f ms, p99 %.1f ms.\n",
            slowest / 1000., samples, repeat[samples / 2 - 1] / 1000.,
            repeat[samples * 95 / 100 - 1] / 1000., repeat[samples * 99 / 100 - 1] / 1000.);
}

/* Keep the initial index build separate from the cost of changing the
 * representation of a prepared chart. Both measurements end after paint. */
static void measure_chart(struct desk *d, GtkNotebook *book)
{
    gint64 start = g_get_monotonic_time();
    gtk_notebook_set_current_page(book, 15);
    struct page *p = current(d, main_group);
    g_assert_cmpint(p->type, ==, usage);
    GtkWidget *canvas;
    while (!(canvas = g_object_get_data(G_OBJECT(p->content), "usage-canvas")))
        pump("prepared usage chart");
    gint64 prepared = first_paint(canvas) - start;
    GtkWidget *toggle = g_object_get_data(G_OBJECT(p->header), "chart-toggle");
    g_assert_true(GTK_IS_BUTTON(toggle));
    gint64 samples[100];
    for (guint i = 0; i < G_N_ELEMENTS(samples); ++i) {
        gboolean treemap = p->usage_treemap;
        start = g_get_monotonic_time();
        g_signal_emit_by_name(toggle, "clicked");
        samples[i] = first_paint(canvas) - start;
        g_assert_true(treemap != p->usage_treemap);
        g_assert_true(g_object_get_data(G_OBJECT(p->content), "usage-canvas") == canvas);
    }
    qsort(samples, G_N_ELEMENTS(samples), sizeof(*samples), compare_switch_times);
    g_print("Disk Usage prepared %.1f ms, 100 redraws p50 %.1f ms, p95 %.1f ms, p99 %.1f ms.\n",
            prepared / 1000., samples[49] / 1000., samples[94] / 1000., samples[98] / 1000.);
}

static void large_workspace(struct desk *d)
{
    g_assert_cmpuint(d->sources->len, ==, 10);
    g_assert_cmpuint(d->placements, ==, 1);
    g_assert_true(d->approved);
    g_assert_true(current(d, side_group)->tab_pinned);
    g_assert_cmpstr(d->dest, ==, "Selected");
    g_assert_cmpint(current(d, main_group)->type, ==, files);
    while (!current(d, main_group)->table) {
        pump("active folder");
    }
    gint64 active = g_get_monotonic_time();
    gint64 frame = first_paint(current(d, main_group)->table);
    await_widget(current(d, lower_group), "KNOWN LOCATIONS", FALSE);
    await_widget(current(d, side_group), "›   Selected", TRUE);
    gint64 visible = first_paint(d->window);
    check_restored_hints(d);
    if (g_getenv("CC_TEST_ACCESSIBILITY"))
        check_accessible_controls(d);
    GtkMenuButton *storage = g_object_get_data(G_OBJECT(d->window), "storage");
    g_assert_true(gtk_widget_get_visible(GTK_WIDGET(storage)));
    g_assert_cmpuint(d->project_bytes, >, 0);
    GtkWidget *index_size = gtk_menu_button_get_child(storage);
    g_assert_nonnull(index_size);
    g_assert_true(g_str_has_prefix(gtk_label_get_text(GTK_LABEL(index_size)), "Index "));
    gtk_menu_button_popup(storage);
    g_assert_nonnull(cc_menu_get_content(GTK_WIDGET(gtk_menu_button_get_popover(storage))));
    gtk_menu_button_popdown(storage);
    for (int i = 0; i < 10; ++i) {
        struct page *chart = restored_tab(d, main_group, i + 10);
        struct page *browser = restored_tab(d, main_group, i);
        g_assert_cmpint(chart->type, ==, usage);
        g_assert_cmpint(browser->type, ==, files);
        g_assert_cmpstr(chart->id, ==, browser->id);
        if (i) {
            g_assert_nonnull(g_object_get_data(G_OBJECT(browser->box), "deferred-view"));
            g_assert_null(browser->directory_request);
        }
        g_assert_cmpuint(chart->usage_depth, ==, (guint)(i % 5 + 1));
        g_assert_true(chart->usage_treemap == (i % 2));
        g_assert_nonnull(g_object_get_data(G_OBJECT(chart->box), "deferred-view"));
        g_assert_null(chart->directory_request);
    }
    struct page *first = restored_tab(d, main_group, 20);
    struct page *second = restored_tab(d, main_group, 21);
    g_assert_cmpuint(g_hash_table_size(first->omit), ==, 8);
    g_assert_cmpuint(g_hash_table_size(second->omit), ==, 7);
    GtkNotebook *book = GTK_NOTEBOOK(d->books[main_group]);
    if (g_getenv("CC_WORKSPACE_PROFILE")) {
        const char *path = g_getenv("CC_WORKSPACE_SCAN");
        struct page *running = NULL;
        if (path) {
            g_autofree char *scan_catalog = g_strconcat(path, ".cci", NULL);
            request(d, NULL, changed, "scan", d->project, scan_catalog, path, "Concurrent", "", NULL);
            running = current(d, main_group);
            g_assert_nonnull(cc_running_scan(running));
        }
        g_print("Profile %s, restart to visible groups %.1f ms.\n",
                path ? "scanning" : "idle", (visible - started) / 1000.);
        measure_file_tabs(d, book);
        measure_chart(d, book);
        if (running) {
            g_assert_cmpuint(d->busy, ==, 1);
            g_assert_true(gtk_widget_get_sensitive(running->stop));
            gint64 start = g_get_monotonic_time();
            g_signal_emit_by_name(running->stop, "clicked");
            g_assert_false(gtk_widget_get_sensitive(running->stop));
            gint64 acknowledged = g_get_monotonic_time();
            gint64 paint = first_paint(d->window);
            settle();
            g_print("Stop accepted %.1f ms, next paint %.1f ms, drained %.1f ms.\n",
                    (acknowledged - start) / 1000., (paint - start) / 1000.,
                    (g_get_monotonic_time() - start) / 1000.);
        }
        g_assert_cmpuint(d->sources->len, ==, 10);
        g_assert_true(d->approved);
        return;
    }
    if (g_getenv("CC_WORKSPACE_SWITCHES"))
        measure_file_tabs(d, book);
    gtk_notebook_set_current_page(book, 9);
    while (!current(d, main_group)->table) {
        pump("deferred folder");
    }
    if (g_getenv("CC_TEST_LARGE_MARKS"))
        check_large_marks(current(d, main_group));
    gtk_notebook_set_current_page(book, 15);
    struct page *focused = current(d, main_group);
    g_assert_null(g_object_get_data(G_OBJECT(focused->box), "deferred-view"));
    while (focused->directory_request) {
        pump("requested chart");
    }
    g_assert_nonnull(g_object_get_data(G_OBJECT(restored_tab(d, main_group, 14)->box),
                                      "deferred-view"));
    gtk_notebook_reorder_child(book, focused->box, 1);
    gtk_notebook_set_current_page(book, 0);
    split_view(d, split_right);
    g_assert_cmpuint(d->sources->len, ==, 10);
    g_assert_true(d->approved);
    g_assert_cmpuint(d->placements, ==, 1);
    g_print("25-tab offline restart, active folder %.1f ms, painted %.1f ms, "
            "visible groups painted %.1f ms. "
            "Hidden charts deferred. Reorder and split preserved approval.\n",
            (active - started) / 1000., (frame - started) / 1000., (visible - started) / 1000.);
}

#include "scan_attempts.h"
#include "actions_ui.h"
#include "remove_source.h"
#include "exclusion_review.h"
#include "statistics_ui.h"
#include "wide_comparison.h"
#include "manual_resume.h"
#include "scan_meter.h"
#include "issues_ui.h"
#include "archive_checks.h"
#include "archive_lifecycle.h"
#include "../engine/desktop/order_watch.h"

static void check_floating_group(struct desk *d)
{
    struct page *side = show(d, output, NULL, side_group);
    detach(d, side_group);
    g_assert_nonnull(d->floating[side_group]);
    g_assert_true(gtk_widget_get_root(side->box) == GTK_ROOT(d->floating[side_group]));
    first_paint(side->box);
    reverse_groups(d, TRUE);
    g_autoptr(GKeyFile) floating_layout = capture_layout(d, TRUE);
    g_assert_true(g_key_file_get_boolean(floating_layout, "group1", "floating", NULL));
    gtk_window_close(GTK_WINDOW(d->floating[side_group]));
    g_assert_null(d->floating[side_group]);
    g_assert_true(gtk_widget_get_root(side->box) == GTK_ROOT(d->window));
    close_views(d);
    apply_snapshot(d, floating_layout, FALSE);
    g_assert_nonnull(d->floating[side_group]);
    g_assert_true(gtk_widget_get_root(current(d, side_group)->box) ==
                  GTK_ROOT(d->floating[side_group]));
    first_paint(current(d, side_group)->box);
    GListModel *screens = gdk_display_get_monitors(gtk_widget_get_display(d->window));
    monitors_changed(screens, 1, 1, 0, d);
    g_assert_null(d->floating[side_group]);
    g_autoptr(GKeyFile) recovered = capture_layout(d, TRUE);
    g_assert_cmpuint(g_key_file_get_integer(recovered, "group1", "displays", NULL),
                     ==, monitor_count(d) + 1);
    close_views(d);
    apply_snapshot(d, recovered, FALSE);
    g_assert_null(d->floating[side_group]);
    g_assert_nonnull(current(d, side_group));
    restore_windows(NULL, d);
    g_assert_nonnull(d->floating[side_group]);
    first_paint(current(d, side_group)->box);
    reattach(d, side_group);
    g_assert_true(gtk_widget_get_root(current(d, side_group)->box) == GTK_ROOT(d->window));
    first_paint(current(d, side_group)->box);
    settle();
}

/* A preset retires both temporary tabs. Undo must leave their newly
 * opened replacements in place without reviving either old form. */
static void check_utility_undo(struct desk *d)
{
    g_autoptr(GKeyFile) key = capture_layout(d, FALSE);
    g_hash_table_replace(d->layouts, g_strdup("Utility tabs"), g_key_file_to_data(key, NULL, NULL));
    g_autoptr(GtkWidget) apply = g_object_ref_sink(gtk_button_new());
    g_object_set_data(G_OBJECT(apply), "name", "Utility tabs");
    GtkWidget *file = g_object_get_data(G_OBJECT(d->window), "file-button");
    g_signal_emit_by_name(file, "clicked");
    cc_open_appearance(d, "scale");
    settle();
    apply_preset(apply, d);
    settle();
    g_assert_nonnull(d->layout_undo);
    g_assert_nonnull(d->layout_undo->appearance);
    g_signal_emit_by_name(file, "clicked");
    struct page *replacement = current(d, d->active);
    cc_open_appearance(d, "scale");
    struct page *settings = current(d, d->active);
    settle();
    undo_layout(d);
    settle();
    g_assert_null(d->layout_undo);
    cc_open_appearance(d, "scale");
    g_assert_true(current(d, d->active) == settings);
    g_assert_true(cc_appearance_escape(d));
    g_assert_false(cc_appearance_escape(d));
    g_assert_true(cc_file_tab(d) == replacement);
    close_tab(NULL, replacement);
    g_hash_table_remove(d->layouts, "Utility tabs");
    settle();
}

#include "font_scroll.h"
#include "toolbar_ui.h"
#include "appearance_ui.h"
#include "auxiliary_rows.h"
#include "decision_pages.h"
#include "shortcuts_ui.h"
#include "folder_scroll.h"
#include "inspector_scroll.h"
#include "checksum_ui.h"
#include "preview_ui.h"
#include "usage_scroll.h"
#include "scan_browse.h"

static void check_appearance_open(struct desk *d)
{
    GtkWidget *menu = g_object_get_data(G_OBJECT(d->window), "appearance");
    g_assert_true(GTK_IS_BUTTON(menu));
    struct page *before = current(d, d->active);
    guint generation = d->generation;
    g_autoptr(GKeyFile) original = capture_layout(d, TRUE);
    gboolean pointer = g_getenv("CC_TEST_APPEARANCE_POINTER") != NULL;
    if (pointer)
        first_paint(d->window);
    gint64 start = g_get_monotonic_time();
    if (pointer) {
        graphene_rect_t bounds;
        g_assert_true(gtk_widget_compute_bounds(GTK_WIDGET(menu), d->window, &bounds));
        g_print("Appearance target %d %d\n", (int)(bounds.origin.x + bounds.size.width / 2),
                (int)(bounds.origin.y + bounds.size.height / 2));
        fflush(stdout);
    } else {
        g_signal_emit_by_name(menu, "clicked");
    }
    struct page *settings;
    while (!(settings = current(d, d->active)) || settings->type != appearance_view ||
           !gtk_widget_get_mapped(settings->box))
        pump("appearance");
    GtkWidget *popup = settings->box;
    g_assert_true(gtk_widget_is_ancestor(popup, d->workspace));
    g_signal_emit_by_name(menu, "clicked");
    g_assert_true(settings == current(d, d->active));
    g_assert_cmpuint(d->generation, ==, generation);
    g_assert_nonnull(gtk_widget_get_root(before->box));
    GObject *list = g_object_get_data(G_OBJECT(popup), "typefaces");
    g_assert_null(g_object_get_data(list, "index"));
    g_assert_null(g_object_get_data(list, "lookup"));
    g_assert_null(gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 6));
    gint64 opened = g_get_monotonic_time() - start;
    double accepted_scale = d->scale;
    GtkSpinButton *scale_control = g_object_get_data(G_OBJECT(popup), "scale");
    gtk_spin_button_set_value(scale_control, accepted_scale == 125 ? 100 : 125);
    g_assert_cmpfloat(d->scale, !=, accepted_scale);
    g_autoptr(GKeyFile) session = capture_layout(d, TRUE);
    g_assert_cmpfloat(g_key_file_get_double(session, "ui", "scale", NULL), ==, accepted_scale);
    gtk_spin_button_set_value(scale_control, accepted_scale);
    GtkEditable *filter = g_object_get_data(G_OBJECT(popup), "font");
    gtk_editable_set_text(filter, "Mono");
    while (g_object_get_data(list, "lookup"))
        pump("installed typefaces");
    GPtrArray *index = g_object_get_data(list, "index");
    g_assert_nonnull(index);
    g_print("Appearance opened in %.2f ms before discovery of %u installed styles\n",
            opened / 1000., index->len);

    /* Exercise scrolling even on a minimal runner. Borrow built-in entries
     * from this list, which owns them for the lifetime of the fixture. */
    GPtrArray *defaults = g_object_get_data(list, "defaults");
    GPtrArray *fixture = g_ptr_array_new();
    for (guint i = 0; i < 24; ++i)
        g_ptr_array_add(fixture, defaults->pdata[i % defaults->len]);
    g_object_set_data_full(list, "index", fixture, (GDestroyNotify)g_ptr_array_unref);
    gtk_editable_set_text(filter, "");
    check_font_scroll(GTK_LIST_BOX(list), defaults->len + fixture->len);
    GtkSpinButton *grip = g_object_get_data(G_OBJECT(popup), "grip");
    guint accepted_grip = d->grip;
    gtk_spin_button_set_value(grip, accepted_grip == 16 ? 12 : 16);
    g_assert_cmpuint(d->grip, !=, accepted_grip);
    g_autoptr(GKeyFile) preview_state = capture_layout(d, TRUE);
    g_assert_cmpint(g_key_file_get_integer(preview_state, "ui", "grip", NULL), ==, accepted_grip);
    g_assert_cmpint(g_key_file_get_integer(preview_state, "group0", "tabs", NULL), ==,
                    g_key_file_get_integer(original, "group0", "tabs", NULL));
    g_assert_true(cc_appearance_escape(d));
    g_assert_cmpuint(d->grip, ==, accepted_grip);
    cc_open_appearance(d, "font");
    settings = current(d, d->active);
    list = g_object_get_data(G_OBJECT(settings->box), "typefaces");
    g_autoptr(GCancellable) lookup = g_object_ref(g_object_get_data(list, "lookup"));
    close_tab(NULL, settings);
    g_assert_true(g_cancellable_is_cancelled(lookup));

    cc_open_appearance(d, "scale");
    settings = current(d, d->active);
    GObject *form = G_OBJECT(settings->box);
    gtk_spin_button_set_value(g_object_get_data(form, "grip"), 18);
    gtk_spin_button_set_value(g_object_get_data(form, "scan-progress-ms"), 400);
    gtk_check_button_set_active(g_object_get_data(form, "stripes"), TRUE);
    gtk_check_button_set_active(g_object_get_data(form, "high-edges"), TRUE);
    gtk_drop_down_set_selected(g_object_get_data(form, "accent"), 2);
    g_signal_emit_by_name(g_object_get_data(form, "apply"), "clicked");
    g_assert_cmpuint(d->grip, ==, 18);
    g_assert_cmpuint(d->scan_progress_ms, ==, 400);
    g_assert_true(d->stripes && d->high_edges);
    g_assert_cmpuint(d->accent, ==, 2);
    g_autoptr(GKeyFile) saved = capture_layout(d, TRUE);
    restore_appearance(d, original);
    restore_appearance(d, saved);
    g_assert_cmpuint(d->grip, ==, 18);
    g_assert_cmpuint(d->scan_progress_ms, ==, 400);
    g_assert_true(d->stripes && d->high_edges);
    g_assert_cmpuint(d->accent, ==, 2);
    restore_appearance(d, original);
}

static gboolean exercise(gpointer data)
{
    (void)data;
    GApplication *app = g_application_get_default();
    GList *windows = gtk_application_get_windows(GTK_APPLICATION(app));
    if (!windows)
        return G_SOURCE_CONTINUE;
    GtkWidget *w = find_widget(windows->data, NULL, FALSE);
    if (!w)
        return G_SOURCE_CONTINUE;
    struct page *first = g_object_get_data(G_OBJECT(w), "page");
    struct desk *d = desktop = first->desk;
    settle();
    if (g_getenv("CC_TEST_LABELS")) {
        test_decision_pages(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_APPEARANCE")) {
        check_appearance_open(d);
        check_toolbar(d);
        check_custom_appearance(d);
        check_shortcuts(d);
        check_utility_undo(d);
        test_auxiliary_rows(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_DOCKS")) {
        check_floating_group(d);
        g_print("Detached, restored and redocked the output group after rendering each window.\n");
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_ARCHIVE_LIFECYCLE")) {
        check_archive_lifecycle(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_EXCLUSION_REVIEW")) {
        check_exclusion_review(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_REMOVE_SOURCE")) {
        check_remove_source(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_RETRY_STREAM")) {
        check_retry_stream(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_MANUAL_SCOPE")) {
        check_manual_scope(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_ORIGINS")) {
        check_origin_pages(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_REVIEW_PATHS")) {
        check_review_paths(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_PLACEMENTS")) {
        check_placement_scroll(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_CONTRIBUTORS")) {
        check_contributor_pages(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_FOLDER_ROWS")) {
        check_large_folder(d, (guint)g_ascii_strtoull(g_getenv("CC_TEST_FOLDER_ROWS"), NULL, 10),
                           (guint)g_ascii_strtoull(g_getenv("CC_TEST_FOLDER_SCALE"), NULL, 10));
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_INSPECTOR")) {
        check_file_checksums(d);
        check_inspector_scroll(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_BROWSE_FOLDERS")) {
#ifdef __linux__
        check_scan_browsing(d);
#else
        check_folder_scroll(d);
        check_usage_scroll(d);
#endif
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_ISSUES")) {
        check_plan_issues(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_WIDE")) {
        check_wide_comparison(d);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    if (g_getenv("CC_TEST_MANY_TABS")) {
        large_workspace(d);
        g_autoptr(GTask) last = g_task_new(NULL, NULL, check_drained, d);
        cc_background(last, finish_after_close);
        gtk_window_destroy(GTK_WINDOW(d->window));
        return G_SOURCE_REMOVE;
    }
    g_assert_cmpuint(d->sources->len, ==, 1);
    check_utility_undo(d);
    check_scan_attempts(d);
    check_project_notes(d);
    g_assert_false(d->approved);
    g_assert_cmpuint(d->placements, ==, 101);
    g_autofree char *a = g_canonicalize_filename("one", NULL);
    g_autofree char *b = g_canonicalize_filename("two", NULL);
    g_autofree char *index_path = g_canonicalize_filename("second.cci", NULL);
    g_autofree char *target = g_canonicalize_filename("target", NULL);
    struct page *advisory = show(d, analysis, NULL, main_group);
    g_assert_cmpint(g_mkdir_with_parents("two/refresh-test", 0700), ==, 0);
    g_assert_true(g_file_set_contents("two/refresh-test/anchor", "known anchor", -1, NULL));
    add_drive(d, b, index_path);
    struct page *live_scan = current(d, main_group);
    g_assert_cmpint(live_scan->type, ==, scan);
    g_assert_nonnull(find_widget(live_scan->job_label, "Scanned / total", FALSE));
    check_scan_meter();
    g_assert_true(gtk_widget_get_sensitive(live_scan->stop));
    g_assert_false(gtk_widget_get_sensitive(advisory->stop));
    /* Deliver an out-of-scope callback anyway. The running job must survive. */
    g_signal_emit_by_name(advisory->stop, "clicked");
    settle();
    g_assert_cmpuint(d->sources->len, ==, 2);
    g_assert_true(g_uuid_string_is_valid(live_scan->id));
    g_assert_false(gtk_widget_get_sensitive(live_scan->stop));
    g_autofree char *secondary_id = g_strdup(live_scan->id);
    check_action_palette(live_scan);
    check_folder_updates(d, secondary_id);
    check_advance(d, secondary_id);
    check_search(d);
    GtkSpinButton *slots = g_object_get_data(G_OBJECT(advisory->box), "order-slots");
    gtk_spin_button_set_value(slots, 2);
    click(advisory, "Suggest source order");
    gtk_spin_button_set_value(slots, 1);
    await_widget(advisory, "Scope changed. Request the source order again.", FALSE);
    g_assert_null(find_widget(advisory->content, "101 OUTPUTS", FALSE));
    gtk_spin_button_set_value(slots, 2);
    click(advisory, "Suggest source order");
    await_widget(advisory, "2 slots", FALSE);
    await_widget(advisory, "101 OUTPUTS", FALSE);
    await_widget(advisory, "Round 1    /    Slot 1", FALSE);
    g_assert_null(g_object_get_data(G_OBJECT(advisory->box), "source-order"));
    gtk_spin_button_set_value(slots, 1);
    await_widget(advisory, "Source slots changed. Request the source order again.", FALSE);
    g_assert_null(find_widget(advisory->content, "101 OUTPUTS", FALSE));
    struct page *graph = show(d, compare, NULL, main_group);
    check_reports(graph);
    check_intersection(graph, "Only these two");
    show(d, compare, NULL, main_group);
    check_intersection(graph, "Exactly 2");
    close_tab(NULL, current(d, main_group));
    close_tab(NULL, graph);
    check_usage(d);
    check_usage_group_scroll(d);
    check_nested_usage(d);
    check_statistics(d);
    check_manual_resume(d);
    check_decisions(d);

    struct page *plan = show(d, output, NULL, side_group);
    check_originals(plan);
    check_replacement(plan, secondary_id);
    check_virtual_edits(plan);
    click(plan, "›   Sorted");
    g_assert_cmpstr(plan->path, ==, "Sorted");
    click(plan, "Pin here");
    g_assert_cmpstr(d->dest, ==, "Sorted");
    scroll_to_widget(plan, "result-100", TRUE);
    click(plan, "result-100");
    struct page *inspector = current(d, lower_group);
    g_assert_cmpint(inspector->type, ==, preview);
    g_assert_cmpstr(inspector->selection, ==, "private-100");
    await_widget(inspector, "KNOWN LOCATIONS", FALSE);
    close_tab(NULL, inspector);
    click(plan, "Up");
    g_assert_cmpstr(plan->path, ==, "");
    click(plan, "Validate plan");
    await_widget(plan, "Validated", FALSE);
    g_autoptr(GtkWidget) prior = g_object_ref(await_widget(plan, "Approve this plan", TRUE));
    click(plan, "Validate plan");
    await_widget(plan, "Validated", FALSE);
    g_assert_null(gtk_widget_get_root(prior));
    g_signal_emit_by_name(prior, "clicked");
    settle();
    g_assert_false(d->approved);
    click(plan, "Approve this plan");
    settle();
    g_assert_true(d->approved);
    struct page *queue = show(d, jobs, NULL, main_group);
    gtk_editable_set_text(GTK_EDITABLE(queue->entry), target);
    check_folder_picker(queue, target);
    click(queue, "Verify project database");
    await_widget(queue, "Project database verified", FALSE);
    check_location_proposal(queue, a, target);
    click(queue, "Check target");
    replace(&d->target, "/another-tab");
    g_autofree char *question = g_strdup_printf("Write the approved plan to %s?", target);
    await_widget(queue, question, FALSE);
    click(queue, "Start or resume copy");
    g_assert_cmpstr(d->target, ==, target);
    g_assert_true(gtk_widget_get_sensitive(queue->stop));
    g_assert_true(queue->stop == find_widget(queue->header, "Pause copy", TRUE));
    GtkWidget *cancel_copy = find_widget(queue->header, "Cancel copy", TRUE);
    g_assert_nonnull(cancel_copy);
    g_assert_true(gtk_widget_get_visible(cancel_copy));
    g_assert_false(gtk_widget_get_sensitive(advisory->stop));
    g_signal_emit_by_name(advisory->stop, "clicked");
    settle();
    click(queue, "Verify migration");
    settle();
    await_widget(queue, "Migration incomplete or unconfirmed", FALSE);
    await_widget(queue, "101 pending reads", FALSE);
    click(queue, "Offline progress");
    await_widget(queue, "0 of 101 placements recorded", FALSE);
    await_widget(queue, "Waiting for a verified source. Check the queue", FALSE);
    await_widget(queue, "Recorded finished", FALSE);
    await_widget(queue, "Waiting for a source or child files", FALSE);
    await_widget(queue, "Pending verification", FALSE);
    await_widget(queue, "Uncertain or failed", FALSE);
    click(queue, "Order remaining reads");
    await_widget(queue, "101 OUTPUTS", FALSE);
    click(queue, "Primary");
    await_widget(queue, "101 OUTPUTS    /    Primary", FALSE);
    scroll_to_widget(queue, "Sorted/result-100", FALSE);
    click(queue, "Offline progress");
    await_widget(queue, "Sorted/result-000", FALSE);
    await_widget(queue, "Source offline. Reconnect and retry", FALSE);
    GtkWidget *donor = await_widget(queue, "Supplier    Primary", FALSE);
    g_assert_true(g_str_has_suffix(gtk_label_get_text(GTK_LABEL(donor)), "private-000"));
    GtkWidget *last_output = scroll_to_widget(queue, "Sorted/result-100", FALSE);
    GtkWidget *supplier = gtk_widget_get_next_sibling(
        gtk_widget_get_next_sibling(gtk_widget_get_parent(last_output)));
    donor = find_widget(supplier, "Supplier    Primary", FALSE);
    g_assert_nonnull(donor);
    g_assert_true(g_str_has_suffix(gtk_label_get_text(GTK_LABEL(donor)), "private-100"));
    click(queue, "Inspect queue");
    await_widget(queue, "POTENTIAL SUPPLIERS", FALSE);
    scroll_to_widget(queue, "Sorted/result-100", FALSE);
    await_widget(queue, "Sorted/result-000", FALSE);
    check_waiting_controls(queue);
    char **source = g_ptr_array_index(d->sources, 0);
    g_autofree char *bound_source = g_strdup(source[uuid]);
    request(d, NULL, changed, "bind", d->project, bound_source, a, NULL);
    settle();
    click(queue, "Check target");
    click(queue, "Start or resume copy");
    settle();
    check_recorded_issue(queue, target);
    check_issue_pages(queue, target);
    click(queue, "Verify migration");
    settle();
    await_widget(queue, "All approved placements verified", FALSE);
    await_widget(queue, "0 pending reads", FALSE);
    await_widget(queue, "Finished reading this source", FALSE);
    cc_order_mount_changed(queue, a);
    await_widget(queue, "Updating remaining source reads", FALSE);
    await_widget(queue, "0 pending reads", FALSE);
    click(queue, "Stop following");
    g_assert_null(find_widget(queue->content, "0 pending reads", FALSE));
    g_assert_nonnull(find_widget(queue->content, "All approved placements verified", FALSE));
    render(queue);
    await_widget(queue, "101 finished    /    0 waiting    /    0 pending verification", FALSE);
    await_widget(queue, "Copy completed. Verify migration", FALSE);
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "follow-order"));
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "checked-target"));
    click(queue, "Dismiss");
    g_assert_null(find_widget(queue->content, "Last local checkpoint", FALSE));
    click(queue, "Offline progress");
    await_widget(queue, "101 copied    /    0 reused", FALSE);
    click(queue, "Order remaining reads");
    await_widget(queue, "0 OUTPUTS", FALSE);
    cc_order_mount_changed(queue, target);
    await_widget(queue, "Destination mount changed", FALSE);
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "follow-order"));
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "checked-target"));
    cc_order_event(d, "execute", target, TRUE, 0);
    cc_order_event(d, "execute", target, FALSE, -1);
    await_widget(queue, "Last local checkpoint", FALSE);
    g_assert_null(g_object_get_data(G_OBJECT(queue->box), "follow-order"));
    GtkCheckButton *follow = g_object_get_data(G_OBJECT(queue->activity_text), "follow");
    gtk_check_button_set_active(follow, FALSE);
    message(d, "New event while reading older entries");
    render(queue);
    g_assert_true(queue->activity_paused);
    g_assert_null(strstr(gtk_label_get_text(GTK_LABEL(queue->activity_text)), "New event while"));
    /* A failed append must surface even when the displayed log is paused. */
    GtkWidget *warning = find_widget(queue->content, "Activity log unavailable", FALSE);
    g_assert_nonnull(warning);
    g_assert_false(gtk_widget_get_visible(warning));
    char *saved_log = d->log_path;
    d->log_path = ".";
    diagnostic(d, "WARN", "Session-only event");
    d->log_path = saved_log;
    g_assert_true(d->log_failed);
    g_assert_true(gtk_widget_get_visible(warning));
    g_assert_null(strstr(gtk_label_get_text(GTK_LABEL(queue->activity_text)), "Session-only"));
    cc_activity_focus(queue, GDK_KEY_End);
    g_assert_false(queue->activity_paused);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(queue->activity_text)), "Session-only"));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(queue->activity_text)), "New event while"));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(queue->log_filter), 1);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(queue->activity_text)),
                            "Migration incomplete or unconfirmed"));
    load_diagnostics(d);
    g_assert_false(d->log_failed);
    g_assert_nonnull(strstr(d->log->str, "New event while"));
    g_assert_null(strstr(d->log->str, "Session-only"));
    g_assert_nonnull(strstr(d->log->str, "All approved placements verified"));
    check_unsecured_archive(d, target);
    struct page *loss = show(d, analysis, NULL, main_group);
    GtkWidget *measure = await_widget(loss, "Read archived files and simulate loss", TRUE);
    GtkEditable *bound = g_object_get_data(G_OBJECT(measure), "archive-root");
    gtk_editable_set_text(bound, target);
    GtkWidget *checks = g_object_get_data(G_OBJECT(measure), "checks");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(gtk_widget_get_first_child(checks)), TRUE);
    g_signal_emit_by_name(measure, "clicked");
    settle();
    await_widget(loss, "AFFECTED GROUPS", FALSE);
    await_widget(loss, "No source left    /    In plan    /    Archive verified at check", FALSE);
    g_autofree char *unmounted = g_strconcat(target, ".offline", NULL);
    g_assert_cmpint(rename(target, unmounted), ==, 0);
    scroll_to_widget(loss, "All affected groups loaded.", FALSE);
    GtkWidget *save_loss = await_widget(loss, "Export simulation (TSV)", TRUE);
    g_autofree char *loss_file = g_canonicalize_filename("source-loss.tsv", NULL);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(save_loss), "file"), loss_file);
    g_signal_emit_by_name(save_loss, "clicked");
    await_widget(loss, "Full simulation exported.", FALSE);
    g_autofree char *saved_loss = NULL;
    g_assert_true(g_file_get_contents(loss_file, &saved_loss, NULL, NULL));
    g_assert_nonnull(strstr(saved_loss, "removed\t"));
    g_assert_nonnull(strstr(saved_loss, "lost-after-verified\t"));
    g_auto(GStrv) exported_groups = g_strsplit(saved_loss, "affected\t", -1);
    g_assert_cmpuint(g_strv_length(exported_groups), >, 101);
    await_widget(loss, "AFFECTED GROUPS", FALSE);
    g_assert_cmpint(rename(unmounted, target), ==, 0);
    GtkDropDown *population = g_object_get_data(G_OBJECT(loss->box), "population-picker");
    gtk_drop_down_set_selected(population, 3);
    click(loss, "Simulate loss of selected sources");
    settle();
    await_widget(loss, "Population    /    Source · Secondary", FALSE);
    await_widget(loss, "Fewer sources    /", FALSE);
    await_widget(loss, "Archive coverage unknown", FALSE);
    g_autofree char *reviewed_population =
        g_strdup(g_object_get_data(G_OBJECT(loss->box), "loss-population"));
    g_assert_true(g_str_has_prefix(reviewed_population, "Source · Secondary"));
    gtk_drop_down_set_selected(population, 0);
    d->busy = TRUE;
    g_signal_emit_by_name(find_widget(loss->content, "Simulate loss of selected sources", TRUE),
                          "clicked");
    d->busy = FALSE;
    g_assert_cmpstr(g_object_get_data(G_OBJECT(loss->box), "loss-population"), ==,
                    reviewed_population);
    struct page *physical = show(d, archive, NULL, main_group);
    cc_archive_history(physical);
    GtkWidget *original_list = g_object_get_data(G_OBJECT(physical->box), "archive-list");
    GtkWidget *primary;
    while (!(primary = find_widget(original_list, "Primary", TRUE))) {
        pump("archived source names");
    }
    g_signal_emit_by_name(primary, "clicked");
    await_widget(physical, "private-000 → Sorted/result-000", FALSE);
    click(physical, "Preview copy");
    await_widget(physical, "Verified archived copy    /    Sorted/result-000", FALSE);
    check_archive_decoder_undo(physical);
    check_checksum_value(physical, "Archive SHA-512", "file-0");
    click(physical, "Select in Manage files");
    GtkExpander *manage_files = g_object_get_data(G_OBJECT(physical->box), "manage");
    g_assert_true(gtk_expander_get_expanded(manage_files));
    g_assert_cmpstr(gtk_editable_get_text(g_object_get_data(G_OBJECT(physical->box), "recorded")),
                    ==, "Sorted/result-000");
    g_assert_false(d->busy);
    gtk_expander_set_expanded(manage_files, FALSE);
    click(physical, "Select for restore");
    GtkEditable *subtree = g_object_get_data(G_OBJECT(physical->box), "subtree");
    g_assert_cmpstr(gtk_editable_get_text(subtree), ==, "private-000");
    g_assert_cmpstr(gtk_editable_get_text(g_object_get_data(G_OBJECT(physical->box), "source")),
                    ==, bound_source);
    g_auto(GStrv) roots = cc_source_paths(d);
    g_assert_false(cc_separate_destination(roots, a, TRUE));
    g_autofree char *project_parent = g_path_get_dirname(a);
    g_assert_false(cc_separate_destination(roots, project_parent, TRUE));
    g_assert_true(cc_separate_destination(roots, target, TRUE));
    check_restore(physical, target);
    gtk_expander_set_expanded(g_object_get_data(G_OBJECT(physical->box), "archive-index"), FALSE);
    click(physical, "Inspect physical archive");
    settle();
    await_widget(physical, "Verified 101", FALSE);
    g_assert_false(cc_archive_key(physical, GDK_KEY_Delete, GDK_CONTROL_MASK));
    gtk_expander_set_expanded(g_object_get_data(G_OBJECT(physical->box), "manage"), TRUE);
    GtkEditable *recorded = g_object_get_data(G_OBJECT(physical->box), "recorded");
    gtk_editable_set_text(recorded, "Sorted/result-000");
    gtk_widget_grab_focus(physical->entry);
    g_assert_false(cc_archive_key(physical, GDK_KEY_Delete, GDK_CONTROL_MASK));
    gtk_widget_grab_focus(g_object_get_data(G_OBJECT(physical->box), "remove-action"));
    g_assert_true(cc_archive_key(physical, GDK_KEY_Delete, GDK_CONTROL_MASK));
    settle();
    GtkWidget *guard = g_object_get_data(G_OBJECT(physical->box), "maintenance-review");
    check_removal_choices(guard);
    g_assert_false(d->busy);
    GtkEditable *new_name = g_object_get_data(G_OBJECT(physical->box), "actual");
    gtk_editable_set_text(new_name, "new-file");
    g_assert_true(cc_archive_key(physical, GDK_KEY_F6, 0));
    settle();
    g_assert_nonnull(find_widget(guard, "Move physical item", TRUE));
    g_assert_nonnull(find_widget(guard, "AFFECTED ORIGINALS", FALSE));
    gtk_editable_set_text(new_name, "new-folder");
    g_assert_null(find_widget(guard, "Move physical item", TRUE));
    g_assert_true(cc_archive_key(physical, GDK_KEY_F7, 0));
    settle();
    g_assert_nonnull(find_widget(guard, "Create physical folder", TRUE));
    gtk_expander_set_expanded(g_object_get_data(G_OBJECT(physical->box), "manage"), FALSE);
    g_assert_null(g_object_get_data(G_OBJECT(physical->box), "maintenance"));
    g_assert_null(find_widget(guard, "Create physical folder", TRUE));
    for (int i = 0; i < 101; ++i) {
        g_autofree char *file = g_strdup_printf("%s/unknown-%03d", target, i);
        g_assert_true(g_file_set_contents(file, "external", 8, NULL));
    }
    click(physical, "Inspect physical archive");
    settle();
    await_widget(physical, "Untracked 101", FALSE);
    for (int i = 0; i < 101; ++i) {
        g_autofree char *file = g_strdup_printf("%s/unknown-%03d", target, i);
        g_assert_cmpint(remove(file), ==, 0);
    }
    scroll_to_widget(physical, "unknown-100", FALSE);
    await_widget(physical, "unknown-000", FALSE);
    click(physical, "Schedule verification");
    struct page *schedule = current(d, main_group);
    g_assert_cmpint(schedule->type, ==, integrity);
    click(schedule, "Create schedule");
    settle();
    await_widget(schedule, "101 items", FALSE);
    click(schedule, "Run due");
    settle();
    GtkWidget *summary = await_widget(schedule, "101 items", FALSE);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(summary)), "101 verified"));
    click(schedule, "Offline status");
    summary = await_widget(schedule, "101 items", FALSE);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(summary)), "101 verified"));
    check_integrity(schedule, target);
    close_tab(NULL, schedule);
    check_folder_coverage(d, target);
    physical = show(d, archive, NULL, main_group);
    click(physical, "Compare archive");
    g_assert_true(gtk_widget_get_sensitive(physical->stop));
    g_assert_false(gtk_widget_get_sensitive(queue->stop));
    await_widget(physical, "OFFLINE COMPARISON", FALSE);
    GtkWidget *differences = await_widget(physical, "DIFFERENCES    /    ", FALSE);
    GtkWidget *frame = gtk_widget_get_next_sibling(differences);
    g_assert_true(GTK_IS_SCROLLED_WINDOW(frame));
    GtkAdjustment *diff_scroll = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    gtk_adjustment_set_value(diff_scroll, gtk_adjustment_get_upper(diff_scroll));
    check_live_comparison(physical, target);
    g_autofree char *ledger = g_build_filename(target, ".ccurate", "archive.ccr", NULL);
    gtk_editable_set_text(GTK_EDITABLE(physical->entry), ledger);
    click(physical, "Compare archive");
    await_widget(physical, "New content", FALSE);
    check_floating_group(d);
    check_pinned_previews(d);
    check_preview_diagnostics(d);
    check_appearance_open(d);
    check_toolbar(d);
    check_custom_appearance(d);
    check_shortcuts(d);
    check_preferences(d);
    check_unallocated_dock();
    check_explorer(d);
    check_edge_drop(d);
    check_preset_work(d);
    check_scan_exclusion(d);
    check_home_shortcuts(d, target);
    gtk_window_destroy(GTK_WINDOW(d->window));
    return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
    g_assert_cmpint(argc, ==, 2);
    if (!strcmp(argv[1], "--scan-meter")) {
        gtk_init();
        check_scan_meter();
        return 0;
    }
    started = g_get_monotonic_time();
    const char *limit = g_getenv("CC_DESKTOP_TIMEOUT");
    gint64 seconds = 255;
    if (limit)
        g_assert_true(g_ascii_string_to_signed(limit, 10, 1, 3600, &seconds, NULL));
    deadline = started + seconds * G_TIME_SPAN_SECOND;
    g_timeout_add(20, exercise, NULL);
    int status = desktop_entry(argc, argv);
    if (g_getenv("CC_TEST_MANY_TABS"))
        g_assert_true(drained);
    return status;
}
