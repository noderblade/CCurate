#include "ui.h"

/* Keep the exact source identities and destinations that were previewed.
 * A page owns its dialog and the worker only returns to the same live page. */
struct choices {
    struct page *page;
    char **args, *snapshot;
    GtkWidget *window, *body;
    gboolean *skip;
    guint count, first;
    guint64 offset;
};

static void preview_result(struct desk *, struct page *, char **, const char *);

static void free_choices(gpointer data)
{
    struct choices *c = data;
    if (c->window) {
        gtk_window_destroy(GTK_WINDOW(c->window));
        g_object_unref(c->window);
    }
    g_strfreev(c->args);
    g_free(c->snapshot);
    g_free(c->skip);
    g_free(c);
}

static struct choices *captured(struct page *p)
{
    return g_object_get_data(G_OBJECT(p->box), "planning-inputs");
}

void cc_plan_capture(struct page *p, const char **argv)
{
    struct choices *c = g_new0(struct choices, 1);
    c->page = p;
    c->args = g_strdupv((char **)argv);
    c->snapshot = g_strdup(p->desk->snapshot);
    c->count = (g_strv_length(c->args) - 3) / 3;
    c->skip = g_new0(gboolean, c->count);
    g_object_set_data(G_OBJECT(p->box), "plan-choices", NULL);
    g_object_set_data_full(G_OBJECT(p->box), "planning-inputs", c, free_choices);
}

static void dismiss(GtkWidget *button, gpointer data)
{
    (void)button;
    struct choices *c = data;
    gtk_widget_set_visible(c->window, FALSE);
}

static gboolean current_plan(struct choices *c)
{
    struct desk *d = c->page->desk;
    if (!d->busy && !d->loading && !g_strcmp0(c->args[2], d->project) &&
        !g_strcmp0(c->snapshot, d->snapshot)) {
        return TRUE;
    }
    if (c->window) {
        dismiss(NULL, c);
    }
    message(d, "The project changed. Review the selection again.");
    return FALSE;
}

static GtkWidget *dialog(struct choices *c)
{
    if (!c->window) {
        c->window = g_object_ref(gtk_window_new());
        GtkWindow *window = GTK_WINDOW(c->window);
        gtk_window_set_title(window, "Review planned destinations");
        gtk_window_set_transient_for(window, GTK_WINDOW(c->page->desk->window));
        gtk_window_set_modal(window, TRUE);
        gtk_window_set_hide_on_close(window, TRUE);
        gtk_window_set_destroy_with_parent(window, TRUE);
        gtk_window_set_default_size(window, 720, 440);
        c->body = column(NULL, 10);
        gtk_widget_set_margin_start(c->body, 16);
        gtk_widget_set_margin_end(c->body, 16);
        gtk_widget_set_margin_top(c->body, 16);
        gtk_widget_set_margin_bottom(c->body, 16);
        gtk_window_set_child(window, c->body);
        g_object_set_data(G_OBJECT(c->page->box), "plan-choices", c->window);
    }
    clear_box(c->body);
    gtk_window_present(GTK_WINDOW(c->window));
    return c->body;
}

static void run_selection(struct choices *c, gboolean apply)
{
    if (!current_plan(c)) {
        return;
    }
    gboolean eligible = !strcmp(c->args[1], "impact-eligible");
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, c->args[0]);
    g_ptr_array_add(args, apply ? (eligible ? "add-eligible" : "add-mixed")
                                : (eligible ? "preview-eligible" : "preview-mixed"));
    g_ptr_array_add(args, c->args[2]);
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, c->offset);
    if (!apply) {
        g_ptr_array_add(args, offset);
        g_ptr_array_add(args, "100");
    }
    gboolean any = FALSE;
    for (guint i = 0; i < c->count; i++) {
        if (!c->skip[i]) {
            any = TRUE;
            for (guint j = 0; j < 3; j++) {
                g_ptr_array_add(args, c->args[3 + i * 3 + j]);
            }
        }
    }
    if (!any) {
        dismiss(NULL, c);
        message(c->page->desk, "Every request was skipped. The plan is unchanged.");
        return;
    }
    g_ptr_array_add(args, NULL);
    if (apply && c->window) {
        dismiss(NULL, c);
    } else if (!apply) {
        caption(dialog(c), "sub", "Checking all destinations…");
    }
    submit(c->page->desk, c->page, apply ? changed : preview_result, (const char **)args->pdata);
}

