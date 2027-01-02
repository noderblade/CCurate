#include "ccurate/review_reply.h"
#include <inttypes.h>
#include "ccurate/base.h"
#include "context.h"
#include "issues.h"
#include "row_window.h"
#include "typography.h"
#include "ui.h"

static void enter_folder(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    replace(&p->path, g_object_get_data(G_OBJECT(button), "path"));
    p->offset = 0;
    render(p);
}

static void pin_here(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    if (!g_utf8_validate(p->path, -1, NULL)) {
        message(p->desk, "This folder name cannot be entered as a UTF-8 destination.");
        return;
    }
    replace(&p->desk->dest, p->path);
    cc_update_destination(p->desk);
    gtk_editable_set_text(GTK_EDITABLE(p->entry), p->path);
    message(p->desk, "Pinned for new selections. Existing marked batches keep their folder.");
}

void cc_preview_original(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(button), "source-path");
    const char *id = g_object_get_data(G_OBJECT(button), "source-id");
    if (!lookup(p->desk, id)) {
        message(p->desk, "Original source unavailable.");
        return;
    }
    replace(&p->selection, path);
    replace(&p->selection_id, id);
    preview_selected(p);
}

static void create_folder(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkWidget *popover = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    GtkEditable *entry = g_object_get_data(G_OBJECT(popover), "folder-name");
    const char *path = gtk_editable_get_text(entry);
    g_auto(GStrv) parts = g_strsplit(path, "/", -1);
    if (!*path || !strcmp(parts[0], ".ccurate") ||
        g_strv_contains((const gchar *const *)parts, "") ||
        g_strv_contains((const gchar *const *)parts, ".") ||
        g_strv_contains((const gchar *const *)parts, "..")) {
        gtk_label_set_text(g_object_get_data(G_OBJECT(popover), "warning"),
                           "Choose a relative path with a name for every folder.");
        return;
    }
    if (d->busy || d->loading) {
        message(d, "Wait for pending project changes before creating a folder.");
        return;
    }
    request(d, NULL, changed, "mkdir", d->project, path, NULL);
    gtk_popover_popdown(GTK_POPOVER(popover));
}

static void new_folder_form(GtkWidget *popover, gpointer data)
{
    struct page *p = data;
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 355, -1);
    cc_menu_content(popover, box);
    caption(box, "small", "NEW VIRTUAL FOLDER");
    caption(box, "sub", "Only the draft changes. Copying requires approval.");
    caption(box, "sub", "The folder will use local ownership and mode 0700.");
    const char *base = p->output_details ? p->desk->dest : p->path;
    g_autofree char *prefix = base && *base && g_utf8_validate(base, -1, NULL)
                                  ? g_strconcat(base, "/", NULL)
                                  : g_strdup("");
    GtkWidget *entry = input(box, "Relative output path", prefix);
    g_object_set_data(G_OBJECT(popover), "folder-name", entry);
    g_object_set_data(G_OBJECT(popover), "warning", caption(box, "gold", "%s", ""));
    action(box, "Create in plan", "primary", G_CALLBACK(create_folder), p);
    g_signal_connect(entry, "activate", G_CALLBACK(create_folder), p);
    gtk_widget_grab_focus(entry);
    gtk_editable_set_position(GTK_EDITABLE(entry), -1);
}

void output_folder_menu(GtkWidget *parent, struct page *p)
{
    GtkWidget *menu = put(parent, gtk_menu_button_new(), NULL);
    cc_shortcut_hint(p->desk, menu, "New folder", "F7", CC_HINT_SUFFIX);
    GtkWidget *popover = gtk_popover_new();
    g_signal_connect(popover, "show", G_CALLBACK(new_folder_form), p);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
    g_object_set_data(G_OBJECT(p->box), "folder-menu", menu);
    cc_shortcut_hint(p->desk, caption(parent, "sub", "%s", ""), "Move or rename the focused row",
                     "F6", CC_HINT_PREFIX);
}

