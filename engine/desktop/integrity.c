#include "row_window.h"
#include "ui.h"

static void schedule_command(GtkWidget *button, gpointer data);

static char *local_timestamp(const char *text)
{
    gint64 stamp = g_ascii_strtoll(text, NULL, 10);
    g_autoptr(GDateTime) time = stamp > 0 ? g_date_time_new_from_unix_local(stamp) : NULL;
    return time ? g_date_time_format(time, "%Y-%m-%d %H:%M") : g_strdup("—");
}

static GtkWidget *schedule_button(GtkWidget *box, struct page *p, const char *title, const char *op)
{
    GtkWidget *b = action(box, title, "border", G_CALLBACK(schedule_command), p);
    g_object_set_data(G_OBJECT(b), "op", (gpointer)op);
    return b;
}

static const char *check_filter(struct page *p)
{
    const char *filter = g_object_get_data(G_OBJECT(p->box), "check-filter");
    return filter ? filter : "all";
}

static void inspect_output(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    g_autofree char *path = g_strdup(g_object_get_data(G_OBJECT(button), "output"));
    g_autofree char *target =
        g_strdup(gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "schedule-root")));
    struct page *tab = show(p->desk, archive, NULL, main_group);
    gtk_editable_set_text(GTK_EDITABLE(tab->entry), target);
    GtkEditable *scope = g_object_get_data(G_OBJECT(tab->box), "audit-scope");
    gtk_editable_set_text(scope, path);
    gtk_widget_grab_focus(GTK_WIDGET(scope));
}

void cc_show_placement(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    g_autofree char *path = g_strdup(g_object_get_data(G_OBJECT(button), "output"));
    g_autofree char *folder = g_path_get_dirname(path);
    struct page *tab = show(p->desk, output, NULL, side_group);
    replace(&tab->path, !strcmp(folder, ".") ? "" : folder);
    tab->offset = 0;
    tab->output_details = FALSE;
    g_object_set_data_full(G_OBJECT(tab->box), "reveal-placement", g_steal_pointer(&path), g_free);
    render(tab);
}

static const char *check_advice(const char *reason)
{
    if (!strcmp(reason, "pending"))
        return "Copy incomplete. Reconnect sources and resume the copy job before retrying.";
    if (!strcmp(reason, "metadata"))
        return "Metadata differs or could not be verified. Inspect permissions, times and attributes.";
    if (!strcmp(reason, "content"))
        return "Payload did not verify. Keep the originals and compare the archive before recovery.";
    if (!strcmp(reason, "unstable"))
        return "The object changed during the check. Stop other writers and recheck.";
    return "Could not read the recorded object. Check its location, mount and permissions.";
}

static void check_item(GtkWidget *box, struct page *p, char **f)
{
    gboolean verified = !strcmp(f[2], "verified");
    gboolean problem = !strcmp(f[2], "failed") || !strcmp(f[2], "skipped");
    GtkWidget *item = row(box, 8);
    caption(item, verified ? "mint" : "gold", "%s", f[2]);
    g_autofree char *path = cc_display_path(f[1]);
    stretch(caption(item, "strong", "%s", path));
    g_autofree char *size = size_text(f[6]);
    caption(item, "mono", "%s", size);
    if (problem && p->desk->project && *p->desk->project) {
        GtkWidget *open = action(item, "Find in plan", "link", G_CALLBACK(cc_show_placement), p);
        g_object_set_data_full(G_OBJECT(open), "output", g_strdup(f[1]), g_free);
    }
    if (problem && g_utf8_validate(f[1], -1, NULL)) {
        GtkWidget *inspect = action(item, "Inspect", "border", G_CALLBACK(inspect_output), p);
        g_object_set_data_full(G_OBJECT(inspect), "output", g_strdup(f[1]), g_free);
    }
    GtkWidget *retry = schedule_button(item, p, "Recheck item", "path");
    g_object_set_data_full(G_OBJECT(retry), "output", g_strdup(f[1]), g_free);
    if (problem)
        caption(box, "gold", "%s", check_advice(f[7]));
    g_autofree char *ok = local_timestamp(f[3]);
    g_autofree char *last = local_timestamp(f[4]);
    g_autofree char *due = local_timestamp(f[5]);
    g_autofree char *read = local_timestamp(f[8]);
    caption(box, "sub", "Last success %s    /    Last attempt %s    /    Next %s", ok, last,
            verified ? due : "now");
    if (strcmp(f[8], "0"))
        caption(box, "sub", "Last verified payload read %s", read);
}

