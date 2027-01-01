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
