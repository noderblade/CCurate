#include "row_window.h"
#include "ui.h"
#include "ccurate/maintenance_reply.h"
#include <inttypes.h>

static void schedule_command(GtkWidget *button, gpointer data);

static char *local_timestamp(uint64_t stamp)
{
    g_autoptr(GDateTime) time = stamp > 0 && stamp <= G_MAXINT64
                               ? g_date_time_new_from_unix_local((gint64)stamp) : NULL;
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

static const char *check_advice(enum cc_check_reason reason)
{
    if (reason == CC_CHECK_PENDING)
        return "Copy incomplete. Reconnect sources and resume the copy job before retrying.";
    if (reason == CC_CHECK_METADATA)
        return "Metadata differs or could not be verified. Inspect permissions, times and attributes.";
    if (reason == CC_CHECK_BYTES)
        return "Payload did not verify. Keep the originals and compare the archive before recovery.";
    if (reason == CC_CHECK_UNSTABLE)
        return "The object changed during the check. Stop other writers and recheck.";
    return "Could not read the recorded object. Check its location, mount and permissions.";
}

static void check_item(GtkWidget *box, struct page *p, const struct cc_schedule_row *f)
{
    static const char *const states[] = {"due", "failed", "skipped", "verified"};
    gboolean verified = f->state == CC_SCHEDULE_VERIFIED;
    gboolean problem = f->state == CC_SCHEDULE_FAILED || f->state == CC_SCHEDULE_SKIPPED;
    GtkWidget *item = row(box, 8);
    caption(item, verified ? "mint" : "gold", "%s", states[f->state]);
    g_autofree char *path = cc_display_path(f->path);
    stretch(caption(item, "strong", "%s", path));
    g_autofree char *size = g_format_size_full(f->bytes, G_FORMAT_SIZE_IEC_UNITS);
    caption(item, "mono", "%s", size);
    if (problem && p->desk->project && *p->desk->project) {
        GtkWidget *open = action(item, "Find in plan", "link", G_CALLBACK(cc_show_placement), p);
        g_object_set_data_full(G_OBJECT(open), "output", g_strdup(f->path), g_free);
    }
    if (problem && g_utf8_validate(f->path, -1, NULL)) {
        GtkWidget *inspect = action(item, "Inspect", "border", G_CALLBACK(inspect_output), p);
        g_object_set_data_full(G_OBJECT(inspect), "output", g_strdup(f->path), g_free);
    }
    GtkWidget *retry = schedule_button(item, p, "Recheck item", "path");
    g_object_set_data_full(G_OBJECT(retry), "output", g_strdup(f->path), g_free);
    if (problem)
        caption(box, "gold", "%s", check_advice(f->reason));
    g_autofree char *ok = local_timestamp(f->success);
    g_autofree char *last = local_timestamp(f->attempt);
    g_autofree char *due = local_timestamp(f->deadline);
    g_autofree char *read = local_timestamp(f->last_read);
    caption(box, "sub", "Last success %s    /    Last attempt %s    /    Next %s", ok, last,
            verified ? due : "now");
    if (f->last_read)
        caption(box, "sub", "Last verified payload read %s", read);
}

static void check_pager(GtkWidget *box, struct page *p, uint64_t matching)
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
    if (matching)
        caption(pager, "sub", "%" PRIu64 " matching items", matching);
    else
        caption(pager, "sub", "No matching items.");
}

static void more_checks(struct page *p, GtkWidget *list, guint64 first);

static void checks(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    GObject *obj = G_OBJECT(p->box);
    GtkWidget *box = g_object_get_data(obj, "checks");
    GtkWidget *existing = cc_rows_fetched(p);
    if (!existing)
        clear_box(box);
    const char *problem = g_object_get_data(obj, "check-error");
    if (problem && !existing)
        caption(box, "gold", "%s", problem);
    const struct cc_maintenance_reply *reply = g_object_get_data(obj, "maintenance-reply");
    if (error || !reply || reply->kind != CC_MAINT_SCHEDULE) {
        const char *notice = error ? error : "Read the audit schedule again.";
        if (existing)
            cc_rows_problem(existing, notice);
        else
            caption(box, "gold", "%s", notice);
        return;
    }
    const struct cc_schedule_page *page = &reply->schedule;
    if (!existing) {
        g_object_set_data_full(G_OBJECT(box), "schedule-state",
                               g_memdup2(&page->version, sizeof(page->version)), g_free);
        g_autofree char *scope = cc_display_path(reply->scope);
        caption(box, "mono", "Archive %s    /    %s    /    every %" PRIu64 " days",
                reply->uuid, *scope ? scope : "All outputs", page->days);
        const uint64_t *totals = page->version.totals;
        caption(box, "strong", "%" PRIu64 " items    ·    %" PRIu64 " due    ·    %" PRIu64
                " failed    ·    %" PRIu64 " skipped    ·    %" PRIu64 " verified", page->count,
                totals[CC_SCHEDULE_DUE], totals[CC_SCHEDULE_FAILED], totals[CC_SCHEDULE_SKIPPED],
                totals[CC_SCHEDULE_VERIFIED]);
        const struct cc_schedule_run *run = &page->run;
        if (run->mode != CC_SCHEDULE_CONFIGURED) {
            static const char *const modes[] = {"configured", "due", "all", "path"};
            g_autofree char *start = local_timestamp(run->started);
            g_autofree char *end = local_timestamp(run->finished);
            caption(box, run->interrupted ? "gold" : "sub",
                    "Last run (%s) %s to %s    /    %" PRIu64 " of %" PRIu64
                    " processed    /    %" PRIu64 " failed    /    %" PRIu64 " skipped",
                    modes[run->mode], start, end, run->checked, run->requested,
                    run->failures, run->skips);
            if (run->interrupted)
                caption(box, "gold", "Interrupted. Unfinished items retain their previous results.");
        }
        g_autofree char *next = local_timestamp(page->earliest);
        g_autofree char *oldest = local_timestamp(page->oldest);
        caption(box, "sub", "Previously verified %" PRIu64 " of %" PRIu64
                "    /    Oldest success %s    /    Next deadline %s",
                page->checked, page->count, oldest, next);
        g_autofree char *full_success = local_timestamp(page->scope_success);
        g_autofree char *full_read = local_timestamp(page->scope_read);
        caption(box, "sub", "Last full-scope success %s    /    Last full payload read %s",
                full_success, full_read);
        caption(box, "sub", "Recorded outcomes only. Run a check to confirm current bytes and metadata.");
        if (problem)
            caption(box, "gold", "For an unavailable archive, locate it or defer until it returns.");
        check_pager(box, p, page->selected);
    } else {
        const struct cc_schedule_version *prior = g_object_get_data(G_OBJECT(box), "schedule-state");
        if (!prior || memcmp(prior, &page->version, sizeof(*prior))) {
            cc_rows_problem(existing, "The schedule changed. Open Offline status again.");
            return;
        }
    }
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; ++i)
        check_item(column(batch, 5), p, page->rows + i);
    cc_file_scroll(p->scroller);
    cc_rows_present(p, box, batch, page->selected, more_checks);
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
