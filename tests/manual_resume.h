/* This fixture represents the output boundary of an interrupted helper.
 * tests/media.py exercises actual scan priority and CLI continuation. */
#include "../engine/desktop/manual_pause.h"
#include "../engine/desktop/row_window.h"

#ifdef G_OS_UNIX
/* Repeating one selected path exercises both former limits while keeping
 * the number of real filesystem reads and the fixture size small. */
static void check_large_checkpoint(struct desk *d, const char *id)
{
    const guint pairs = 524289;
    char *header[] = {d->cli, "scope", d->project, "--analysis", "quality"};
    g_autofree char **args = g_new0(char *, G_N_ELEMENTS(header) + 2 * pairs + 1);
    memcpy(args, header, sizeof(header));
    for (guint i = 0; i < pairs; ++i) {
        args[5 + 2 * i] = (char *)id;
        args[6 + 2 * i] = "";
    }
    const char *const *fields_arg = (const char *const *)(args + 5);
    gsize length = cc_manual_scope_size(fields_arg, 2 * pairs);
    g_assert_cmpuint(length, >, 16 * 1024 * 1024);
    struct cc_error problem = {0};
    atomic_int cancelled = 1;
    g_assert_cmpint(cc_manual_scope_stream(fields_arg, &cancelled, &problem), ==, -1);
    memset(&problem, 0, sizeof(problem));
    int fd = cc_manual_scope_stream(fields_arg, NULL, &problem);
    g_assert_cmpint(fd, >=, 0);
    struct stat st;
    g_assert_cmpint(fstat(fd, &st), ==, 0);
    g_assert_cmpuint(st.st_nlink, ==, 0);
    g_assert_cmpuint(st.st_size, ==, sizeof(struct cc_manual_scope_header) + length);
    close(fd);
    struct cc_job job = {.output = tmpfile()};
    g_assert_nonnull(job.output);
    g_assert_cmpint(cc_run(&job, 5 + 2 * pairs, args, &problem), ==, 0);
    rewind(job.output);
    char answer[1024];
    g_assert_nonnull(fgets(answer, sizeof(answer), job.output));
    fclose(job.output);
    g_auto(GStrv) review = fields(g_strchomp(answer), 7);
    g_assert_nonnull(review);
    args[1] = "quality";
    args[3] = "--review";
    args[4] = review[6];
    FILE *stream = tmpfile();
    g_assert_nonnull(stream);
    fprintf(stream, "checkpoint\t%s:1:0:0:%064d\t0\nincomplete\t1\tfindings\t0\tskipped\t0\n",
            review[6], 0);
    g_assert_true(cc_pause_record(args, d->snapshot, stream, FALSE, FALSE));
    fclose(stream);
    g_autofree char *path = cc_pause_path(d->project, "quality");
    g_autoptr(GCancellable) stop = g_cancellable_new();
    g_cancellable_cancel(stop);
    g_assert_null(cc_pause_open(path, d->snapshot, stop));
    struct cc_paused_review *saved = cc_pause_open(path, d->snapshot, NULL);
    g_assert_nonnull(saved);
    g_assert_cmpuint(saved->pairs->len, ==, pairs * 2);
    g_assert_cmpstr(g_ptr_array_index(saved->pairs, 2 * pairs - 2), ==, id);
    g_assert_cmpstr(g_ptr_array_index(saved->pairs, 2 * pairs - 1), ==, "");
    cc_pause_free(saved);
    g_assert_true(cc_pause_record(args, d->snapshot, NULL, TRUE, FALSE));
}

static void check_finding_rows(struct page *tab)
{
    const char *first = "Inputs    /    item-000000-";
    GtkWidget *file = await_widget(tab, first, TRUE);
    GtkWidget *list = gtk_widget_get_parent(gtk_widget_get_parent(gtk_widget_get_parent(file)));
    g_assert_true(gtk_widget_has_css_class(tab->scroller, "file-scroll"));
    click(tab, "Dismiss");
    await_widget(tab, "Restore", TRUE);
    scroll_to_widget(tab, "Inputs    /    item-000107-", TRUE);
    g_assert_null(find_widget(tab->content, first, TRUE));
    guint64 start, end;
    cc_rows_span(list, &start, &end);
    g_assert_cmpuint(start, >, 0);
    g_assert_cmpuint(end - start, <=, 72);
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(tab->scroller));
    while (!find_widget(tab->content, first, TRUE)) {
        gtk_adjustment_set_value(y, 0);
        pump("returning to first finding");
    }
    click(tab, "Restore");
}

