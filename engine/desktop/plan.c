#include "ui.h"
#include <signal.h>

static void report(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    caption(box, "mint", "Completed");
    for (int i = 0; lines[i] && i < 1004; i++) {
        g_auto(GStrv) entry = fields(lines[i], 1);
        if (!entry)
            continue;
        size_t n = g_strv_length(entry);
        if (n == 10 && !strcmp(entry[0], "donor")) {
            char **s = lookup(d, entry[1]);
            g_autofree char *bytes = size_text(entry[9]);
            caption(box, "strong", "%s    %s    /    %s    /    %s additional files (%s)",
                    atoi(entry[7]) ? entry[7] : "Optional", s ? s[label] : entry[1],
                    atoi(entry[2]) ? "Bound" : "Offline", entry[8], bytes);
        } else if (n == 6 && !strcmp(entry[0], "example")) {
            char **s = lookup(d, entry[4]);
            g_autofree char *bytes = size_text(entry[3]);
            g_autofree char *name = g_utf8_make_valid(entry[5], -1);
            caption(box, "mono", "%s    %s    %s    /    %s", entry[1], bytes,
                    s ? s[label] : entry[4], name);
        } else if (n == 3 && !strcmp(entry[0], "unverified")) {
            caption(box, "gold",
                    "Unverified files    %s on removed sources    /    %s on remaining sources",
                    entry[1], entry[2]);
        } else if (n == 2 && !strcmp(entry[0], "archive")) {
            caption(box, "sub",
                    "Archive coverage unknown. Planned files still require verification.");
        } else if (n == 3 && strcmp(entry[0], "review")) {
            g_autofree char *bytes = size_text(entry[2]);
            const char *name = entry[0];
            if (!strcmp(name, "lost"))
                name = "No remaining source";
            if (!strcmp(name, "lost-after-plan"))
                name = "Still at risk after a successful copy";
            if (!strcmp(name, "planned-lost"))
                name = "At risk and already planned";
            if (!strcmp(name, "reduced"))
                name = "Fewer sources remaining";
            caption(box, "strong", "%s    /    %s files    /    %s", name, entry[1], bytes);
        } else {
            g_autofree char *line = g_strjoinv("    /    ", entry);
            g_autofree char *safe = g_utf8_make_valid(line, -1);
            caption(box, "mono", "%s", safe);
        }
    }
}

#ifdef G_OS_UNIX
static void export_clicked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "file");
    const char *format = g_object_get_data(G_OBJECT(button), "format");
    export_report(p->desk, gtk_editable_get_text(entry),
                  gtk_editable_get_text(GTK_EDITABLE(p->entry)), format);
}
#endif

static void restore_now(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *from = g_object_get_data(G_OBJECT(button), "archive");
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *to = g_object_get_data(G_OBJECT(button), "to");
    const char *subtree = g_object_get_data(G_OBJECT(button), "subtree");
    if (strcmp(subtree, gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "subtree"))) ||
        strcmp(from, gtk_editable_get_text(GTK_EDITABLE(p->entry))) ||
        strcmp(id, gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "source"))) ||
        strcmp(to, gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "to")))) {
        message(d, "Paths changed. Check the restore location again.");
        return;
    }
    request(d, NULL, changed, "restore", from, id, to, *subtree ? subtree : NULL, NULL);
}

static void restore_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    report(d, p, lines, error);
    if (error)
        return;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    const char *from = g_object_get_data(G_OBJECT(p->box), "archive-checked");
    const char *id = g_object_get_data(G_OBJECT(p->box), "source-checked");
    const char *to = g_object_get_data(G_OBJECT(p->box), "to-checked");
    const char *subtree = g_object_get_data(G_OBJECT(p->box), "subtree-checked");
    caption(box, "gold", "Restore %s / %s to %s?", id, *subtree ? subtree : "all recorded paths",
            to);
    GtkWidget *button = action(box, "Write original paths", "primary", G_CALLBACK(restore_now), p);
    g_object_set_data_full(G_OBJECT(button), "subtree", g_strdup(subtree), g_free);
    g_object_set_data_full(G_OBJECT(button), "archive", g_strdup(from), g_free);
    g_object_set_data_full(G_OBJECT(button), "source", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(button), "to", g_strdup(to), g_free);
}

