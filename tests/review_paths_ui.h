#include "../engine/desktop/manual_pause.h"

static void check_manual_reader(const char *id)
{
    FILE *stream = tmpfile();
    g_assert_nonnull(stream);
    g_autofree char *wire = g_strdup_printf("candidate\ta%%09b\t%%FF%%25\treason\t%s\t%s", id, id);
    fprintf(stream, "%s\n", wire);
    long committed = ftell(stream);
    fprintf(stream, "review\tpart%%00ial\tInvalid\t%s\n", id);
    fprintf(stream, "review\tbad%%GG\tInvalid\t%s\n", id);
    fprintf(stream, "skipped\t../bad\tInvalid\t%s\n", id);
    fprintf(stream, "review\ta\tInvalid\t%s\textra\n", id);
    g_autofree char *token = g_strnfill(64, 'a');
    fprintf(stream, "checkpoint\t%s:1:1:0:invalid\t%ld\n", token, committed);
    fputs("incomplete\t1\tfindings\t1\tskipped\t0\n", stream);
    struct cc_manual_totals totals;
    g_assert_false(cc_manual_footer(stream, token, &totals));
    rewind(stream);
    struct cc_manual_finding item;
    g_assert_cmpint(cc_manual_next(stream, &item), ==, CC_FINDING_ROW);
    g_assert_true(item.pair && !item.skipped);
    g_assert_cmpstr(item.source[1], ==, id);
    g_assert_cmpstr(item.path[0], ==, "a\tb");
    g_assert_cmpstr(item.path[1], ==, "\xff%");
    g_assert_cmpstr(item.wire, ==, wire);
    cc_finding_clear(&item);
    for (guint i = 0; i < 4; ++i)
        g_assert_cmpint(cc_manual_next(stream, &item), ==, CC_FINDING_ERROR);
    fclose(stream);
    stream = tmpfile();
    g_assert_nonnull(stream);
    fprintf(stream, "%s\nreview\tlong\t%0600d\t%s\n", wire, 1, id);
    fprintf(stream, "checkpoint\t%s:1:1:0:%064d\t%ld\n", token, 0, committed);
    fputs("incomplete\t2\tfindings\t1\tskipped\t0\n", stream);
    g_assert_true(cc_manual_footer(stream, token, &totals));
    g_assert_true(totals.incomplete && totals.examined == 2 && totals.findings == 1);
    g_assert_cmpuint(totals.committed, ==, (guint64)committed);
    g_assert_true(g_str_has_prefix(totals.checkpoint, token));
    g_assert_cmpint(fseek(stream, 0, SEEK_END), ==, 0);
    fputs("examined\t2\tfindings\t1\tskipped\t3\n", stream);
    g_assert_false(cc_manual_footer(stream, token, &totals));
    fclose(stream);
}