static void check_paused_exceptions(struct page *source)
{
    struct desk *d = source->desk;
    g_auto(GStrv) selection = cc_result_scope(source);
    guint n = g_strv_length(selection) - 1;
    g_assert_cmpstr(selection[1], ==, "--except");
    g_autofree char *width = g_strdup_printf("%u", n);
    char *header[] = {d->cli, "scope", d->project, "--analysis", "quality", "--matches", width};
    g_autofree char **args = g_new(char *, G_N_ELEMENTS(header) + n + 1);
    memcpy(args, header, sizeof(header));
    memcpy(args + G_N_ELEMENTS(header), selection + 1, (n + 1) * sizeof(*args));

    /* Use the real token even when the request exceeds the exec argument limit. */
    struct cc_job job = {.output = tmpfile()};
    struct cc_error problem = {0};
    g_assert_nonnull(job.output);
    g_assert_cmpint(cc_run(&job, (int)(G_N_ELEMENTS(header) + n), args, &problem), ==, 0);
    rewind(job.output);
    char answer[1024];
    g_assert_nonnull(fgets(answer, sizeof(answer), job.output));
    fclose(job.output);
    g_auto(GStrv) review = fields(g_strchomp(answer), 7);
    g_assert_nonnull(review);
    args[1] = "quality";
    args[3] = "--review";
    args[4] = review[6];
    FILE *stream = tmpfile();
    g_assert_nonnull(stream);
    fprintf(stream, "checkpoint\t%s:1:0:0:%064d\t0\nincomplete\t1\tfindings\t0\tskipped\t0\n",
            review[6], 0);
    g_assert_true(cc_pause_record(args, d->snapshot, stream, FALSE, FALSE));
    fclose(stream);

    struct page *tab = cc_new_tab(d, analysis, NULL, main_group);
    render(tab);
    click(tab, "Review paused metadata scope");
    await_widget(tab, "Run metadata quality    /    Resume", TRUE);
    await_widget(tab, "Excluded paths    ", FALSE);
    g_assert_nonnull(find_widget(tab->content, selection[3], FALSE));
    g_assert_null(find_widget(tab->content, "Next exclusions", TRUE));
    guint omitted = (guint)g_ascii_strtoull(selection[2], NULL, 10);
    g_assert_cmpuint(omitted, >, 96);
    scroll_to_widget(tab, selection[omitted + 2], FALSE);
    g_assert_null(find_widget(tab->content, selection[3], FALSE));
    GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(tab->scroller));
    while (!find_widget(tab->content, selection[3], FALSE)) {
        gtk_adjustment_set_value(y, 0);
        pump("returning to first excluded path");
    }
    g_assert_false(d->busy);
    close_tab(NULL, tab);
    g_assert_true(cc_pause_record(args, d->snapshot, NULL, TRUE, FALSE));
}
#endif

static void check_manual_scope(struct desk *d)
{
#ifdef G_OS_UNIX
    char **first = g_ptr_array_index(d->sources, 0);
    check_large_checkpoint(d, first[uuid]);
    struct page *source = cc_new_tab(d, files, first[uuid], main_group);
    render(source);
    await_widget(source, "item-", TRUE);
    for (guint whole = 0; whole < 2; ++whole) {
        if (whole)
            select_all_matches(source);
        GDir *dir = g_dir_open("inputs", 0, NULL);
        g_assert_nonnull(dir);
        guint count = 0;
        gsize bytes = 0;
        for (const char *name; (name = g_dir_read_name(dir));) {
            ++count;
            if (whole && g_str_has_prefix(name, "keep-"))
                continue;
            bytes += strlen(first[uuid]) + strlen(name) + 2;
            if (whole)
                cc_whole_toggle(source, name, FALSE);
            else
                g_hash_table_add(source->marks, g_strdup(name));
        }
        g_dir_close(dir);
        g_assert_cmpuint(bytes, >, (gsize)sysconf(_SC_ARG_MAX));
        if (whole) {
            g_assert_cmpuint(cc_whole_excluded(source), ==, count - 1);
            g_assert_cmpuint(cc_whole_count(source), ==, 1);
        } else {
            g_object_set_data(G_OBJECT(source->review), "hidden-ok", GINT_TO_POINTER(1));
        }
        for (guint quality = 0; quality < 2; ++quality) {
            struct page *tab = cc_new_tab(d, analysis, NULL, main_group);
            render(tab);
            settle();
            GtkWidget *mark = await_widget(tab, "Use marks from all open", FALSE);
            GtkWidget *toggle = gtk_widget_get_ancestor(mark, GTK_TYPE_CHECK_BUTTON);
            g_assert_nonnull(toggle);
            gtk_check_button_set_active(GTK_CHECK_BUTTON(toggle), TRUE);
            g_assert_false(d->busy);
            g_assert_null(g_object_get_data(G_OBJECT(tab->box), "inventory"));
            click(tab, quality ? "Review metadata scope" : "Review similarity scope");
            g_autofree char *selected = g_strdup_printf("%u files   ·", whole ? 1 : count);
            await_widget(tab, selected, FALSE);
            settle();
            g_assert_null(g_object_get_data(G_OBJECT(tab->box), "inventory"));
            click(tab, quality ? "Run metadata quality" : "Run similarity");
            settle();
            const char *tool = quality ? "quality" : "similarity";
            g_autofree char *summary = g_strdup_printf("%s   ·   %u examined",
                quality ? "Metadata quality" : "Similarity", whole ? 1 : count);
            await_widget(tab, summary, FALSE);
            if (!whole && !quality)
                check_finding_rows(tab);
            FILE *inventory = g_object_get_data(G_OBJECT(tab->box), "inventory");
            g_assert_nonnull(inventory);
            rewind(inventory);
            g_autofree char *result = g_strdup_printf("%s-%u.tsv", tool, whole);
            FILE *copy = fopen(result, "wb");
            g_assert_nonnull(copy);
            char buffer[8192];
            size_t n;
            while ((n = fread(buffer, 1, sizeof(buffer), inventory)))
                g_assert_cmpuint(fwrite(buffer, 1, n, copy), ==, n);
            g_assert_false(ferror(inventory));
            g_assert_cmpint(fclose(copy), ==, 0);
            close_tab(NULL, tab);
            settle();
        }
        if (whole)
            check_paused_exceptions(source);
        g_hash_table_remove_all(source->marks);
        cc_marks_reset(source);
    }
#else
    (void)d;
#endif
}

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
    await_widget(tab, "Paused scope    1 selections", FALSE);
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
    g_autofree char *updated = g_strdup_printf("%064d", 1);
    cc_pause_expire(d->project, updated);
    g_assert_false(g_file_test(file, G_FILE_TEST_EXISTS));
    fclose(stream);
    g_assert_cmpuint(d->placements, ==, before);
#else
    (void)d;
#endif
}
