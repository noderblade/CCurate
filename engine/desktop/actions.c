#include "marks.h"
#include <math.h>

/* F2 and F9 share a catalog. Filtering never invokes an action. Source, plan
 * and physical operations always enter their own review or input surface. */
enum requirement { anywhere, listing, folder, marked, selected, scope_view, source_view };
struct command {
    const char *name, *label_text, *shortcut, *effect;
    enum requirement need;
    enum view page;
};

static const struct command actions[] = {
    {"find", "Find files", "Ctrl+K", "Search all linked catalogs", anywhere, search},
    {"files", "Return to Files", "Tab", "Resume browsing", listing, view_count},
    {"filter", "Filter eligible files", "Ctrl+F", "Toggle this folder's eligibility filter", folder,
     view_count},
    {"name", "Filter by name", "/", "Search inside this folder", folder, view_count},
    {"path", "Go to folder", "Ctrl+G", "Enter a relative path", folder, view_count},
    {"open", "Open in default application", "Ctrl+Enter", "Uses the connected source file",
     selected, view_count},
    {"preview", "Preview", "F3", "Inspect the focused file", selected, view_count},
    {"details", "Details and locations", "Ctrl+D", "Inspect current matches", selected, view_count},
    {"hex", "Hex view", "Ctrl+X", "Show live bytes of the selected file", selected, view_count},
    {"review", "Mark reviewed", "", "Review all marks, including off-page paths", marked,
     view_count},
    {"unreview", "Mark unreviewed", "", "Review changes to this tab's marks", marked, view_count},
    {"reject", "Reject in project", "F8", "Remove eligibility in this project only", selected,
     view_count},
    {"restore", "Restore eligibility", "Shift+F8", "Undo project rejection", selected, view_count},
    {"exclude", "Exclude from catalog", "",
     "Remove indexed paths from all linked projects after review", source_view, scan},
    {"unlink", "Remove source from project", "", "Review the link without deleting the catalog",
     source_view, source_details},
    {"refresh", "Refresh folder", "", "Choose check, update or rehash", folder, view_count},
    {"scan", "Scan source", "Ctrl+R", "Review coverage before an incremental scan", source_view,
     scan},
    {"fullscan", "Rehash entire source", "Ctrl+Shift+R", "Open Scan for a full read", source_view,
     scan},
    {"newsource", "Add source or attach catalog", "", "Select root or offline catalog", anywhere,
     add_source},
    {"usage", "Disk Usage", "Ctrl+Shift+B", "View the selected scope", scope_view, view_count},
    {"stats", "Statistics", "Ctrl+Alt+B", "Inspect or pin the selected scope", scope_view,
     view_count},
    {"balance", "Project balance", "Ctrl+B", "Overview of all sources", anywhere, overview},
    {"compare", "Compare sources", "", "Open graph, matrix and intersections", anywhere, compare},
    {"capacity", "Capacity Planner", "", "Estimate required storage and reserve", anywhere,
     capacity},
    {"analysis", "Source loss, similarity and metadata quality", "",
     "Choose a scope before running", anywhere, analysis},
    {"curation", "Collections, labels and decisions", "", "Organize before placement", anywhere,
     curation},
    {"plan", "Virtual output", "Tab", "Review planned files and folders", anywhere, output},
    {"unplan", "Remove from plan", "", "Edit a virtual placement. Archive files stay intact",
     anywhere, output},
    {"copy", "Compile and copy jobs", "", "Check the approved result before starting", anywhere,
     jobs},
    {"history", "Original paths", "Ctrl+H", "Archive evidence and restore", anywhere, archive},
    {"audit", "Audit destination", "Ctrl+A", "Select an archive and audit scope", anywhere,
     archive},
    {"reconcile", "Find relocated copies", "Ctrl+E", "Inspect actual destination files", anywhere,
     archive},
    {"export", "Export archive JSONL", "", "Choose a new report file", anywhere, archive},
    {"remove", "Remove physical copy", "Ctrl+Delete",
     "Archive only. Requires a verified live original and confirmation", anywhere, archive},
    {"integrity", "Scheduled integrity checks", "", "Review scope and due dates", anywhere,
     integrity},
    {"log", "Activity", "Ctrl+L", "Recent job messages", anywhere, jobs},
    {"logfilter", "Filter activity", "Ctrl+Shift+L", "Set the display level", anywhere, jobs},
    {"logfollow", "Follow latest", "Ctrl+Shift+End", "Resume live messages", anywhere, jobs},
    {"sort", "Sort folder", "Ctrl+S", "Choose a column and direction", folder, view_count},
    {"reverse", "Reverse sort", "Ctrl+Shift+S", "Keep folders first", listing, view_count},
    {"columns", "Column widths", "Ctrl+Alt+C", "Edit one column", listing, view_count},
    {"autofit", "Fit visible columns", "Ctrl+Alt+W", "Use the current page", listing, view_count},
    {"resetcolumns", "Reset column widths", "Ctrl+Alt+X", "Defaults for this tab", listing,
     view_count},
    {"scale", "Text scale", "Ctrl+,", "Enter scale 50 to scale 400", anywhere, view_count},
    {"themes", "Color theme", "Ctrl+Alt+T", "Preview before applying", anywhere, view_count},
    {"fonts", "Monospace font", "Ctrl+Alt+F", "Search installed fonts", anywhere, view_count},
    {"explorer", "Show or hide Project Explorer", "Ctrl+Alt+H", "Toggle the project tree",
     anywhere, view_count},
    {"layout", "Layout and group sizes", "Ctrl+Alt+L", "Arrange and restore the workspace",
     anywhere, view_count},
    {"legend", "File status legend", "F1", "Symbols, labels and safety", anywhere, view_count},
    {"help", "Keyboard and safety help", "F1", "Shortcuts for this view", anywhere, view_count},
};

