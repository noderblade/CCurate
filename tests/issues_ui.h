/* Exercise the full stream behind a bounded migration preview. */
static GtkWidget *issue_entry(GtkWidget *box, const char *placeholder)
{
    if (GTK_IS_ENTRY(box) && !g_strcmp0(gtk_entry_get_placeholder_text(GTK_ENTRY(box)), placeholder))
        return box;
    for (GtkWidget *child = gtk_widget_get_first_child(box); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *found = issue_entry(child, placeholder);
        if (found)
            return found;
    }
    return NULL;
}

static void check_recorded_issue(struct page *queue, const char *target)
{
    g_autofree char *file = g_build_filename(target, "Sorted", "result-100", NULL);
    g_autofree char *aside = g_strconcat(target, ".held", NULL);
    g_assert_cmpint(rename(file, aside), ==, 0);
    click(queue, "Check target");
    GtkWidget *notice = await_widget(queue, "Recorded archive output.", FALSE);
    GtkWidget *line = gtk_widget_get_prev_sibling(notice);
    GtkWidget *find = find_widget(line, "Find in plan", TRUE);
    GtkWidget *open = find_widget(line, "Preview original", TRUE);
    g_assert_cmpstr(g_object_get_data(G_OBJECT(find), "output"), ==, "Sorted/result-100");
    g_assert_cmpstr(g_object_get_data(G_OBJECT(open), "source-path"), ==, "private-100");
    g_assert_null(gtk_widget_get_next_sibling(notice));
    g_assert_null(find_widget(queue->content, "Start or resume copy", TRUE));
    g_assert_cmpint(rename(aside, file), ==, 0);
}

static void check_issue_pages(struct page *queue, const char *target)
{
    for (unsigned i = 0; i < 103; ++i) {
        g_autofree char *path = g_strdup_printf("%s/Unexpected-%%%03u", target, i);
        g_assert_true(g_file_set_contents(path, "", 0, NULL));
    }
    click(queue, "Verify migration");
    settle();
    GtkWidget *panel = gtk_widget_get_parent(await_widget(queue, "Issues from this check", FALSE));
    await_widget(queue, "Page 1    /    50 issues", FALSE);
    for (int i = 2; i <= 3; ++i) {
        GtkWidget *next = find_widget(panel, "Next", TRUE);
        g_assert_nonnull(next);
        g_signal_emit_by_name(next, "clicked");
        await_widget(queue, i == 2 ? "Page 2    /    50 issues" : "Page 3    /    3 issues", FALSE);
    }
    GtkWidget *filter = issue_entry(panel, "Filter paths or reasons");
    g_assert_nonnull(filter);
    gtk_editable_set_text(GTK_EDITABLE(filter), "unexpected-%102");
    g_signal_emit_by_name(filter, "activate");
    await_widget(queue, "Page 1    /    1 issue", FALSE);
    await_widget(queue, "Unexpected-%102", FALSE);
    g_autofree char *dest = g_strconcat(target, "-issues.tsv", NULL);
    GtkWidget *entry = issue_entry(panel, "New issue list path");
    g_assert_nonnull(entry);
    gtk_editable_set_text(GTK_EDITABLE(entry), dest);
    click(queue, "Export all issues");
    await_widget(queue, "All issues exported.", FALSE);
    g_autofree char *report = NULL;
    g_assert_true(g_file_get_contents(dest, &report, NULL, NULL));
    g_auto(GStrv) lines = g_strsplit(report, "\n", -1);
    g_assert_cmpuint(g_strv_length(lines), ==, 104);
    g_assert_nonnull(strstr(report, "Unexpected-%25102"));
    click(queue, "Export all issues");
    await_widget(queue, "Choose a new file", FALSE);
    g_assert_cmpint(g_remove(dest), ==, 0);
    for (unsigned i = 0; i < 103; ++i) {
        g_autofree char *path = g_strdup_printf("%s/Unexpected-%%%03u", target, i);
        g_assert_cmpint(g_remove(path), ==, 0);
    }
}

/* Run the same real, filtered page after a target check and after refreshing
 * all 130 originals. No widgets from the old 100-row preview are needed. */