static void restore_check(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    const char *from = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    const char *id = gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "source"));
    const char *to = gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "to"));
    if (!g_path_is_absolute(from) || !g_path_is_absolute(to) || !g_uuid_string_is_valid(id)) {
        message(p->desk, "Select both locations and enter a valid source UUID");
        return;
    }
    g_object_set_data_full(G_OBJECT(p->box), "archive-checked", g_strdup(from), g_free);
    g_object_set_data_full(G_OBJECT(p->box), "source-checked", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(p->box), "to-checked", g_strdup(to), g_free);
    const char *subtree = gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "subtree"));
    g_object_set_data_full(G_OBJECT(p->box), "subtree-checked", g_strdup(subtree), g_free);
    request(p->desk, p, restore_ready, "restore-check", from, id, to, *subtree ? subtree : NULL,
            NULL);
}

static void analyze_confirmed(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *scope = g_object_get_data(G_OBJECT(button), "scope");
    const char *id = g_object_get_data(G_OBJECT(button), "uuid");
    const char *op = g_object_get_data(G_OBJECT(button), "verb");
    if (strcmp(scope, gtk_editable_get_text(GTK_EDITABLE(p->entry)))) {
        message(p->desk, "Scope changed. Review it again before starting.");
        return;
    }
    request(p->desk, p, report, op, p->desk->project, id, scope, NULL);
}

static void scope_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    if (error) {
        report(d, p, lines, error);
        return;
    }
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    g_auto(GStrv) result = fields(lines[0], 5);
    if (!result)
        return;
    const char *scope = g_object_get_data(G_OBJECT(p->box), "scope");
    const char *id = g_object_get_data(G_OBJECT(p->box), "uuid");
    const char *op = g_object_get_data(G_OBJECT(p->box), "verb");
    char **s = lookup(d, id);
    if (!s)
        return;
    g_autofree char *bytes = size_text(result[2]);
    caption(box, "strong", "%s    /    %s    /    %s files    /    %s", s[label],
            *scope ? scope : "Entire source", result[1], bytes);
    caption(box, "sub", "%s unverified files. %s", result[3],
            atoi(result[4]) ? "Live file reads required."
                            : "Source offline. File contents unavailable.");
    bool images = !strcmp(op, "similarity");
    caption(box, "sub", "%s",
            images ? "Compare thumbnails, first video frames and PDF covers. Unsupported inputs "
                     "are skipped."
                   : "Check timestamps and file signatures against names. Unavailable inputs are "
                     "reported.");
    if (!atoi(result[1]) || (images && !atoi(result[4])))
        return;
    GtkWidget *start = action(box, images ? "Run similarity" : "Run metadata quality", "primary",
                              G_CALLBACK(analyze_confirmed), p);
    g_object_set_data_full(G_OBJECT(start), "uuid", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(start), "scope", g_strdup(scope), g_free);
    g_object_set_data_full(G_OBJECT(start), "verb", g_strdup(op), g_free);
}

static void simulate(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkWidget *checks = g_object_get_data(G_OBJECT(button), "checks");
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, checks ? "exposure" : "donors");
    g_ptr_array_add(args, d->project);
    if (checks) {
        for (GtkWidget *w = gtk_widget_get_first_child(checks); w;
             w = gtk_widget_get_next_sibling(w))
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(w)))
                g_ptr_array_add(args, g_object_get_data(G_OBJECT(w), "uuid"));
        if (args->len == 3) {
            message(d, "Select the sources to simulate losing.");
            return;
        }
    }
    g_ptr_array_add(args, NULL);
    submit(d, p, report, (const char **)args->pdata);
}

static void run(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *cmd = g_object_get_data(G_OBJECT(button), "command");
    if (d->busy) {
        message(d, "Wait until the current operation finishes");
        return;
    }
    if (p->type == analysis) {
        const char *id = g_object_get_data(G_OBJECT(button), "source");
        const char *scope = gtk_editable_get_text(GTK_EDITABLE(p->entry));
        g_object_set_data_full(G_OBJECT(p->box), "uuid", g_strdup(id), g_free);
        g_object_set_data_full(G_OBJECT(p->box), "scope", g_strdup(scope), g_free);
        g_object_set_data_full(G_OBJECT(p->box), "verb", g_strdup(cmd), g_free);
        request(d, p, scope_ready, "scope", d->project, id, scope, NULL);
    } else if (p->type == archive) {
        const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
        const char *scope =
            gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "audit-scope"));
        if (*path)
            request(d, p, report, cmd, path, !strcmp(cmd, "audit") && *scope ? scope : NULL, NULL);
    } else if (p->type == output) {
        if (!strcmp(cmd, "approve") || !strcmp(cmd, "undo") || !strcmp(cmd, "redo")) {
            request(d, NULL, changed, cmd, d->project, NULL);
        } else {
            const char *old = g_object_get_data(G_OBJECT(button), "old");
            GtkEditable *entry = g_object_get_data(G_OBJECT(button), "new");
            request(d, NULL, changed, cmd, d->project, old,
                    entry ? gtk_editable_get_text(entry) : NULL, NULL);
        }
    }
}