static const char *reason(const struct command *op, const struct page *p)
{
    if (!op || op->need == anywhere) {
        return NULL;
    }
    gboolean list = p && (p->type == files || p->type == search);
    switch (op->need) {
    case folder:
        return p && p->type == files ? NULL : "Open a folder in Files";
    case listing:
        return list ? NULL : "Open Files or Find";
    case selected:
        if (list)
            return cc_visible_selection(p) ? NULL : "Focus a visible file first";
        return p && (p->type == preview || p->type == file_details) && p->selection && *p->selection
                   ? NULL
                   : "Focus a file first";
    case marked:
        return list && g_hash_table_size(p->marks) ? NULL : "Mark paths in Files or Find first";
    case scope_view:
        return list || (p && (p->type == output || p->type == overview || p->type == compare))
                   ? NULL
                   : "Choose Overview, Files, Find, Compare or Virtual output";
    case source_view:
        return p && p->id && *p->id && lookup(p->desk, p->id) ? NULL : "Choose a source tab first";
    default:
        return NULL;
    }
}

static GtkWidget *find_target(GtkWidget *box, const char *key)
{
    if (g_object_get_data(G_OBJECT(box), key)) {
        return box;
    }
    for (GtkWidget *w = gtk_widget_get_first_child(box); w; w = gtk_widget_get_next_sibling(w)) {
        GtkWidget *match = find_target(w, key);
        if (match) {
            return match;
        }
    }
    return NULL;
}

static void open_page(const struct command *op, struct desk *d, const char *id)
{
    int group = op->page == jobs ? lower_group : op->page == output ? side_group : main_group;
    struct page *page = show(d, op->page, id, group);
    const char *name = op->name;
    if (op->page == archive) {
        if (!strcmp(name, "history")) {
            cc_archive_history(page);
        } else if (!strcmp(name, "remove")) {
            GtkExpander *panel = g_object_get_data(G_OBJECT(page->box), "manage");
            if (panel) {
                gtk_expander_set_expanded(panel, TRUE);
                gtk_widget_grab_focus(GTK_WIDGET(panel));
            }
        } else if (!strcmp(name, "export")) {
            GtkWidget *button = find_target(page->content, "format");
            if (button) {
                GtkWidget *field = g_object_get_data(G_OBJECT(button), "file");
                if (field) {
                    gtk_widget_grab_focus(field);
                }
            }
        } else {
            const char *key = !strcmp(name, "audit") ? "audit-scope" : "inspect-action";
            GtkWidget *control = g_object_get_data(G_OBJECT(page->box), key);
            if (control) {
                gtk_widget_grab_focus(control);
            }
        }
    } else if (op->page == jobs && g_str_has_prefix(name, "log")) {
        cc_activity_focus(page, !strcmp(name, "logfilter")   ? GDK_KEY_l
                                : !strcmp(name, "logfollow") ? GDK_KEY_End
                                                             : GDK_KEY_d);
    }
}