static void check_plan_issues(struct desk *d)
{
    gboolean validation = !strcmp(g_getenv("CC_TEST_ISSUES"), "validation");
    const char *name = g_getenv("CC_TEST_ORIGINAL");
    g_autofree char *target = g_canonicalize_filename("target", NULL);
    g_autofree char *path = g_strconcat("plan-", name, NULL);
    g_autofree char *proposal = g_strconcat("found-", name, NULL);
    g_autofree char *display = cc_display_path(path);
    struct page *p = validation ? show(d, output, NULL, side_group) : show(d, jobs, NULL, main_group);
    if (!validation)
        gtk_editable_set_text(GTK_EDITABLE(p->entry), target);
    click(p, validation ? "Validate plan" : "Check target");
    GtkWidget *panel = gtk_widget_get_parent(await_widget(p, "Issues from this check", FALSE));
    await_widget(p, "Page 1    /    50 issues", FALSE);
    GtkWidget *filter = issue_entry(panel, "Filter paths or reasons");
    gtk_editable_set_text(GTK_EDITABLE(filter), display);
    g_signal_emit_by_name(filter, "activate");
    await_widget(p, "Page 1    /    1 issue", FALSE);
    g_autofree char *dest = g_strconcat(target, "-issues.tsv", NULL);
    gtk_editable_set_text(GTK_EDITABLE(issue_entry(panel, "New issue list path")), dest);
    click(p, "Export all issues");
    await_widget(p, "All issues exported.", FALSE);
    g_autofree char *report = NULL;
    g_assert_true(g_file_get_contents(dest, &report, NULL, NULL));
    g_auto(GStrv) lines = g_strsplit(report, "\n", -1);
    g_assert_cmpuint(g_strv_length(lines), ==, 131);
    for (guint i = 0; i < 130; ++i) {
        g_auto(GStrv) item = fields(lines[i], 4);
        g_assert_cmpuint(g_strv_length(item), ==, 4);
    }
    g_assert_cmpint(g_remove(dest), ==, 0);
    click(p, "Preview original");
    struct page *inspector = current(d, lower_group);
    g_assert_cmpint(inspector->type, ==, preview);
    g_assert_cmpstr(inspector->selection, ==, name);
    await_widget(inspector, "KNOWN LOCATIONS", FALSE);
    close_tab(NULL, inspector);
    if (!validation) {
        GtkWidget *notice = await_widget(p, "Change the planned location", FALSE);
        GtkWidget *line = gtk_widget_get_next_sibling(notice);
        GtkMenuButton *menu = g_object_get_data(G_OBJECT(line), "output-edit");
        gtk_menu_button_popup(menu);
        GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(menu));
        GtkWidget *move = find_widget(popover, "Move or rename", TRUE);
        GtkEditable *entry = g_object_get_data(G_OBJECT(move), "entry");
        g_assert_cmpstr(g_object_get_data(G_OBJECT(entry), "raw-proposal"), ==, proposal);
        g_assert_false(gtk_editable_get_editable(entry));
        g_signal_emit_by_name(move, "clicked");
        while (!find_widget(popover, "Confirm move", TRUE))
            pump("move impact");
        /* A stale button cannot start a second review against a new plan. */
        char prior = d->snapshot[0];
        d->snapshot[0] = '!';
        g_signal_emit_by_name(move, "clicked");
        g_assert_false(d->busy);
        g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(move)), ==, "Confirm move");
        d->snapshot[0] = prior;
        gtk_menu_button_popdown(menu);
        g_assert_true(d->approved);
        g_assert_null(find_widget(p->content, "Start or resume copy", TRUE));
    } else {
        GtkWidget *originals_button = await_widget(p, "Review originals", TRUE);
        GtkMenuButton *menu = GTK_MENU_BUTTON(gtk_widget_get_prev_sibling(originals_button));
        gtk_menu_button_popup(menu);
        GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(menu));
        GtkWidget *review = find_widget(popover, "Review current file", TRUE);
        g_signal_emit_by_name(review, "clicked");
        while (!find_widget(popover, "Use current file", TRUE))
            pump("changed original");
        gtk_menu_button_popdown(menu);
    }
    click(p, "Find in plan");
    struct page *tree = current(d, side_group);
    GtkWidget *item = await_widget(tree, display, TRUE);
    g_assert_cmpuint(tree->offset, ==, 100);
    g_assert_cmpstr(g_object_get_data(G_OBJECT(item), "path"), ==, path);
    g_assert_true(gtk_widget_has_css_class(item, "primary"));
    settle();
}