static void confirm(GtkWidget *button, gpointer data)
{
    (void)button;
    run_selection(data, TRUE);
}

static void preview_page(GtkWidget *button, gpointer data)
{
    struct choices *c = data;
    int direction = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "direction"));
    c->offset = direction > 0 ? c->offset + 100 : direction < 0 ? c->offset - 100 : 0;
    run_selection(c, FALSE);
}

static void edit_requests(GtkWidget *button, gpointer data);

static void toggle_request(GtkCheckButton *button, gpointer data)
{
    gboolean *skip = data;
    *skip = !gtk_check_button_get_active(button);
}

static void edit_request(GtkEditable *entry, gpointer data)
{
    replace(data, gtk_editable_get_text(entry));
}

static void request_rows(struct choices *c, GtkWidget *box)
{
    GtkWidget *heading = row(box, 8);
    stretch(caption(heading, "small", "REQUESTS    /    %u – %u OF %u", c->first + 1,
                    MIN(c->count, c->first + 50), c->count));
    if (c->first) {
        GtkWidget *b = action(heading, "Previous", "border", G_CALLBACK(edit_requests), c);
        g_object_set_data(G_OBJECT(b), "direction", GINT_TO_POINTER(-1));
    }
    if (c->first + 50 < c->count) {
        GtkWidget *b = action(heading, "Next", "border", G_CALLBACK(edit_requests), c);
        g_object_set_data(G_OBJECT(b), "direction", GINT_TO_POINTER(1));
    }
    for (guint i = c->first; i < MIN(c->count, c->first + 50); i++) {
        char **arg = c->args + 3 + i * 3;
        char **s = lookup(c->page->desk, arg[0]);
        GtkWidget *line = row(box, 6);
        GtkCheckButton *keep = GTK_CHECK_BUTTON(put(line, gtk_check_button_new(), NULL));
        gtk_check_button_set_active(keep, !c->skip[i]);
        gtk_widget_set_tooltip_text(GTK_WIDGET(keep), "Include this request");
        g_signal_connect(keep, "toggled", G_CALLBACK(toggle_request), &c->skip[i]);
        stretch(caption(line, "mono", "%s    /    %s", s ? s[label] : arg[0], arg[1]));
        gboolean utf8 = g_utf8_validate(arg[2], -1, NULL);
        GtkWidget *dest = input(line, "Relative output path", utf8 ? arg[2] : "");
        if (i == c->first) {
            g_object_set_data(G_OBJECT(c->window), "first-request", dest);
        }
        gtk_widget_set_sensitive(dest, utf8);
        if (!utf8) {
            gtk_widget_set_tooltip_text(dest, "This name cannot be edited in UTF-8.");
        }
        g_signal_connect(dest, "changed", G_CALLBACK(edit_request), &arg[2]);
    }
}

static void edit_requests(GtkWidget *button, gpointer data)
{
    struct choices *c = data;
    int direction = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "direction"));
    c->first = direction > 0 ? c->first + 50 : direction < 0 ? c->first - 50 : 0;
    GtkWidget *body = dialog(c);
    caption(body, "strong", "Edit the requested output paths or untick a request to skip it.");
    GtkWidget *box = column(NULL, 6);
    scroll(body, box);
    request_rows(c, box);
    GtkWidget *bar = row(body, 8);
    action(bar, "Check destinations", "primary", G_CALLBACK(preview_page), c);
    action(bar, "Cancel", "border", G_CALLBACK(dismiss), c);
}

static void conflicts(struct choices *c, char **lines, const char *error)
{
    GtkWidget *body = dialog(c);
    caption(body, "strong", "Resolve output conflicts");
    caption(body, "gold", "%s", error);
    caption(
        body, "sub",
        "Change a destination or untick a request below. The entire plan will be checked again.");
    GtkWidget *box = column(NULL, 8);
    scroll(body, box);
    for (; *lines; lines++) {
        g_auto(GStrv) entry = fields(*lines, 9);
        if (!entry || strcmp(entry[0], "conflict")) {
            continue;
        }
        GtkWidget *pair = row(box, 12);
        gtk_box_set_homogeneous(GTK_BOX(pair), TRUE);
        for (int i = 1; i < 9; i += 4) {
            GtkWidget *side = column(pair, 2);
            char **s = lookup(c->page->desk, entry[i + 1]);
            caption(side, "small", "%s    /    %s",
                    !strcmp(entry[i], "planned") ? "IN PLAN" : "NEW",
                    s ? s[label] : "Virtual folder");
            caption(side, "mono", "%s", entry[i + 2]);
            caption(side, "gold", "→   /%s", entry[i + 3]);
        }
    }
    c->first = 0;
    request_rows(c, box);
    GtkWidget *bar = row(body, 8);
    action(bar, "Check destinations", "primary", G_CALLBACK(preview_page), c);
    action(bar, "Cancel", "border", G_CALLBACK(dismiss), c);
}