static void run_action(GtkListBox *box, GtkListBoxRow *line, gpointer data)
{
    (void)box;
    if (!line) {
        return;
    }
    struct page *owner = data;
    struct desk *d = owner->desk;
    const struct command *op = g_object_get_data(G_OBJECT(line), "command");
    const char *id = g_object_get_data(G_OBJECT(line), "id");
    struct page *p = cc_subject(owner, FALSE);
    const char *why = reason(op, p);
    if (why) {
        gtk_label_set_text(GTK_LABEL(owner->summary), why);
        return;
    }
    if (id) {
        if (lookup(d, id)) {
            show(d, files, id, main_group);
        }
        return;
    }
    if (!op) {
        return;
    }
    const char *name = op->name;
    if (!strcmp(name, "scale")) {
        g_autofree char *value = g_strdup(gtk_editable_get_text(GTK_EDITABLE(owner->entry)));
        g_strstrip(value);
        if (!g_ascii_strncasecmp(value, "scale ", 6)) {
            char *end = NULL;
            double n = g_ascii_strtod(value + 6, &end);
            if (!isfinite(n) || n < 50 || n > 400 || (*end && strcmp(end, "%"))) {
                gtk_label_set_text(GTK_LABEL(owner->summary),
                                   "Choose a scale from 50 to 400. Try scale 125");
                return;
            }
            cc_subject(owner, TRUE);
            if (n != d->scale) {
                zoom(d, n - d->scale);
            }
            return;
        }
    }
    if (p && !strcmp(name, "history")) {
        cc_archive_history(p);
        return;
    }
    if (op->page != view_count) {
        open_page(op, d, op->need == source_view ? p->id : NULL);
        return;
    }
    p = cc_subject(owner, TRUE);
    if (!strcmp(name, "scale") || !strcmp(name, "themes") || !strcmp(name, "fonts")) {
        cc_open_appearance(d, !strcmp(name, "scale")    ? "scale"
                              : !strcmp(name, "themes") ? "palette"
                                                        : "font");
    } else if (!strcmp(name, "help") || !strcmp(name, "legend")) {
        if (!strcmp(name, "legend") && p && p->table && (p->type == files || p->type == search))
            gtk_menu_button_popup(g_object_get_data(G_OBJECT(p->actions), "legend-button"));
        else
            g_signal_emit_by_name(d->help_button, "clicked");
    } else if (!strcmp(name, "explorer")) {
        cc_toggle_explorer(d);
    } else if (!strcmp(name, "layout") || !strcmp(name, "sort")) {
        const char *role = !strcmp(name, "sort") ? "folder-sort" : "layout-button";
        gtk_menu_button_popup(g_object_get_data(G_OBJECT(d->window), role));
    } else if (p && !strcmp(name, "refresh")) {
        GtkWidget *menu = find_target(p->header, "folder-watch");
        if (menu) {
            gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
        }
    } else if (p && !strcmp(name, "usage")) {
        cc_inspect_usage(p);
    } else if (p && !strcmp(name, "stats")) {
        cc_statistics_open(p);
    } else if (p && (!strcmp(name, "review") || !strcmp(name, "unreview"))) {
        cc_review_selection(p, !strcmp(name, "review"));
    } else if (p && (!strcmp(name, "reject") || !strcmp(name, "restore"))) {
        inspect_decisions(NULL, p);
    } else if (p && !strcmp(name, "filter")) {
        browser_key(p, GDK_KEY_f, GDK_CONTROL_MASK);
    } else if (p && !strcmp(name, "name")) {
        focus_folder_filter(p);
    } else if (p && !strcmp(name, "path")) {
        gtk_menu_button_popup(g_object_get_data(G_OBJECT(p->header), "location"));
    } else if (p && !strcmp(name, "open")) {
        open_selected(p);
    } else if (p && !strcmp(name, "details")) {
        browser_key(p, GDK_KEY_d, GDK_CONTROL_MASK);
    } else if (p && !strcmp(name, "preview")) {
        preview_selected(p);
    } else if (p && !strcmp(name, "hex")) {
        preview_selected(p);
        struct page *viewer = p->type == preview ? p : show_preview(d, TRUE);
        if (viewer) {
            toggle_hex_view(viewer);
        }
    } else if (p && !strcmp(name, "reverse")) {
        p->sort_key = p->sort_key ? -p->sort_key : -1;
        p->offset = 0;
        render(p);
    } else if (p && !strcmp(name, "resetcolumns")) {
        memset(p->widths, 0, sizeof(p->widths));
        render(p);
    } else if (p && (!strcmp(name, "columns") || !strcmp(name, "autofit"))) {
        cc_columns(p, !strcmp(name, "autofit"));
    }
}

