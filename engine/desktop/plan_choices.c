#include "row_window.h"
#include "ccurate/review_reply.h"
#include "ui.h"
#include <inttypes.h>

/* Keep the exact source identities and destinations that were previewed.
 * A page owns its dialog and the worker only returns to the same live page. */
struct choices {
    struct page *page;
    char **args, *snapshot;
    char **originals;
    GtkWidget *window, *body, *notices;
    gboolean *skip;
    guint count;
    GArray *included;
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
    for (guint i = 0; i < c->count; ++i)
        g_free(c->originals[i]);
    g_free(c->originals);
    g_free(c->snapshot);
    g_free(c->skip);
    g_clear_pointer(&c->included, g_array_unref);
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
    c->originals = g_new0(char *, c->count);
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
    c->notices = NULL;
    g_object_set_data(G_OBJECT(c->window), "first-request", NULL);
    g_clear_pointer(&c->included, g_array_unref);
    clear_box(c->body);
    gtk_window_present(GTK_WINDOW(c->window));
    return c->body;
}

static void run_selection(struct choices *c, gboolean apply, GtkWidget *list, guint64 first)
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
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, first);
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
    } else if (!apply && !list) {
        caption(dialog(c), "sub", "Checking all destinations…");
    }
    submit(c->page->desk, c->page, apply ? changed : preview_result, (const char **)args->pdata);
}

static void confirm(GtkWidget *button, gpointer data)
{
    (void)button;
    run_selection(data, TRUE, NULL, 0);
}

static void preview_page(GtkWidget *button, gpointer data)
{
    struct choices *c = data;
    (void)button;
    run_selection(c, FALSE, NULL, 0);
}

static void edit_requests(GtkWidget *button, gpointer data);

static void toggle_request(GtkCheckButton *button, gpointer data)
{
    gboolean *skip = data;
    *skip = !gtk_check_button_get_active(button);
}

static void edit_request(GtkEditable *entry, gpointer data)
{
    const char *text = gtk_editable_get_text(entry);
    const char *original = g_object_get_data(G_OBJECT(entry), "original-path");
    replace(data, original && !*text ? original : text);
}

static void more_notices(struct page *p, GtkWidget *list, guint64 first)
{
    struct choices *c = captured(p);
    if (c)
        run_selection(c, FALSE, list, first);
}

static void more_requests(struct page *p, GtkWidget *list, guint64 first);

static void request_rows(struct choices *c, GtkWidget *parent, GtkWidget *list, guint first)
{
    if (!list)
        caption(parent, "small", "REQUESTS    /    %u", c->count);
    GtkWidget *box = column(NULL, 8);
    guint n = MIN(c->count - first, 50);
    for (guint i = first; i < first + n; i++) {
        char **arg = c->args + 3 + i * 3;
        char **s = lookup(c->page->desk, arg[0]);
        GtkWidget *line = row(box, 6);
        GtkCheckButton *keep = GTK_CHECK_BUTTON(put(line, gtk_check_button_new(), NULL));
        gtk_check_button_set_active(keep, !c->skip[i]);
        gtk_widget_set_tooltip_text(GTK_WIDGET(keep), "Include this request");
        g_signal_connect(keep, "toggled", G_CALLBACK(toggle_request), &c->skip[i]);
        g_autofree char *path = cc_display_path(arg[1]);
        stretch(caption(line, "mono", "%s    /    %s", s ? s[label] : arg[0], path));
        /* An escaped name is a label, never editable text. Keep its exact bytes
         * across scrolling, retries and edits until a replacement is supplied. */
        const char *initial = c->originals[i] ? c->originals[i] : arg[2];
        g_autofree char *shown = cc_display_path(initial);
        gboolean escaped = strcmp(shown, initial) != 0;
        GtkWidget *target = escaped ? column(line, 4) : line;
        if (escaped) {
            if (!c->originals[i])
                c->originals[i] = g_strdup(initial);
            caption(target, "mono", "Blank keeps    /%s", shown);
        }
        GtkWidget *dest = input(target, escaped ? "New UTF-8 output path" : "Relative output path",
                                escaped && !strcmp(arg[2], initial) ? "" : arg[2]);
        if (escaped)
            g_object_set_data(G_OBJECT(dest), "original-path", c->originals[i]);
        if (!i) {
            g_object_set_data(G_OBJECT(c->window), "first-request", dest);
        }
        g_signal_connect(dest, "changed", G_CALLBACK(edit_request), &arg[2]);
    }
    if (list)
        cc_rows_update(list, box, first, n);
    else
        cc_rows_aux(c->page, parent, box, c->count, 0, n, more_requests);
}