static GtkWidget *command(GtkWidget *box, struct page *p, const char *name, const char *cmd)
{
    GtkWidget *button = action(box, name, "border", G_CALLBACK(run), p);
    g_object_set_data(G_OBJECT(button), "command", (gpointer)cmd);
    return button;
}

static void page_plan(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (g_object_get_data(G_OBJECT(button), "next"))
        p->offset += 100;
    else
        p->offset -= MIN(p->offset, 100);
    render(p);
}

static void plan_rows(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = p->content;
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    for (char **item = lines; *item; item++) {
        g_auto(GStrv) entry = fields(*item, 6);
        if (!entry || strcmp(entry[0], "item"))
            continue;
        char **s = lookup(d, entry[3]);
        g_autofree char *bytes = size_text(entry[2]);
        GtkWidget *group = column(box, 5);
        gtk_widget_add_css_class(group, "card");
        GtkWidget *facts = row(group, 10);
        caption(facts, "small", "%s    ·    %s original paths", bytes, entry[5]);
        if (g_strv_length(entry) >= 11) {
            const char *state = entry[6];
            if (!strcmp(state, "alternate"))
                caption(facts, "mint", "Alternate available    /    %s", entry[10]);
            else if (!strcmp(state, "selected"))
                caption(facts, "mint", "Source available    /    %s", entry[10]);
            else if (!strcmp(state, "offline"))
                caption(facts, "gold", "Offline    /    Connect %s", entry[10]);
            else if (!strcmp(state, "review"))
                caption(facts, "gold", "No approved source matches. Review this item.");
            else if (!strcmp(state, "missing"))
                caption(facts, "gold", "Locate missing catalog");
            else
                caption(facts, "sub", "Approved folder");
            caption(group, "sub", "Approved    /    %s    /    %s    ·    Mode %s", entry[7],
                    entry[4], entry[8]);
        } else {
            caption(group, "sub", "%s    /    %s", s ? s[label] : entry[3], entry[4]);
        }
        GtkWidget *line = row(group, 6);
        g_autofree char *display = g_utf8_make_valid(entry[1], -1);
        GtkWidget *edit = input(line, "Destination", display);
        GtkWidget *move = command(line, p, "Move", "move");
        g_object_set_data(G_OBJECT(move), "new", edit);
        g_object_set_data_full(G_OBJECT(move), "old", g_strdup(entry[1]), g_free);
        GtkWidget *remove = command(line, p, "Remove", "remove");
        g_object_set_data_full(G_OBJECT(remove), "old", g_strdup(entry[1]), g_free);
    }
    GtkWidget *line = row(box, 6);
    if (p->offset)
        action(line, "Previous", "border", G_CALLBACK(page_plan), p);
    if (p->offset + 100 < d->placements) {
        GtkWidget *next = action(line, "Next", "border", G_CALLBACK(page_plan), p);
        g_object_set_data(G_OBJECT(next), "next", GINT_TO_POINTER(1));
    }
}

static void pin_path(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (g_path_is_absolute(path) || strstr(path, "..")) {
        message(p->desk, "Use a relative folder inside the virtual output");
        return;
    }
    replace(&p->desk->dest, path);
    message(p->desk, "Folder pinned for subsequent selections");
}

static void execute(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (d->busy) {
        message(d, "Wait for the current job before copying.");
        return;
    }
    if (strcmp(path, d->target)) {
        message(d, "Check the selected target again before starting");
        return;
    }
    gtk_widget_set_sensitive(button, FALSE);
    request(d, p, changed, "execute", d->project, path, NULL);
}

static void cancel_review(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    message(p->desk, "Destination released. Check the target again before copying.");
}

static void checked(struct desk *d, struct page *p, char **lines, const char *error)
{
    report(d, p, lines, error);
    if (!error) {
        GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
        caption(box, "strong", "Write the approved plan to %s?", d->target);
        caption(box, "sub", "The checked folder stays open. Release it before unmounting.");
        GtkWidget *buttons = row(box, 6);
        action(buttons, "Start or resume copy", "primary", G_CALLBACK(execute), p);
        action(buttons, "Release target", "border", G_CALLBACK(cancel_review), p);
    }
}