static void check_pager(GtkWidget *box, struct page *p, char **run)
{
    static const char *const labels[] = {"All", "Needs attention", "Due", "Failed",
                                         "Skipped", "Verified"};
    static const char *const filters[] = {"all", "attention", "due", "failed", "skipped",
                                          "verified"};
    GtkWidget *buttons = row(box, 4);
    for (guint i = 0; i < G_N_ELEMENTS(filters); i++) {
        GtkWidget *b = schedule_button(buttons, p, labels[i], "filter");
        g_object_set_data(G_OBJECT(b), "filter", (gpointer)filters[i]);
        gtk_widget_set_sensitive(b, strcmp(check_filter(p), filters[i]) != 0);
    }
    GtkWidget *pager = row(box, 8);
    GtkWidget *upcoming = schedule_button(pager, p, "Upcoming", "filter");
    g_object_set_data(G_OBJECT(upcoming), "filter", "upcoming");
    if (!strcmp(check_filter(p), "upcoming")) {
        gtk_widget_set_sensitive(upcoming, FALSE);
        caption(box, "sub", "Upcoming checks in deadline order. Earliest first.");
    }
    if (strcmp(run[9], "0"))
        caption(pager, "sub", "%s matching items", run[9]);
    else
        caption(pager, "sub", "No matching items.");
}

static void more_checks(struct page *p, GtkWidget *list, guint64 first);

static void checks(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "checks");
    if (!cc_rows_fetched(p))
        clear_box(box);
    const char *problem = g_object_get_data(G_OBJECT(p->box), "check-error");
    if (problem)
        caption(box, "gold", "%s", problem);
    if (error)
        caption(box, "gold", "%s", error);
    g_auto(GStrv) h = lines && *lines ? fields(*lines, 9) : NULL;
    g_auto(GStrv) run = h && lines[1] ? fields(lines[1], 15) : NULL;
    if (!h || strcmp(h[0], "schedule") || !run || strcmp(run[0], "run"))
        return;
    g_autofree char *identity = g_strconcat(lines[0], "\n", lines[1], NULL);
    if (!cc_rows_fetched(p)) {
        g_object_set_data_full(G_OBJECT(box), "schedule-state", g_strdup(identity), g_free);
        g_autofree char *scope = cc_display_path(h[3]);
        caption(box, "mono", "Archive %s    /    %s    /    every %s days", h[1],
                *scope ? scope : "All outputs", h[2]);
        caption(box, "strong",
                "%s items    ·    %s due    ·    %s failed    ·    %s skipped    ·    %s verified",
                h[4], h[5], h[6], h[7], h[8]);
        if (strcmp(run[1], "configured")) {
            g_autofree char *start = local_timestamp(run[2]);
            g_autofree char *end = local_timestamp(run[3]);
            gboolean stopped = !strcmp(run[8], "1");
            caption(box, stopped ? "gold" : "sub",
                    "Last run (%s) %s to %s    /    %s of %s processed    /    %s failed    /    %s skipped",
                    run[1], start, end, run[5], run[4], run[6], run[7]);
            if (stopped)
                caption(box, "gold", "Interrupted. Unfinished items retain their previous results.");
        }
        g_autofree char *next = local_timestamp(run[10]);
        g_autofree char *oldest = local_timestamp(run[12]);
        caption(box, "sub", "Previously verified %s of %s    /    Oldest success %s    /    Next deadline %s",
                run[11], h[4], oldest, next);
        g_autofree char *full_success = local_timestamp(run[13]);
        g_autofree char *full_read = local_timestamp(run[14]);
        caption(box, "sub", "Last full-scope success %s    /    Last full payload read %s",
                full_success, full_read);
        caption(box, "sub", "Recorded outcomes only. Run a check to confirm current bytes and metadata.");
        if (problem)
            caption(box, "gold", "For an unavailable archive, locate it or defer until it returns.");
        check_pager(box, p, run);
    } else if (g_strcmp0(identity, g_object_get_data(G_OBJECT(box), "schedule-state"))) {
        cc_rows_problem(cc_rows_fetched(p), "The schedule changed. Open Offline status again.");
        return;
    }
    GtkWidget *batch = column(NULL, 10);
    for (guint i = 2; lines[i] && i < 102; ++i) {
        g_auto(GStrv) f = fields(lines[i], 10);
        if (f && !strcmp(f[0], "check"))
            check_item(column(batch, 5), p, f);
    }
    cc_file_scroll(p->scroller);
    cc_rows_present(p, box, batch, g_ascii_strtoull(run[9], NULL, 10), more_checks);
}

static void more_checks(struct page *p, GtkWidget *list, guint64 first)
{
    (void)list;
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    request(p->desk, p, checks, "audit-status", p->path, start, "100", check_filter(p), NULL);
}

/* Read the published file even after an interrupted run or disconnected target.
 * Keep the run diagnostic visible above the last durable observations. */