static void more_requests(struct page *p, GtkWidget *list, guint64 first)
{
    request_rows(captured(p), NULL, list, first);
}

static void edit_requests(GtkWidget *button, gpointer data)
{
    struct choices *c = data;
    (void)button;
    GtkWidget *body = dialog(c);
    caption(body, "strong", "Edit the requested output paths or untick a request to skip it.");
    GtkWidget *box = column(NULL, 6);
    cc_file_scroll(scroll(body, box));
    request_rows(c, box, NULL, 0);
    GtkWidget *bar = row(body, 8);
    action(bar, "Check destinations", "primary", G_CALLBACK(preview_page), c);
    action(bar, "Cancel", "border", G_CALLBACK(dismiss), c);
}

static void conflicts(struct choices *c, const struct cc_review_reply *reply, const char *error)
{
    GtkWidget *body = dialog(c);
    caption(body, "strong", "Resolve output conflicts");
    g_autofree char *message_text = cc_display_path(error);
    caption(body, "gold", "%s", message_text);
    caption(
        body, "sub",
        "Change a destination or untick a request below. The entire plan will be checked again.");
    GtkWidget *box = column(NULL, 8);
    cc_file_scroll(scroll(body, box));
    size_t pairs = reply && reply->kind == CC_REVIEW_CONFLICTS ? reply->impact.collisions : 0;
    for (size_t j = 0; j < pairs; ++j) {
        GtkWidget *pair = row(box, 12);
        gtk_box_set_homogeneous(GTK_BOX(pair), TRUE);
        for (int i = 0; i < 2; ++i) {
            const struct cc_review_side *entry = &reply->impact.conflicts[j].side[i];
            GtkWidget *side = column(pair, 2);
            char **s = lookup(c->page->desk, entry->uuid);
            g_autofree char *path = cc_display_path(entry->path);
            g_autofree char *dest = cc_display_path(entry->dest);
            caption(side, "small", "%s    /    %s",
                    entry->planned ? "IN PLAN" : "NEW", s ? s[label] : "Virtual folder");
            caption(side, "mono", "%s", path);
            caption(side, "gold", "→   /%s", dest);
        }
    }
    request_rows(c, box, NULL, 0);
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

static void notice_rows(struct choices *c, guint64 total, const struct cc_batch_impact *impact)
{
    GtkWidget *batch = column(NULL, 8);
    for (size_t i = 0; i < impact->length; ++i) {
        const struct cc_review_notice *entry = impact->notices + i;
        char **s = lookup(c->page->desk, entry->uuid);
        GtkWidget *box = column(batch, 5);
        g_autofree char *path = cc_display_path(entry->path);
        g_autofree char *requested = cc_display_path(entry->requested);
        caption(box, "strong", "%s    /    %s", s ? s[label] : entry->uuid, path);
        caption(box, "mono", "Requested    /%s", requested);
        if (!entry->existing) {
            caption(box, "gold", "Omitted    /    %s", entry->reason);
            continue;
        }
        g_autofree char *existing = cc_display_path(entry->existing);
        if (!entry->planned) {
            caption(box, "link", "Identical content in this batch    /%s", existing);
            continue;
        }
        caption(box, "mint", "Already in the plan    /%s", existing);
        GtkWidget *line = row(box, 6);
        GtkWidget *reveal =
            action(line, "Reveal in plan", "border", G_CALLBACK(existing_action), c);
        g_object_set_data_full(G_OBJECT(reveal), "dest", g_strdup(entry->existing), g_free);
        GtkWidget *prefer =
            action(line, "Review originals", "border", G_CALLBACK(existing_action), c);
        g_object_set_data_full(G_OBJECT(prefer), "dest", g_strdup(entry->existing), g_free);
        g_object_set_data(G_OBJECT(prefer), "originals", GINT_TO_POINTER(1));
        if (strcmp(entry->requested, entry->existing)) {
            GtkWidget *move =
                action(line, "Move to requested path", "border", G_CALLBACK(existing_action), c);
            g_object_set_data_full(G_OBJECT(move), "dest", g_strdup(entry->existing), g_free);
            g_object_set_data_full(G_OBJECT(move), "requested", g_strdup(entry->requested), g_free);
            gtk_widget_set_tooltip_text(
                move, "Move this placement only. Its size and original stay the same.");
        }
    }
    cc_rows_present(c->page, c->notices, batch, total, more_notices);
}

static void requested_paths(struct page *p, GtkWidget *list, guint64 first)
{
    struct choices *c = captured(p);
    GtkWidget *batch = column(NULL, 4);
    guint n = MIN(50, c->included->len - first);
    for (guint j = first; j < first + n; j++) {
        guint i = g_array_index(c->included, guint, j);
        g_autofree char *path = cc_display_path(c->args[i * 3 + 4]);
        g_autofree char *dest = cc_display_path(c->args[i * 3 + 5]);
        caption(batch, "mono", "%s   →   /%s", path, dest);
    }
    if (list)
        cc_rows_update(list, batch, first, n);
    else
        cc_rows_aux(p, c->notices, batch, c->included->len, 0, n, requested_paths);
}

static void preview_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    struct choices *c = captured(p);
    if (!c || (c->window && !gtk_widget_get_visible(c->window)) || !current_plan(c)) {
        return;
    }
    (void)lines;
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    if (error) {
        conflicts(c, reply, error);
        return;
    }
    GtkWidget *list = cc_rows_fetched(p);
    if (!reply || reply->kind != CC_REVIEW_BATCH || strcmp(reply->snapshot, c->snapshot) ||
        reply->impact.offset != (list ? cc_rows_requested(list) : 0)) {
        message(d, "No preview was returned. Review your selection again.");
        return;
    }
    const struct cc_batch_impact *impact = &reply->impact;
    guint64 n = impact->duplicates + impact->skipped;
    if (list) {
        if (c->notices)
            notice_rows(c, n, impact);
        return;
    }
    GtkWidget *body = dialog(c);
    gboolean added = impact->added > 0;
    caption(body, "strong", "%" PRIu64 " additions    /    %" PRIu64 " repeats    /    %" PRIu64
            " omitted", impact->added, impact->duplicates, impact->skipped);
    caption(body, "mono", "Plan    %" PRIu64 " → %" PRIu64 " bytes    /    +%" PRIu64 " bytes",
            impact->total - impact->extra, impact->total, impact->extra);
    caption(body, "sub",
            "%" PRIu64 " logical    /    %" PRIu64 " distinct    /    %" PRIu64
            " already planned    /    %" PRIu64 " empty files    /    %" PRIu64 " folders",
            impact->logical, impact->distinct, impact->overlap, impact->empty, impact->folders);
    if (d->approved) {
        caption(body, "gold", "Any change to this plan will require a new approval.");
    }
    GtkWidget *box = column(NULL, 8);
    cc_file_scroll(scroll(body, box));
    if (c->count) {
        c->included = g_array_new(FALSE, FALSE, sizeof(guint));
        for (guint i = 0; i < c->count; ++i)
            if (!c->skip[i])
                g_array_append_val(c->included, i);
        c->notices = column(box, 4);
        requested_paths(p, NULL, 0);
    }
    if (n) {
        caption(box, "small", "REPEATS AND OMISSIONS    /    %" G_GUINT64_FORMAT, n);
        c->notices = column(box, 6);
        notice_rows(c, n, impact);
    }
    GtkWidget *bar = row(body, 8);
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

gboolean cc_plan_choices(struct page *p, const char *error)
{
    struct choices *c = captured(p);
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    if (!c || !error || !reply || reply->kind != CC_REVIEW_CONFLICTS ||
        strcmp(reply->snapshot, c->snapshot)) {
        return FALSE;
    }
    if (p->summary) {
        gtk_label_set_text(GTK_LABEL(p->summary), "Output conflicts. Review the destinations.");
    }
    if (current_plan(c)) {
        conflicts(c, reply, error);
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
        if (!cc_plan_choices(p, error)) {
            message(d, error);
        }
        return;
    }
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    if (reply && reply->kind == CC_REVIEW_BATCH && !strcmp(reply->snapshot, c->snapshot) &&
        !reply->impact.duplicates && !reply->impact.skipped) {
        run_selection(c, TRUE, NULL, 0);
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