static void check_review_paths(struct desk *d)
{
    const char *raw = g_getenv("CC_TEST_REVIEW_PATHS");
    const char *names[] = {"a b", "a\tb", "a\\x09b", raw};
    char **first = g_ptr_array_index(d->sources, 0);
    g_autofree char *id = g_strdup(first[uuid]);
    check_manual_reader(id);
    struct page *source = cc_new_tab(d, files, id, main_group);
    render(source);
    await_widget(source, "empty", TRUE);
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i)
        g_hash_table_add(source->marks, g_strdup(names[i]));
    g_object_set_data(G_OBJECT(source->review), "hidden-ok", GINT_TO_POINTER(1));
    struct page *tab = cc_new_tab(d, analysis, NULL, main_group);
    render(tab);
    settle();
    GtkWidget *mark = await_widget(tab, "Use marks from all open", FALSE);
    GtkWidget *toggle = gtk_widget_get_ancestor(mark, GTK_TYPE_CHECK_BUTTON);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(toggle), TRUE);
    click(tab, "Review similarity scope");
    await_widget(tab, "4 files   ·", FALSE);
    click(tab, "Run similarity");
    await_widget(tab, "Similarity   ·   4 examined", FALSE);
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
        g_autofree char *display = cc_display_path(names[i]);
        g_autofree char *text = g_strconcat("Inputs    /    ", display, NULL);
        GtkWidget *link = await_widget(tab, text, TRUE);
        g_assert_cmpstr(g_object_get_data(G_OBJECT(link), "path"), ==, names[i]);
    }

    GtkWidget *simulate = await_widget(tab, "Simulate loss of selected sources", TRUE);
    GtkWidget *checks = g_object_get_data(G_OBJECT(simulate), "checks");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(gtk_widget_get_first_child(checks)), TRUE);
    g_signal_emit_by_name(simulate, "clicked");
    settle();
    await_widget(tab, "No remaining source    /    4 groups", FALSE);
    await_widget(tab, "All affected groups loaded.", FALSE);
    GtkWidget *report = g_object_get_data(G_OBJECT(tab->box), "report");
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
        g_autofree char *display = cc_display_path(names[i]);
        GtkWidget *item = find_widget(report, display, TRUE);
        g_assert_nonnull(item);
        g_assert_cmpstr(g_object_get_data(G_OBJECT(item), "path"), ==, names[i]);
    }
    GtkWidget *save = await_widget(tab, "Export simulation (TSV)", TRUE);
    g_autofree char *target = g_canonicalize_filename("simulation.tsv", NULL);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(save), "file"), target);
    g_signal_emit_by_name(save, "clicked");
    await_widget(tab, "Full simulation exported.", FALSE);

    struct page *chart = show(d, usage, id, main_group);
    await_widget(chart, "10 logical bytes", FALSE);
    GtkMenuButton *menu = NULL;
    for (GtkWidget *w = gtk_widget_get_first_child(chart->header); w;
         w = gtk_widget_get_next_sibling(w))
        if (GTK_IS_MENU_BUTTON(w) && !g_strcmp0(gtk_menu_button_get_label(GTK_MENU_BUTTON(w)), "Report"))
            menu = GTK_MENU_BUTTON(w);
    g_assert_nonnull(menu);
    gtk_menu_button_popup(menu);
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(menu));
    while (!find_widget(popover, "Export jsonl", TRUE))
        pump("native report sample");
    g_assert_nonnull(find_widget(popover, "1 sources    /    1 empty files", FALSE));
    g_assert_nonnull(find_widget(popover, "5 files    /    10 logical bytes", FALSE));
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
        g_autofree char *display = cc_display_path(names[i]);
        g_autofree char *text = g_strconcat("Inputs    /    ", display, NULL);
        g_assert_nonnull(find_widget(popover, text, FALSE));
    }
    gtk_menu_button_popdown(menu);
    struct page *plan = show(d, output, NULL, main_group);
    await_widget(plan, "Originals", TRUE);
    g_autofree char *display = cc_display_path(raw);
    g_autofree char *original = g_strconcat("Blank keeps    /", display, NULL);
    cc_plan_single(plan, id, raw, raw);
    GtkWidget *check = review_button(plan, "Check destinations");
    GtkWidget *dialog = g_object_get_data(G_OBJECT(plan->box), "plan-choices");
    g_assert_nonnull(find_widget(dialog, original, FALSE));
    GtkWidget *entry = g_object_get_data(G_OBJECT(dialog), "first-request");
    g_assert_true(gtk_widget_is_sensitive(entry));
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(entry)), ==, "");
    gtk_editable_set_text(GTK_EDITABLE(entry), "temporary");
    gtk_editable_set_text(GTK_EDITABLE(entry), "");
    g_signal_emit_by_name(check, "clicked");
    check = review_button(plan, "Check destinations");
    g_assert_nonnull(find_widget(dialog, original, FALSE));
    entry = g_object_get_data(G_OBJECT(dialog), "first-request");
    gtk_editable_set_text(GTK_EDITABLE(entry), "corrected");
    g_signal_emit_by_name(check, "clicked");
    GtkWidget *add = review_button(plan, "Add and keep");
    g_autofree char *updated = g_strconcat(display, "   →   /corrected", NULL);
    g_assert_nonnull(find_widget(dialog, updated, FALSE));
    g_assert_cmpuint(d->placements, ==, 1);
    g_signal_emit_by_name(add, "clicked");
    settle();
    g_assert_cmpuint(d->placements, ==, 2);
}