static void existing_action(GtkWidget *button, gpointer data)
{
    struct choices *c = data;
    struct page *p = c->page;
    if (!current_plan(c)) {
        return;
    }
    const char *path = g_object_get_data(G_OBJECT(button), "dest");
    const char *dest = g_object_get_data(G_OBJECT(button), "requested");
    if (dest && !g_object_get_data(G_OBJECT(button), "confirm")) {
        gtk_button_set_label(GTK_BUTTON(button), "Confirm move only");
        g_object_set_data(G_OBJECT(button), "confirm", GINT_TO_POINTER(1));
        return;
    }
    dismiss(NULL, c);
    if (dest) {
        request(p->desk, NULL, changed, "move", p->desk->project, path, dest, NULL);
    } else if (g_object_get_data(G_OBJECT(button), "originals")) {
        inspect_originals(button, p);
    } else {
        g_autofree char *folder = g_path_get_dirname(path);
        struct page *tab = show(p->desk, output, NULL, side_group);
        replace(&tab->path, !strcmp(folder, ".") ? "" : folder);
        tab->offset = 0;
        tab->output_details = FALSE;
        g_object_set_data_full(G_OBJECT(tab->box), "reveal-placement", g_strdup(path), g_free);
        render(tab);
    }
}

static void notice_rows(struct choices *c, GtkWidget *box, char **lines)
{
    for (; *lines; lines++) {
        g_auto(GStrv) entry = fields(*lines, 5);
        if (!entry || (strcmp(entry[0], "repeat") && strcmp(entry[0], "omitted"))) {
            continue;
        }
        char **s = lookup(c->page->desk, entry[1]);
        caption(box, "strong", "%s    /    %s", s ? s[label] : entry[1], entry[2]);
        caption(box, "mono", "Requested    /%s", entry[3]);
        if (!strcmp(entry[0], "omitted")) {
            caption(box, "gold", "Omitted    /    %s", entry[4]);
            continue;
        }
        if (g_strcmp0(entry[5], "planned")) {
            caption(box, "link", "Identical content in this batch    /%s", entry[4]);
            continue;
        }
        caption(box, "mint", "Already in the plan    /%s", entry[4]);
        GtkWidget *line = row(box, 6);
        GtkWidget *reveal =
            action(line, "Reveal in plan", "border", G_CALLBACK(existing_action), c);
        g_object_set_data_full(G_OBJECT(reveal), "dest", g_strdup(entry[4]), g_free);
        GtkWidget *prefer =
            action(line, "Review originals", "border", G_CALLBACK(existing_action), c);
        g_object_set_data_full(G_OBJECT(prefer), "dest", g_strdup(entry[4]), g_free);
        g_object_set_data(G_OBJECT(prefer), "originals", GINT_TO_POINTER(1));
        if (strcmp(entry[3], entry[4])) {
            GtkWidget *move =
                action(line, "Move to requested path", "border", G_CALLBACK(existing_action), c);
            g_object_set_data_full(G_OBJECT(move), "dest", g_strdup(entry[4]), g_free);
            g_object_set_data_full(G_OBJECT(move), "requested", g_strdup(entry[3]), g_free);
            gtk_widget_set_tooltip_text(
                move, "Move this placement only. Its size and original stay the same.");
        }
    }
}

