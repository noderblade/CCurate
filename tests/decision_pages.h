static GtkWidget *decision_edge(struct page *p, const char *text, gboolean button, gboolean end)
{
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->scroller));
    for (;;) {
        gtk_adjustment_set_value(y, end ? gtk_adjustment_get_upper(y) : 0);
        first_paint(p->box);
        GtkWidget *match = find_widget(p->content, text, button);
        if (match) {
            GtkWidget *list = gtk_widget_get_parent(gtk_widget_get_parent(match));
            guint64 first, stop;
            cc_rows_span(list, &first, &stop);
            g_assert_cmpuint(stop, >, first);
            g_assert_cmpuint(stop - first, <=, 3 * CC_VISIBLE_ROWS);
            return match;
        }
        pump(text);
    }
}

static void test_decision_pages(struct desk *d)
{
    struct page *p = show(d, curation, NULL, main_group);
    render(p);
    await_widget(p, "Tag-000", TRUE);
    const void *index = g_object_get_data(G_OBJECT(p->box), "decision-page");
    g_assert_nonnull(index);
    decision_edge(p, "Verified: copies", TRUE, TRUE);
    decision_edge(p, "Tag-000", TRUE, FALSE);
    GtkWidget *last = decision_edge(p, "Verified: copies", TRUE, TRUE);
    g_assert_true(g_object_get_data(G_OBJECT(p->box), "decision-page") == index);
    g_signal_emit_by_name(last, "clicked");
    await_widget(p, "first\\x09item", TRUE);
    decision_edge(p, "item-319", TRUE, TRUE);
    GtkWidget *open = decision_edge(p, "first\\x09item", TRUE, FALSE);
    g_signal_emit_by_name(open, "clicked");
    struct page *item = current(d, main_group);
    g_assert_true(item != p && item->type == curation);
    g_assert_cmpstr(item->path, ==, "first\titem");
    await_widget(item, "Tag-000", FALSE);
    decision_edge(item, "Verified: copies", FALSE, TRUE);
    decision_edge(item, "Tag-000", FALSE, FALSE);
    click(item, "Mark reviewed");
    settle();
    await_widget(item, "Mark unreviewed", TRUE);
    close_tab(NULL, item);
    GtkWidget *all = find_widget(p->header, "All labels", TRUE);
    g_assert_nonnull(all);
    g_signal_emit_by_name(all, "clicked");
    close_tab(NULL, p);
    settle();
    g_print("Bounded project labels, offline members and path decisions in both directions.\n");
}