static void append_command(struct page *p, const struct command *op, const char *id,
                           const char *title, const char *tip)
{
    GtkListBox *box = g_object_get_data(G_OBJECT(p->entry), "list");
    GtkWidget *item = gtk_list_box_row_new();
    GtkWidget *content = column(NULL, 4);
    GtkWidget *line = row(content, 14);
    gtk_widget_add_css_class(content, "band");
    stretch(caption(line, "strong", "%s", title));
    if (op) {
        caption(line, "link", "%s", op->shortcut);
        caption(line, "mono", "%s", op->name);
        g_object_set_data(G_OBJECT(item), "command", (gpointer)op);
    } else {
        g_object_set_data_full(G_OBJECT(item), "id", g_strdup(id), g_free);
    }
    const char *why = reason(op, cc_subject(p, FALSE));
    GtkWidget *description = caption(content, why ? "gold" : "sub", "%s", why ? why : tip);
    gtk_label_set_wrap(GTK_LABEL(description), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(description), PANGO_ELLIPSIZE_NONE);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item), content);
    gtk_list_box_append(box, item);
}

static void filter(GtkEditable *entry, gpointer data)
{
    struct page *p = data;
    GtkListBox *box = g_object_get_data(G_OBJECT(entry), "list");
    GtkWidget *child;
    g_object_set_data(G_OBJECT(entry), "picked", NULL);
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(box)))) {
        gtk_list_box_remove(box, child);
    }
    g_autofree char *text = g_utf8_casefold(gtk_editable_get_text(entry), -1);
    const char *query = g_strstrip(text);
    gboolean typed = g_object_get_data(G_OBJECT(p->box), "typed") != NULL;
    gboolean exact = FALSE;
    for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
        const struct command *op = actions + i;
        if (!strcmp(op->name, query) ||
            (!strcmp(op->name, "scale") && g_str_has_prefix(query, "scale "))) {
            append_command(p, op, NULL, op->label_text, op->effect);
            exact = TRUE;
            break;
        }
    }
    if (!typed || !exact) {
        for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
            const struct command *op = actions + i;
            if (!strcmp(op->name, query) ||
                (!strcmp(op->name, "scale") && g_str_has_prefix(query, "scale "))) {
                continue;
            }
            g_autofree char *line = g_strjoin(" ", op->label_text, op->shortcut, op->effect, NULL);
            g_autofree char *lower = g_utf8_casefold(line, -1);
            if (strstr(op->name, query) || (!typed && strstr(lower, query))) {
                append_command(p, op, NULL, op->label_text, op->effect);
            }
        }
        for (guint i = 0; !typed && i < p->desk->sources->len; i++) {
            char **src = g_ptr_array_index(p->desk->sources, i);
            g_autofree char *line =
                g_strdup_printf("Files    /    %s    /    %.8s", src[label], src[uuid]);
            g_autofree char *lower = g_utf8_casefold(line, -1);
            if (strstr(lower, query)) {
                append_command(p, NULL, src[uuid], line, "Open the saved catalog");
            }
        }
    }
    GtkListBoxRow *first = gtk_list_box_get_row_at_index(box, 0);
    gtk_list_box_select_row(box, first);
    gtk_label_set_text(GTK_LABEL(p->summary),
                       !first ? "No match in this context. Try another name."
                       : typed && !exact
                           ? "Complete a command or choose a suggestion with the arrow keys."
                           : "↑ ↓    Choose    ·    Enter    Open    ·    Esc    Return");
}

