/* This fixture represents the output boundary of an interrupted helper.
 * tests/media.py exercises actual scan priority and CLI continuation. */
#include "../engine/desktop/manual_pause.h"

static void check_manual_resume(struct desk *d)
{
#ifdef G_OS_UNIX
    char **second = g_ptr_array_index(d->sources, 1);
    guint64 before = d->placements;
    char *review[] = {d->cli,    "scope",      d->project, "--analysis",
                      "quality", second[uuid], "alias",    NULL};
    g_autofree char *answer = NULL;
    int status;
    g_assert_true(g_spawn_sync(NULL, review, NULL, 0, NULL, NULL, &answer, NULL, &status, NULL));
    g_assert_true(g_spawn_check_wait_status(status, NULL));
    g_strchomp(answer);
    g_auto(GStrv) result = fields(answer, 7);
    g_assert_nonnull(result);
    g_assert_cmpstr(result[1], ==, "1");
    char *args[] = {d->cli,    "quality",    d->project, "--review",
                    result[6], second[uuid], "alias",    NULL};
    g_autofree char *file = cc_pause_path(d->project, "quality");
    g_autofree char *other = cc_pause_path(d->project, "similarity");
    FILE *stream = tmpfile();
    g_assert_nonnull(stream);
    fprintf(stream, "review\talias\tFixture\t%s\n", second[uuid]);
    long committed = ftell(stream);
    fprintf(stream, "review\tpartial\tDiscard this\t%s\n", second[uuid]);
    fprintf(stream, "checkpoint\t%s:1:1:0:%064d\t%ld\nincomplete\t1\tfindings\t1\tskipped\t0\n",
            result[6], 0, committed);
    g_assert_true(cc_pause_record(args, d->snapshot, stream, FALSE, FALSE));
    g_assert_true(cc_pause_current(file, d->snapshot));
    g_assert_false(cc_pause_current(other, d->snapshot));
    g_assert_false(cc_pause_current(file, "new project"));
    struct cc_paused_review *saved = cc_pause_open(file, d->snapshot, NULL);
    g_assert_nonnull(saved);
    g_assert_cmpint(saved->committed, ==, committed);
    g_assert_cmpint(ftell(saved->prefix), ==, committed);
    g_assert_cmpuint(saved->pairs->len, ==, 2);
    g_assert_cmpstr(g_ptr_array_index(saved->pairs, 1), ==, "alias");
    cc_pause_free(saved);

    /* Reopening the tab cannot start the tool. A fresh review is mandatory. */
    struct page *tab = cc_new_tab(d, analysis, NULL, main_group);
    render(tab);
    g_assert_null(find_widget(tab->content, "Run metadata quality", TRUE));
    struct cc_manual_progress item = {.examined = 1, .path = "alias"};
    g_strlcpy(item.uuid, second[uuid], sizeof(item.uuid));
    tab->stop_token = 1;
    cc_manual_inspect(tab, &item);
    await_widget(tab, "Current input    Secondary", FALSE);
    GtkWidget *inspect = await_widget(tab, "Inspect current input", TRUE);
    g_assert_cmpstr(g_object_get_data(G_OBJECT(inspect), "path"), ==, "alias");
    /* An obsolete callback cannot inspect an input from the previous run. */
    g_autofree char *selected = g_strdup(d->selected);
    tab->stop_token = 0;
    g_signal_emit_by_name(inspect, "clicked");
    g_assert_cmpstr(d->selected, ==, selected);
    cc_manual_inspect(tab, NULL);
    click(tab, "Review paused metadata scope");
    await_widget(tab, "Run metadata quality    /    Resume", TRUE);
    await_widget(tab, "Paused scope    1 paths", FALSE);
    g_assert_false(d->busy);
    close_tab(NULL, tab);
    g_assert_true(cc_pause_current(file, d->snapshot));

    FILE *append = fopen(file, "ab");
    g_assert_nonnull(append);
    fputs("damaged", append);
    fclose(append);
    g_assert_null(cc_pause_open(file, d->snapshot, NULL));
    tab = cc_new_tab(d, analysis, NULL, main_group);
    render(tab);
    click(tab, "Review paused metadata scope");
    await_widget(tab, "Paused review changed", FALSE);
    g_assert_null(find_widget(tab->content, "Run metadata quality", TRUE));
    click(tab, "Discard checkpoint");
    g_assert_false(g_file_test(file, G_FILE_TEST_EXISTS));
    close_tab(NULL, tab);
    g_assert_true(cc_pause_record(args, d->snapshot, stream, FALSE, FALSE));
    g_assert_true(cc_pause_record(args, d->snapshot, stream, TRUE, FALSE));
    g_assert_false(g_file_test(file, G_FILE_TEST_EXISTS));
    g_assert_true(cc_pause_record(args, d->snapshot, stream, FALSE, FALSE));
    g_autofree char *updated = g_strdup_printf("project\tTest\t0\t0\t0\t%064d\n", 1);
    cc_pause_expire(d->project, updated);
    g_assert_false(g_file_test(file, G_FILE_TEST_EXISTS));
    fclose(stream);
    g_assert_cmpuint(d->placements, ==, before);
#else
    (void)d;
#endif
}