static void read_checks(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    g_object_set_data_full(G_OBJECT(p->box), "check-error", g_strdup(error), g_free);
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    request(d, p, checks, "audit-status", p->path, start, "100", check_filter(p), NULL);
}

static void schedule_command(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *op = g_object_get_data(G_OBJECT(button), "op");
    const char *state = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    const char *target =
        gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "schedule-root"));
    g_autofree char *selected = g_strdup(g_object_get_data(G_OBJECT(button), "output"));
    gboolean create = !strcmp(op, "create");
    gboolean run = !strcmp(op, "due") || !strcmp(op, "all") || !strcmp(op, "path");
    if (d->busy || d->loading || !g_path_is_absolute(state) ||
        ((run || create) && !g_path_is_absolute(target))) {
        message(d, "Wait for the current job. Choose an absolute schedule path and a mounted "
                   "archive for new checks.");
        return;
    }
    if (!strcmp(op, "defer")) {
        ++p->serial;
        GtkWidget *results = g_object_get_data(G_OBJECT(p->box), "checks");
        clear_box(results);
        caption(results, "sub", "Check deferred. Deadlines and results stay unchanged.");
        caption(results, "sub", "Use Offline status to review outstanding checks. "
                                "Choose Run due when the archive is available.");
        return;
    }
    if (!strcmp(op, "filter"))
        g_object_set_data(G_OBJECT(p->box), "check-filter",
                          g_object_get_data(G_OBJECT(button), "filter"));
    else if (create || !strcmp(op, "status"))
        g_object_set_data(G_OBJECT(p->box), "check-filter", NULL);
    p->offset = 0;
    replace(&p->path, state);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "checks");
    clear_box(box);
    caption(box, "sub", "%s", run ? "Verifying archive…" : "Reading schedule…");
    if (create) {
        const char *days = gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "interval"));
        const char *scope =
            gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "check-scope"));
        request(d, p, read_checks, "audit-plan", state, target, days, *scope ? scope : NULL, NULL);
    } else if (run)
        request(d, p, read_checks, "audit-run", state, target, op, selected, NULL);
    else
        read_checks(d, p, NULL, NULL);
}

static void clear_checks(GtkEditable *field, gpointer data)
{
    (void)field;
    struct page *p = data;
    p->serial++;
    clear_box(g_object_get_data(G_OBJECT(p->box), "checks"));
}

void integrity_page(struct page *p)
{
    GtkWidget *box = p->content;
    caption(p->header, "strong", "Archive integrity");
    job_controls(p);
    caption(box, "title", "Verification schedule");
    caption(box, "sub", "Keep a local check file outside the archive. Checks run only on request.");
    GtkWidget *line = row(box, 6);
    g_autofree char *suggestion = g_strconcat(p->desk->project, ".checks", NULL);
    p->entry = input(line, "Local schedule file", *p->path ? p->path : suggestion);
    choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    schedule_button(line, p, "Offline status", "status");
    line = row(box, 6);
    GtkWidget *target = input(line, "Mounted archive root", p->desk->target);
    choose(line, target, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    gtk_button_set_label(GTK_BUTTON(gtk_widget_get_last_child(line)), "Locate archive…");
    g_object_set_data(G_OBJECT(p->box), "schedule-root", target);
    line = row(box, 6);
    GtkWidget *scope = input(line, "Optional subtree for a new schedule", NULL);
    caption(line, "sub", "Days");
    GtkWidget *interval = input(line, "Days", "30");
    g_object_set_data(G_OBJECT(p->box), "interval", interval);
    g_object_set_data(G_OBJECT(p->box), "check-scope", scope);
    schedule_button(line, p, "Create schedule", "create");
    caption(box, "sub",
            "Run due retries failed and skipped items. Each run uses the scope saved in the "
            "selected file.");
    line = row(box, 6);
    schedule_button(line, p, "Run due", "due");
    schedule_button(line, p, "Recheck all", "all");
    schedule_button(line, p, "Defer check", "defer");
    g_object_set_data(G_OBJECT(p->box), "checks", column(box, 6));
    g_signal_connect(p->entry, "changed", G_CALLBACK(clear_checks), p);
    g_signal_connect(target, "changed", G_CALLBACK(clear_checks), p);
}

void open_schedule(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct page *tab = show(p->desk, integrity, NULL, main_group);
    gtk_editable_set_text(g_object_get_data(G_OBJECT(tab->box), "schedule-root"),
                          gtk_editable_get_text(GTK_EDITABLE(p->entry)));
    gtk_editable_set_text(
        g_object_get_data(G_OBJECT(tab->box), "check-scope"),
        gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "audit-scope")));
}