static void activate_result(GtkEntry *entry, gpointer data)
{
    GtkListBox *list = g_object_get_data(G_OBJECT(entry), "list");
    GtkListBoxRow *item = gtk_list_box_get_selected_row(list);
    struct page *p = data;
    if (item && g_object_get_data(G_OBJECT(p->box), "typed") &&
        !g_object_get_data(G_OBJECT(entry), "picked")) {
        const struct command *op = g_object_get_data(G_OBJECT(item), "command");
        g_autofree char *text = g_utf8_casefold(gtk_editable_get_text(GTK_EDITABLE(entry)), -1);
        const char *value = g_strstrip(text);
        if (!op || (strcmp(op->name, value) &&
                    (strcmp(op->name, "scale") || !g_str_has_prefix(value, "scale ")))) {
            gtk_label_set_text(GTK_LABEL(p->summary),
                               "Type the full command or select a suggestion.");
            return;
        }
    }
    run_action(list, item, data);
}

static gboolean move_cursor(GtkEventControllerKey *keys, guint key, guint code,
                            GdkModifierType state, gpointer data)
{
    (void)keys;
    (void)code;
    (void)state;
    struct page *p = data;
    if (key == GDK_KEY_Escape) {
        if (!cc_subject(p, TRUE)) {
            show(p->desk, overview, NULL, main_group);
        }
        return TRUE;
    }
    if (key != GDK_KEY_Down && key != GDK_KEY_Up) {
        return FALSE;
    }
    GtkListBox *list = g_object_get_data(G_OBJECT(p->entry), "list");
    GtkListBoxRow *selected_row = gtk_list_box_get_selected_row(list);
    int current = selected_row ? gtk_list_box_row_get_index(selected_row) : 0;
    int index = MAX(0, current + (key == GDK_KEY_Down ? 1 : -1));
    GtkListBoxRow *target = gtk_list_box_get_row_at_index(list, index);
    if (target) {
        gtk_list_box_select_row(list, target);
        g_object_set_data(G_OBJECT(p->entry), "picked", GINT_TO_POINTER(1));
        GtkScrolledWindow *frame = GTK_SCROLLED_WINDOW(
            gtk_widget_get_ancestor(GTK_WIDGET(list), GTK_TYPE_SCROLLED_WINDOW));
        graphene_rect_t bounds;
        if (frame && gtk_widget_compute_bounds(GTK_WIDGET(target), GTK_WIDGET(list), &bounds)) {
            gtk_adjustment_clamp_page(gtk_scrolled_window_get_vadjustment(frame), bounds.origin.y,
                                      bounds.origin.y + bounds.size.height);
        }
    }
    return TRUE;
}

void hotkeys(struct page *p)
{
    struct desk *d = p->desk;
    struct page *origin = cc_subject(p, FALSE);
    gboolean typed = g_object_get_data(G_OBJECT(p->box), "typed") != NULL;
    caption(p->header, "strong", "%s    /    %s", typed ? "Command" : "Actions", d->name);
    if (origin) {
        const char *id =
            origin->selection_id && *origin->selection_id ? origin->selection_id : origin->id;
        char **src = lookup(d, id);
        const char *name =
            origin->selection && *origin->selection ? origin->selection : origin->path;
        g_autofree char *path = cc_display_path(name ? name : "");
        caption(p->header, "mono", "%s   %s   %s   /   %u marks", cc_view_name(origin->type),
                src ? src[label] : "", path, g_hash_table_size(origin->marks));
    }
    p->entry = input(p->content, typed ? "Type a command, e.g. scale 125" : "Find an action", NULL);
    p->summary = caption(p->content, "sub", "%s", "");
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_BROWSE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list), TRUE);
    gtk_widget_add_css_class(list, "command-list");
    GtkWidget *frame = scroll(p->content, list);
    gtk_widget_set_size_request(frame, 320, 120);
    g_object_set_data(G_OBJECT(p->entry), "list", list);
    g_signal_connect(list, "row-activated", G_CALLBACK(run_action), p);
    g_signal_connect(p->entry, "changed", G_CALLBACK(filter), p);
    g_signal_connect(p->entry, "activate", G_CALLBACK(activate_result), p);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(move_cursor), p);
    gtk_widget_add_controller(p->entry, keys);
    filter(GTK_EDITABLE(p->entry), p);
    if (!d->restoring) {
        gtk_widget_grab_focus(p->entry);
    }
}