gboolean output_edit_key(struct desk *d, guint key)
{
    if (!d->project || d->active < 0 || !d->books[d->active]) {
        return FALSE;
    }
    GtkNotebook *book = GTK_NOTEBOOK(d->books[d->active]);
    GtkWidget *tab = gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book));
    struct page *p = tab ? g_object_get_data(G_OBJECT(tab), "page") : NULL;
    if (key == GDK_KEY_F7) {
        if (!p || p->type != output) {
            p = show(d, output, NULL, side_group);
        }
        GtkMenuButton *menu = p ? g_object_get_data(G_OBJECT(p->box), "folder-menu") : NULL;
        if (menu) {
            gtk_menu_button_popup(menu);
        }
        return TRUE;
    }
    if (key != GDK_KEY_F6 || !p || p->type != output) {
        return FALSE;
    }
    GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(tab));
    while (focus && focus != tab) {
        GtkMenuButton *menu = g_object_get_data(G_OBJECT(focus), "output-edit");
        if (menu && gtk_widget_is_ancestor(GTK_WIDGET(menu), tab)) {
            gtk_menu_button_popup(menu);
            return TRUE;
        }
        focus = gtk_widget_get_parent(focus);
    }
    message(d, "Focus a row in Virtual output before choosing Move or rename.");
    return TRUE;
}

/* The worker is scoped to the page. A weak button reference also guards
 * against closing and reopening a menu while a large preview is running. */
static void free_weak_button(gpointer data)
{
    g_weak_ref_clear(data);
    g_free(data);
}

/* A verified destination may contain bytes GtkEditable cannot represent.
 * Keep that proposal read-only and use the exact raw path for both steps. */
static const char *move_path(GtkEditable *entry)
{
    const char *raw = g_object_get_data(G_OBJECT(entry), "raw-proposal");
    return raw ? raw : gtk_editable_get_text(entry);
}

static void impact_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    GWeakRef *ref = p ? g_object_get_data(G_OBJECT(p->box), "preview-button") : NULL;
    g_autoptr(GObject) object = ref ? g_weak_ref_get(ref) : NULL;
    if (!object) {
        return;
    }
    GtkWidget *button = GTK_WIDGET(object);
    GtkWidget *popover = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    if (!popover || !gtk_widget_get_visible(popover)) {
        return;
    }
    GtkWidget *impact = g_object_get_data(G_OBJECT(popover), "impact");
    GtkEditable *entry = g_object_get_data(object, "entry");
    const char *proposed = g_object_get_data(object, "proposed");
    clear_box(impact);
    (void)lines;
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    if (error || !reply || reply->kind != CC_REVIEW_EDIT) {
        caption(impact, "gold", "%s", error ? error : "Preview unavailable. Retry the edit.");
        return;
    }
    if (!proposed || (entry && g_strcmp0(proposed, move_path(entry)))) {
        caption(impact, "sub", "The path changed. Review the new destination.");
        return;
    }
    const struct cc_edit_review *edit = &reply->edit;
    caption(impact, "strong", "%" PRIu64 " placements    /    %" PRIu64 " bytes",
            edit->count, edit->bytes);
    caption(impact, "sub", "%" PRIu64 " empty files    /    %" PRIu64 " explicit folders",
            edit->empty, edit->folders);
    caption(impact, "mono", "Plan    %" PRIu64 " → %" PRIu64 " bytes", edit->before, edit->after);
    for (size_t i = 0; i < edit->parents; ++i) {
        g_autofree char *parent = cc_display_path(edit->parent[i].path);
        caption(impact, "mono", "/%s    %" PRIu64 " → %" PRIu64 " bytes", parent,
                edit->parent[i].before, edit->parent[i].after);
    }
    g_object_set_data_full(object, "confirm", g_strdup(proposed), g_free);
    g_object_set_data_full(object, "revision", g_strdup(d->snapshot), g_free);
    gtk_button_set_label(GTK_BUTTON(button), entry ? "Confirm move" : "Confirm removal");
}

static void clear_decision(GtkEditable *entry, gpointer data)
{
    (void)entry;
    GtkWidget *menu = data;
    GtkButton *move = g_object_get_data(G_OBJECT(menu), "move");
    GtkButton *remove = g_object_get_data(G_OBJECT(menu), "remove");
    g_object_set_data(G_OBJECT(move), "confirm", NULL);
    g_object_set_data(G_OBJECT(remove), "confirm", NULL);
    g_object_set_data(G_OBJECT(move), "proposed", NULL);
    g_object_set_data(G_OBJECT(remove), "proposed", NULL);
    gtk_button_set_label(move, "Move or rename");
    gtk_button_set_label(remove, "Remove from plan");
    clear_box(g_object_get_data(G_OBJECT(menu), "impact"));
}

