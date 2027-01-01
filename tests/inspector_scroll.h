/* Included by desktop_jobs.c, using the normal production window. */
static guint mounted_children(GtkWidget *box)
{
    guint count = 0;
    for (GtkWidget *child = gtk_widget_get_first_child(box); child;
         child = gtk_widget_get_next_sibling(child))
        ++count;
    return count;
}

static void check_inspector_scroll(struct desk *d)
{
    char **first = g_ptr_array_index(d->sources, 0);
    replace(&d->selected_id, first[uuid]);
    replace(&d->selected, "same-000");
    struct page *p = show_preview(d, TRUE);
    p->sort_key = 1;
    render(p);
    GtkWidget *head = await_widget(p, "KNOWN LOCATIONS", FALSE);
    GtkWidget *list = g_object_get_data(G_OBJECT(p->header), "location-rows");
    first_paint(p->box);
    scroll_edge(p, TRUE, "same-730");
    g_assert_true(head == find_widget(p->content, "KNOWN LOCATIONS", FALSE));
    g_assert_cmpuint(mounted_children(list), <=, 300);
    g_assert_null(find_widget(list, "same-000", TRUE));
    scroll_edge(p, FALSE, "same-000");
    g_assert_cmpuint(mounted_children(list), <=, 300);
    g_assert_null(find_widget(list, "same-730", TRUE));
    scroll_edge(p, TRUE, "same-730");
    click(p, "same-730");
    await_widget(p, "KNOWN LOCATIONS", FALSE);
    g_assert_true(p->pinned);
    g_assert_cmpstr(p->selection, ==, "same-730");
    g_assert_cmpstr(d->selected, ==, "same-000");
    close_tab(NULL, p);

    replace(&d->selected, "bytes");
    p = show_preview(d, TRUE);
    click(p, "Show hex");
    GtkWidget *bytes = await_widget(p, "00000000  61 62 63", FALSE);
    GtkWidget *frame = gtk_widget_get_ancestor(bytes, GTK_TYPE_SCROLLED_WINDOW);
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    list = gtk_widget_get_parent(bytes);
    for (int i = 0; i < 2; ++i) {
        while (!find_widget(list, "00800000  78 79 7a", FALSE)) {
            gtk_adjustment_set_value(y, gtk_adjustment_get_upper(y));
            pump("last partial block");
        }
        g_assert_cmpuint(mounted_children(list), <=, 12);
        g_assert_null(find_widget(list, "00000000  61 62 63", FALSE));
        while (!find_widget(list, "00000000  61 62 63", FALSE)) {
            gtk_adjustment_set_value(y, 0);
            pump("start of hex file");
        }
        g_assert_cmpuint(mounted_children(list), <=, 12);
    }
    GtkWidget *jump = await_widget(p, "Jump to byte", FALSE);
    GtkWidget *entry = gtk_widget_get_next_sibling(jump);
    gtk_editable_set_text(GTK_EDITABLE(entry), "0x4000f1");
    g_signal_emit_by_name(entry, "activate");
    bytes = await_widget(p, "00400000  00", FALSE);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(bytes)), "004000f0  00 64"));
    await_widget(p, "003fff00  00", FALSE);
    await_widget(p, "00400100  00", FALSE);
    g_assert_cmpuint(p->byte_offset, ==, 0x4000f1);
    g_assert_cmpuint(mounted_children(gtk_widget_get_parent(bytes)), <=, 12);
    g_assert_nonnull(gtk_label_get_attributes(GTK_LABEL(bytes)));
    g_print("Bounded inspector scrolled 731 locations and 8 MiB of live bytes in both directions.\n");
}
