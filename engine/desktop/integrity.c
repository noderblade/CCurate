#include "ui.h"

static void schedule_command(GtkWidget *button, gpointer data);

static char *local_timestamp(const char *text)
{
    gint64 stamp = g_ascii_strtoll(text, NULL, 10);
    g_autoptr(GDateTime) time = stamp > 0 ? g_date_time_new_from_unix_local(stamp) : NULL;
    return time ? g_date_time_format(time, "%Y-%m-%d %H:%M") : g_strdup("—");
}

static void schedule_button(GtkWidget *box, struct page *p, const char *title, const char *op)
{
    GtkWidget *b = action(box, title, "border", G_CALLBACK(schedule_command), p);
    g_object_set_data(G_OBJECT(b), "op", (gpointer)op);
}

static void checks(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "checks");
    clear_box(box);
    if (error)
        caption(box, "gold", "%s", error);
    g_auto(GStrv) h = lines && *lines ? fields(*lines, 9) : NULL;
    if (!h || strcmp(h[0], "schedule"))
        return;
    caption(box, "mono", "Archive %s    /    %s    /    every %s days", h[1],
            *h[3] ? h[3] : "All outputs", h[2]);
    caption(box, "strong",
            "%s items    ·    %s due    ·    %s failed    ·    %s skipped    ·    %s verified",
            h[4], h[5], h[6], h[7], h[8]);
    caption(box, "sub",
            "Recorded outcomes only. Run a check to confirm current bytes and metadata.");
    GtkWidget *pager = row(box, 8);
    if (p->offset)
        schedule_button(pager, p, "Previous", "back");
    if (p->offset + 100 < g_ascii_strtoull(h[4], NULL, 10))
        schedule_button(pager, p, "Next", "next");
    for (guint i = 1; lines[i] && i <= 100; ++i) {
        g_auto(GStrv) f = fields(lines[i], 7);
        if (!f || strcmp(f[0], "check"))
            continue;
        GtkWidget *item = row(box, 12);
        caption(item, !strcmp(f[2], "verified") ? "mint" : "gold", "%s", f[2]);
        stretch(caption(item, "strong", "%s", f[1]));
        g_autofree char *size = size_text(f[6]);
        caption(item, "mono", "%s", size);
        g_autofree char *ok = local_timestamp(f[3]);
        g_autofree char *last = local_timestamp(f[4]);
        g_autofree char *due = local_timestamp(f[5]);
        caption(box, "sub", "Last success %s    /    Last attempt %s    /    Next %s", ok, last,
                due);
    }
}

static void schedule_command(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *op = g_object_get_data(G_OBJECT(button), "op");
    const char *state = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    const char *target =
        gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "schedule-root"));
    gboolean create = !strcmp(op, "create"), run = !strcmp(op, "due") || !strcmp(op, "all");
    if (d->busy || d->loading || !g_path_is_absolute(state) ||
        ((run || create) && !g_path_is_absolute(target))) {
        message(d, "Wait for the current job. Choose an absolute schedule path and a mounted "
                   "archive for new checks.");
        return;
    }
    if (!strcmp(op, "back"))
        p->offset -= MIN(p->offset, 100);
    else if (!strcmp(op, "next"))
        p->offset += 100;
    else
        p->offset = 0;
    replace(&p->path, state);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "checks");
    clear_box(box);
    caption(box, "sub", "%s", run ? "Verifying archive…" : "Reading schedule…");
    if (create) {
        const char *days = gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "interval"));
        const char *scope =
            gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "check-scope"));
        request(d, p, checks, "audit-plan", state, target, days, *scope ? scope : NULL, NULL);
    } else if (run)
        request(d, p, checks, "audit-run", state, target, op, NULL);
    else {
        g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
        request(d, p, checks, "audit-status", state, start, "100", NULL);
    }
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