static void change_output(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    GtkPopover *menu = GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER));
    const char *old = g_object_get_data(G_OBJECT(menu), "dest");
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "entry");
    const char *dest = entry ? move_path(entry) : NULL;
    if (!cc_issue_current(p, button))
        return;
    if (d->busy || d->loading) {
        message(d, "Wait for pending project changes before editing the output.");
        return;
    }
    if (entry && (!*dest || !strcmp(old, dest))) {
        message(d, "Choose a different relative destination.");
        return;
    }
    const char *confirmed = g_object_get_data(G_OBJECT(button), "confirm");
    if (g_strcmp0(confirmed, dest ? dest : old) ||
        g_strcmp0(g_object_get_data(G_OBJECT(button), "revision"), d->snapshot)) {
        GtkWidget *impact = g_object_get_data(G_OBJECT(menu), "impact");
        clear_decision(NULL, menu);
        caption(impact, "sub", "Checking the complete plan…");
        GWeakRef *ref = g_new0(GWeakRef, 1);
        g_weak_ref_init(ref, G_OBJECT(button));
        g_object_set_data_full(G_OBJECT(p->box), "preview-button", ref, free_weak_button);
        g_object_set_data_full(G_OBJECT(button), "proposed", g_strdup(dest ? dest : old), g_free);
        request(d, p, impact_ready, entry ? "impact-move" : "impact-remove", d->project, old, dest,
                NULL);
        return;
    }
    request(d, NULL, changed, entry ? "move" : "remove", d->project, old, dest, NULL);
    gtk_popover_popdown(menu);
}

static void edit_actions(GtkWidget *menu, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(menu), "dest");
    const char *count = g_object_get_data(G_OBJECT(menu), "count");
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 340, -1);
    cc_menu_content(menu, box);
    caption(box, "small", "EDIT VIRTUAL OUTPUT");
    g_autofree char *display = cc_display_path(path);
    caption(box, "mono", "%s", display);
    if (count)
        caption(box, "gold", "%s planned entries affected", count);
    else
        caption(box, "gold", "Also affects all planned entries below this path.");
    caption(box, "sub", "Originals and physical copies stay unchanged.");
    if (p->desk->approved)
        caption(box, "gold", "This edit requires a new approval.");
    const char *proposed = g_object_get_data(G_OBJECT(menu), "proposed-path");
    const char *initial = proposed ? proposed : path;
    gboolean raw = !g_utf8_validate(initial, -1, NULL) || strpbrk(initial, "\r\n\t");
    g_autofree char *escaped = raw && proposed ? cc_display_path(initial) : NULL;
    GtkWidget *entry = input(box, "Full relative output path", escaped ? escaped : raw ? "" : initial);
    if (escaped) {
        gtk_editable_set_editable(GTK_EDITABLE(entry), FALSE);
        g_object_set_data_full(G_OBJECT(entry), "raw-proposal", g_strdup(initial), g_free);
        caption(box, "sub", "Escaped display only. Confirming uses the exact existing name.");
    }
    GtkWidget *line = row(box, 6);
    GtkWidget *move = action(line, "Move or rename", "border", G_CALLBACK(change_output), p);
    g_object_set_data(G_OBJECT(move), "entry", entry);
    GtkWidget *remove = action(line, "Remove from plan", "border", G_CALLBACK(change_output), p);
    g_object_set_data(G_OBJECT(menu), "move", move);
    g_object_set_data(G_OBJECT(menu), "remove", remove);
    g_signal_connect_object(entry, "changed", G_CALLBACK(clear_decision), menu, 0);
    g_object_set_data(G_OBJECT(menu), "impact", column(box, 6));
    gtk_widget_grab_focus(entry);
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
}

/* Actions can move focus to a different notebook. Retain the identity of
 * the focused edit control only while that same row belongs to this tab. */