static void preflight(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    (void)button;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!g_path_is_absolute(path)) {
        message(d, "Select an absolute path for the target");
        return;
    }
    if (d->busy) {
        message(d, "Wait for the current job before checking a destination.");
        return;
    }
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    replace(&d->target, path);
    request(d, p, checked, "preflight", d->project, d->target, NULL);
}

static void pause_job(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    (void)button;
    if (!d->writer)
        return;
#ifdef G_OS_UNIX
    stop_writer(d);
    message(d, "Stop requested. Waiting for the worker to finish safely.");
#endif
}

static void refresh(GtkWidget *button, gpointer data)
{
    (void)button;
    update_project(data);
}

void transfer(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *box = p->content;
    g_autofree char *bytes = g_format_size_full(d->planned, G_FORMAT_SIZE_IEC_UNITS);
    if (p->type == analysis) {
        caption(p->header, "strong", "Analysis    /    Manual only");
        caption(box, "title", "Review indexed files");
        caption(box, "sub", "Choose a source and run one check. Results never merge files.");
        p->entry = input(box, "Optional relative folder", "");
        for (guint i = 0; i < d->sources->len; i++) {
            char **s = g_ptr_array_index(d->sources, i);
            GtkWidget *line = row(box, 8);
            stretch(caption(line, "strong", "%s", s[label]));
            GtkWidget *similar = command(line, p, "Review similarity scope", "similarity");
            GtkWidget *quality = command(line, p, "Review metadata scope", "quality");
            g_object_set_data_full(G_OBJECT(similar), "source", g_strdup(s[uuid]), g_free);
            g_object_set_data_full(G_OBJECT(quality), "source", g_strdup(s[uuid]), g_free);
        }
        action(p->header, "Stop analysis", "border", G_CALLBACK(pause_job), d);
        caption(box, "small", "SIMULATE SOURCE LOSS    /    READ ONLY");
        GtkWidget *checks = column(box, 4);
        for (guint i = 0; i < d->sources->len; ++i) {
            char **s = g_ptr_array_index(d->sources, i);
            GtkWidget *w = put(checks, gtk_check_button_new_with_label(s[label]), NULL);
            g_object_set_data_full(G_OBJECT(w), "uuid", g_strdup(s[uuid]), g_free);
        }
        GtkWidget *choices = row(box, 6);
        GtkWidget *simulate_btn =
            action(choices, "Simulate loss of selected sources", "border", G_CALLBACK(simulate), p);
        g_object_set_data(G_OBJECT(simulate_btn), "checks", checks);
        action(choices, "Suggest source order", "border", G_CALLBACK(simulate), p);
    } else if (p->type == output) {
        stretch(caption(p->header, "gold", "VIRTUAL OUTPUT"));
        link_view(p->header, d, jobs, NULL, "Copy jobs", "link");
        caption(box, "title", "%s", d->name);
        caption(box, "sub", "%" G_GUINT64_FORMAT " planned    /    %s    /    %s", d->placements,
                bytes, d->approved ? "Approved" : "Draft");
        GtkWidget *line = row(box, 6);
        p->entry = input(line, "Relative folder for F5", d->dest);
        action(line, "Pin folder", "border", G_CALLBACK(pin_path), p);
        command(line, p, "Undo", "undo");
        command(line, p, "Redo", "redo");
        if (!d->placements)
            caption(box, "sub", "Choose source files and use F5 to add them.");
        else {
            if (d->unavailable)
                caption(box, "gold", "Locate missing catalogs before approval.");
            if (!d->approved)
                command(box, p, "Validate and approve plan", "approve");
            g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
            request(d, p, plan_rows, "plan-details", d->project, offset, "100", NULL);
        }
        return;
    } else if (p->type == archive) {
        caption(p->header, "strong", "Archive");
        caption(box, "title", "Inspect a physical destination");
        GtkWidget *line = row(box, 6);
        p->entry = input(line, "Archive root", d->target);
        choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        command(box, p, "Verify archive database", "archive-verify");
        GtkWidget *limit = input(box, "Optional archive-relative path for payload audit", NULL);
        g_object_set_data(G_OBJECT(p->box), "audit-scope", limit);
        command(box, p, "Audit copied files", "audit");
#ifdef G_OS_UNIX
        caption(box, "small", "EXPORT PROVENANCE    /    NEW FILE ONLY");
        line = row(box, 6);
        GtkWidget *file = input(line, "Report outside the archive", NULL);
        choose(line, file, GTK_FILE_CHOOSER_ACTION_SAVE);
        const char *formats[] = {"csv", "html", "jsonl"};
        for (guint i = 0; i < G_N_ELEMENTS(formats); i++) {
            g_autofree char *title = g_strdup_printf("Export %s", formats[i]);
            GtkWidget *btn = action(line, title, "border", G_CALLBACK(export_clicked), p);
            g_object_set_data(G_OBJECT(btn), "file", file);
            g_object_set_data(G_OBJECT(btn), "format", (gpointer)formats[i]);
        }
#endif
        caption(box, "small", "RESTORE ONE SOURCE    /    SEPARATE WORKING FOLDER");
        GtkWidget *source = input(box, "Source UUID from the report or Scan tab", NULL);
        GtkWidget *subtree = input(box, "Optional original path or subtree to restore", NULL);
        g_object_set_data(G_OBJECT(p->box), "subtree", subtree);
        line = row(box, 6);
        GtkWidget *to = input(line, "Restore folder", NULL);
        choose(line, to, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        g_object_set_data(G_OBJECT(p->box), "source", source);
        g_object_set_data(G_OBJECT(p->box), "to", to);
        action(line, "Check restore", "border", G_CALLBACK(restore_check), p);
    } else {
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
        stretch(caption(p->header, "strong", "Copy jobs    /    %s",
                        d->approved ? "Approved" : "Draft"));
        action(p->header, "Refresh sources", "link", G_CALLBACK(refresh), d);
#ifdef G_OS_UNIX
        action(p->header, "Request stop", "border", G_CALLBACK(pause_job), d);
#endif
        caption(box, "title", "%s planned", bytes);
        if (d->approved) {
            GtkWidget *line = row(box, 6);
            p->entry = input(line, "Physical destination root", d->target);
            choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
            action(line, "Check target", "primary", G_CALLBACK(preflight), p);
        } else {
            link_view(box, d, output, NULL, "Review and approve the virtual output", "link");
        }
        caption(box, "sub",
                "If a source is missing, reconnect it, refresh sources and check again.");
        caption(box, "small", "ACTIVITY    /    THIS SESSION");
        GtkWidget *log = caption(box, "mono", "%s", d->log->str);
        gtk_label_set_selectable(GTK_LABEL(log), TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(log), PANGO_ELLIPSIZE_NONE);
        gtk_label_set_wrap(GTK_LABEL(log), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(log), 85);
    }
    g_object_set_data(G_OBJECT(p->box), "report", column(box, 6));
}

static void filter(GtkEditable *entry, gpointer data)
{
    GtkWidget *box = data;
    g_autofree char *query = g_utf8_casefold(gtk_editable_get_text(entry), -1);
    for (GtkWidget *w = gtk_widget_get_first_child(box); w; w = gtk_widget_get_next_sibling(w)) {
        if (!GTK_IS_BUTTON(w))
            continue;
        g_autofree char *title = g_utf8_casefold(gtk_button_get_label(GTK_BUTTON(w)), -1);
        gtk_widget_set_visible(w, strstr(title, query) != NULL);
    }
}

void hotkeys(struct page *p)
{
    struct desk *d = p->desk;
    caption(p->header, "strong", "Actions    /    %s", d->name);
    GtkWidget *entry = input(p->content, "Find an action", NULL);
    caption(p->content, "sub",
            "Ctrl+M    Move tab      Ctrl+W    Close tab      Ctrl+S    Save layout");
    caption(p->content, "sub",
            "Files    /    Filter this folder      Ctrl+T    Modified or created");
    caption(p->content, "sub",
            "Ctrl+Shift+S    Reverse folder order      *    Incomplete metadata");
    GtkWidget *box = column(p->content, 4);
    link_view(box, d, overview, NULL, "Overview    /    Ctrl+B", NULL);
    link_view(box, d, search, NULL, "Find files    /    Ctrl+K", NULL);
    link_view(box, d, add_source, NULL, "Add source or attach catalog", NULL);
    link_view(box, d, compare, NULL, "Compare sources", NULL);
    link_view(box, d, output, NULL, "Virtual output    /    F5 adds the selection", NULL);
    link_view(box, d, jobs, NULL, "Copy jobs and activity    /    Ctrl+L", NULL);
    link_view(box, d, analysis, NULL, "Similarity and metadata quality", NULL);
    link_view(box, d, archive, NULL, "Audit archive", NULL);
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        g_autofree char *name = g_strdup_printf("Files    /    %s", s[label]);
        link_view(box, d, files, s[uuid], name, "link");
    }
    g_signal_connect(entry, "changed", G_CALLBACK(filter), box);
    gtk_widget_grab_focus(entry);
}