static void preview_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    struct choices *c = captured(p);
    if (!c || (c->window && !gtk_widget_get_visible(c->window)) || !current_plan(c)) {
        return;
    }
    if (error) {
        conflicts(c, lines, error);
        return;
    }
    g_auto(GStrv) impact = lines[0] ? fields(lines[0], 5) : NULL;
    g_auto(GStrv) skipped = impact && lines[1] ? fields(lines[1], 2) : NULL;
    g_auto(GStrv) summary = skipped && lines[2] ? fields(lines[2], 6) : NULL;
    if (!summary || strcmp(impact[0], "impact") || strcmp(summary[0], "summary")) {
        message(d, "No preview was returned. Review your selection again.");
        return;
    }
    GtkWidget *body = dialog(c);
    gboolean added = strcmp(impact[1], "0");
    guint64 n = g_ascii_strtoull(impact[3], NULL, 10) + g_ascii_strtoull(skipped[1], NULL, 10);
    guint64 total = g_ascii_strtoull(impact[4], NULL, 10);
    guint64 extra = g_ascii_strtoull(impact[2], NULL, 10);
    caption(body, "strong", "%s additions    /    %s repeats    /    %s omitted", impact[1],
            impact[3], skipped[1]);
    caption(body, "mono", "Plan    %" G_GUINT64_FORMAT " → %s bytes    /    +%s bytes",
            total - extra, impact[4], impact[2]);
    caption(body, "sub",
            "%s logical    /    %s distinct    /    %s already planned    /    %s empty files    / "
            "   %s folders",
            summary[1], summary[2], summary[5], summary[3], summary[4]);
    if (d->approved) {
        caption(body, "gold", "Any change to this plan will require a new approval.");
    }
    GtkWidget *box = column(NULL, 8);
    scroll(body, box);
    for (guint i = 0; i < c->count && i < 50; i++) {
        if (!c->skip[i]) {
            caption(box, "mono", "%s   →   /%s", c->args[i * 3 + 4], c->args[i * 3 + 5]);
        }
    }
    if (c->count > 50) {
        caption(box, "sub", "First 50 requests shown. Open Edit requests to review all paths.");
    }
    if (n) {
        caption(box, "small",
                "REPEATS AND OMISSIONS    /    %" G_GUINT64_FORMAT " – %" G_GUINT64_FORMAT
                " OF %" G_GUINT64_FORMAT,
                c->offset + 1, MIN(n, c->offset + 100), n);
        notice_rows(c, box, lines + 3);
    }
    GtkWidget *bar = row(body, 8);
    if (c->offset) {
        GtkWidget *b = action(bar, "Previous", "border", G_CALLBACK(preview_page), c);
        g_object_set_data(G_OBJECT(b), "direction", GINT_TO_POINTER(-1));
    }
    if (n > c->offset + 100) {
        GtkWidget *b = action(bar, "Next", "border", G_CALLBACK(preview_page), c);
        g_object_set_data(G_OBJECT(b), "direction", GINT_TO_POINTER(1));
    }
    action(bar, "Edit requests", "border", G_CALLBACK(edit_requests), c);
    if (added) {
        action(bar, "Add and keep existing paths", "primary", G_CALLBACK(confirm), c);
    }
    action(bar, added ? "Cancel" : "Keep existing paths", "border", G_CALLBACK(dismiss), c);
}

static void open_choices(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct choices *c = captured(p);
    if (c && p->impact_valid) {
        preview_page(button, c);
    }
}

void cc_plan_notices(GtkWidget *parent, struct page *p)
{
    struct choices *c = captured(p);
    if (c && p->impact_valid) {
        action(parent, "Review choices", "border", G_CALLBACK(open_choices), p);
    }
}

gboolean cc_plan_choices(struct page *p, char **lines, const char *error)
{
    struct choices *c = captured(p);
    if (!c || !error || !lines[0] || !g_str_has_prefix(lines[0], "conflict\t")) {
        return FALSE;
    }
    if (p->summary) {
        gtk_label_set_text(GTK_LABEL(p->summary), "Output conflicts. Review the destinations.");
    }
    if (current_plan(c)) {
        conflicts(c, lines, error);
    }
    return TRUE;
}

static void single_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    struct choices *c = captured(p);
    if (!c || !current_plan(c)) {
        return;
    }
    if (error) {
        if (!cc_plan_choices(p, lines, error)) {
            message(d, error);
        }
        return;
    }
    g_auto(GStrv) impact = lines[0] ? fields(lines[0], 5) : NULL;
    if (impact && !strcmp(impact[0], "impact") && !strcmp(impact[3], "0") && lines[1] &&
        !strcmp(lines[1], "skipped\t0")) {
        run_selection(c, TRUE);
        return;
    }
    preview_result(d, p, lines, NULL);
}

void cc_plan_single(struct page *p, const char *id, const char *path, const char *dest)
{
    struct desk *d = p->desk;
    if (d->busy || d->loading) {
        message(d, "Wait for pending project changes before adding a selection.");
        return;
    }
    const char *args[] = {d->cli, "impact-mixed", d->project, id, path, dest, NULL};
    cc_plan_capture(p, args);
    submit(d, p, single_result, args);
}