static void remember_output(GtkEventControllerFocus *controller, gpointer data)
{
    GtkWidget *line = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller));
    struct page *p = data;
    GWeakRef *ref = g_object_get_data(G_OBJECT(p->box), "output-selection");
    if (!ref) {
        ref = g_new0(GWeakRef, 1);
        g_weak_ref_init(ref, NULL);
        g_object_set_data_full(G_OBJECT(p->box), "output-selection", ref, free_weak_button);
    }
    g_weak_ref_set(ref, g_object_get_data(G_OBJECT(line), "output-edit"));
}

GtkMenuButton *cc_output_selection(struct page *p)
{
    if (!p || p->type != output)
        return NULL;
    GWeakRef *ref = g_object_get_data(G_OBJECT(p->box), "output-selection");
    g_autoptr(GtkWidget) menu = ref ? g_weak_ref_get(ref) : NULL;
    return menu && gtk_widget_is_ancestor(menu, p->box) ? GTK_MENU_BUTTON(menu) : NULL;
}

void output_actions(GtkWidget *parent, struct page *p, const char *path, const char *count)
{
    GtkWidget *menu = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Edit");
    g_object_set_data(G_OBJECT(parent), "output-edit", menu);
    if (p->type == output) {
        GtkEventController *focus = gtk_event_controller_focus_new();
        g_signal_connect(focus, "enter", G_CALLBACK(remember_output), p);
        gtk_widget_add_controller(parent, focus);
        cc_row_context(parent, p);
    }
    GtkWidget *popover = gtk_popover_new();
    g_object_set_data_full(G_OBJECT(popover), "dest", g_strdup(path), g_free);
    g_object_set_data_full(G_OBJECT(popover), "count", g_strdup(count), g_free);
    g_signal_connect(popover, "show", G_CALLBACK(edit_actions), p);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
}

/* Keep the columns stable when a folder and a file are neighbors,
 * including when the file has no original payload to inspect. */
static void output_headings(struct page *p)
{
    const char *names[] = {"NAME", "SOURCE / ITEMS", "SIZE", "ORIGINS", "ACTIONS"};
    GPtrArray *sizes = g_ptr_array_new_with_free_func(g_object_unref);
    g_object_set_data_full(G_OBJECT(p->content), "output-columns", sizes,
                           (GDestroyNotify)g_ptr_array_unref);
    GtkWidget *head = row(NULL, 8);
    gtk_widget_add_css_class(head, "column-head");
    for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
        GtkSizeGroup *group = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
        g_ptr_array_add(sizes, group);
        GtkWidget *title = caption(head, "small", "%s", names[i]);
        gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_NONE);
        gtk_widget_set_hexpand(title, i == 0);
        gtk_size_group_add_widget(group, title);
    }
    cc_column_strip(p->scroller, head, 14);
}

static void output_lines(struct desk *d, struct page *p, GtkWidget *rows,
                         const struct cc_listing *page, const char *focus)
{
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_listing_item *entry = &page->items[i];
        g_autofree char *count = g_strdup_printf("%" G_GUINT64_FORMAT, entry->paths);
        GtkWidget *line = row(rows, 8);
        gboolean folder = entry->kind == CC_DIR;
        g_autofree char *leaf = g_path_get_basename(entry->path);
        g_autofree char *display = cc_display_path(leaf);
        g_autofree char *title = g_strconcat(folder ? "›   " : "", display, NULL);
        GtkWidget *open =
            stretch(action(line, title, folder ? "gold" : "mono",
                           folder ? G_CALLBACK(enter_folder) : G_CALLBACK(cc_preview_original), p));
        cc_file_button_icon(open, entry->path, folder);
        g_object_set_data(G_OBJECT(open), "open-output",
                          folder ? "Open folder" : "Preview original");
        g_object_set_data_full(G_OBJECT(open), "path", g_strdup(entry->path), g_free);
        if (folder)
            caption(line, "sub", "%s items", count);
        else {
            char **s = lookup(d, entry->uuid);
            g_object_set_data_full(G_OBJECT(open), "source-path", g_strdup(entry->original_path), g_free);
            g_object_set_data_full(G_OBJECT(open), "source-id", g_strdup(entry->uuid), g_free);
            GtkWidget *name =
                caption(line, s && *s[root] ? "mint" : "sub", "%s", s ? s[label] : "Unavailable");
            gtk_label_set_max_width_chars(GTK_LABEL(name), 18);
            g_autofree char *details =
                g_strdup_printf("Output    %s\nPreview original    %s    /    %s", entry->path,
                                s ? s[label] : entry->uuid, entry->original_path);
            g_autofree char *safe = g_utf8_make_valid(details, -1);
            gtk_widget_set_tooltip_text(open, safe);
        }
        g_autofree char *size = g_format_size_full(entry->key.size, G_FORMAT_SIZE_IEC_UNITS);
        caption(line, "mono", "%s", size);
        if (!folder && entry->key.size) {
            GtkWidget *btn = action(line, "Originals", "link", G_CALLBACK(inspect_originals), p);
            g_object_set_data_full(G_OBJECT(btn), "dest", g_strdup(entry->path), g_free);
        } else {
            caption(line, "sub", "%s", "");
        }
        output_actions(line, p, entry->path, count);
        GPtrArray *sizes = g_object_get_data(G_OBJECT(p->content), "output-columns");
        GtkWidget *cell = gtk_widget_get_first_child(line);
        for (guint j = 0; j < sizes->len && cell; ++j) {
            gtk_size_group_add_widget(sizes->pdata[j], cell);
            cell = gtk_widget_get_next_sibling(cell);
        }
        if (!g_strcmp0(entry->path, focus)) {
            gtk_widget_add_css_class(open, "primary");
            gtk_widget_grab_focus(open);
        }
    }
}

static void more_outputs(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_listing *page = g_object_get_data(G_OBJECT(p->box), "listing-page");
    guint64 *total = g_object_get_data(G_OBJECT(p->box), "result-count");
    if (error || !page || !page->ready || !total || *total != page->total) {
        cc_rows_error(p, error);
        return;
    }
    GtkWidget *rows = column(NULL, 2);
    output_lines(d, p, rows, page, NULL);
    cc_rows_merge(p, rows, page->offset, page->length);
}

static void tree_rows(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = p->content;
    g_autofree char *focus = g_object_steal_data(G_OBJECT(p->box), "reveal-placement");
    const struct cc_listing *page = g_object_get_data(G_OBJECT(p->box), "listing-page");
    if (error || !page || !page->ready) {
        caption(box, "gold", "%s", error ? error : "Virtual folder unavailable");
        return;
    }
    if (!d->approved)
        gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(p->box), "validate"), TRUE);
    guint64 total = page->total;
    p->offset = page->offset;
    if (p->offset && p->offset >= total) {
        p->offset = total ? (total - 1) / CC_FILE_BATCH * CC_FILE_BATCH : 0;
        render(p);
        return;
    }
    guint64 *count = g_new(guint64, 1);
    *count = total;
    g_object_set_data_full(G_OBJECT(p->box), "result-count", count, g_free);
    output_headings(p);
    caption(box, "small", "%" G_GUINT64_FORMAT " ENTRIES", total);
    GtkWidget *rows = column(NULL, 2);
    gtk_widget_add_css_class(rows, "file-tree");
    output_lines(d, p, rows, page, focus);
    cc_rows_start(p, rows, total, page->length, more_outputs);
    if (focus)
        for (GtkWidget *line = gtk_widget_get_first_child(rows); line;
             line = gtk_widget_get_next_sibling(line)) {
            GtkWidget *button = gtk_widget_get_first_child(line);
            if (gtk_widget_has_css_class(button, "primary"))
                gtk_widget_grab_focus(button);
        }
}

void output_tree(struct page *p)
{
    GtkWidget *line = row(p->content, 6);
    if (*p->path) {
        action(line, "Root", "border", G_CALLBACK(enter_folder), p);
        g_autofree char *parent = g_path_get_dirname(p->path);
        GtkWidget *up = action(line, "Up", "border", G_CALLBACK(enter_folder), p);
        g_object_set_data_full(G_OBJECT(up), "path", g_strdup(!strcmp(parent, ".") ? "" : parent),
                               g_free);
    }
    stretch(caption(line, "strong", "/%s", p->path));
    action(line, "Pin here", "link", G_CALLBACK(pin_here), p);
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    const char *focus = g_object_get_data(G_OBJECT(p->box), "reveal-placement");
    request(p->desk, p, tree_rows, "plan-tree", p->desk->project, p->path, offset,
            G_STRINGIFY(CC_FILE_BATCH), focus, NULL);
}
