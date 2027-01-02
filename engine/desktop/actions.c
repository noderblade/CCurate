#include "context.h"
#include "links.h"
#include "icons.h"
#include "marks.h"
#include "row_window.h"
#include "shortcuts.h"
#include "usage.h"
#include <math.h>

/* F2 and F9 share a catalog. Filtering never invokes an action. Source, plan
 * and physical operations always enter their own review or input surface. */
enum requirement {
    anywhere,
    listing,
    folder,
    child_folder,
    markable,
    has_marks,
    output_row,
    archive_page,
    marked,
    selected,
    plannable,
    scope_view,
    source_view,
    subject
};
struct command {
    const char *name, *icon, *label_text, *shortcut, *effect;
    enum requirement need;
    enum view page;
};

static const struct command actions[] = {
    {"find", "system-search-symbolic", "Find files", "Ctrl+K", "Search all linked catalogs",
     anywhere, search},
    {"files", "folder-symbolic", "Return to Files", "Tab", "Resume browsing", listing, view_count},
    {"filter", "view-conceal-symbolic", "Filter eligible files", "Ctrl+F",
     "Toggle this folder's eligibility filter", folder, view_count},
    {"name", "edit-find-symbolic", "Filter by name", "/", "Search inside this folder", folder,
     view_count},
    {"path", "folder-open-symbolic", "Go to folder", "Ctrl+G", "Enter a relative path", folder,
     view_count},
    {"enter", "folder-open-symbolic", "Open folder", "Enter", "Browse this folder in Files",
     child_folder, view_count},
    {"open", "go-jump-symbolic", "Open in default application", "Ctrl+Enter",
     "Uses the connected source file", selected, view_count},
    {"preview", "view-reveal-symbolic", "Preview", "F3", "Inspect the focused file", selected,
     view_count},
    {"add", "list-add-symbolic", "Add to plan", "F5",
     "Add the focused item or review a marked batch", plannable, view_count},
    {"details", "document-properties-symbolic", "Details and locations", "Ctrl+D",
     "Inspect current matches", selected, view_count},
    {"hex", "utilities-terminal-symbolic", "Hex view", "Ctrl+X",
     "Show live bytes of the selected file", selected, view_count},
    {"copy-path", "edit-copy-symbolic", "Copy displayed path", "",
     "Copy the focused relative path, including any byte escapes", selected, view_count},
    {"tree", "folder-new-symbolic", "Review eligible tree", "Ctrl+F5",
     "Check eligible descendants before adding to the plan", plannable, view_count},
    {"selection", "view-list-symbolic", "Selection menu", "",
     "Work with marks and inspect the selection", listing, view_count},
    {"toggle-mark", "object-select-symbolic", "Toggle mark", "Space",
     "Mark or unmark the focused row", markable, view_count},
    {"mark-page", "select-all-symbolic", "Mark visible rows", "", "Mark every visible row", listing,
     view_count},
    {"invert", "object-flip-horizontal-symbolic", "Invert visible rows", "*", "Invert marks on visible rows",
     listing, view_count},
    {"mark-all", "edit-select-all-symbolic", "Mark all matching results", "",
     "Mark all rows matching the applied filter", listing, view_count},
    {"clear-marks", "edit-clear-symbolic", "Clear marks", "", "Clear this tab's complete selection",
     has_marks, view_count},
    {"toggle-review", "object-select-symbolic", "Toggle reviewed", "Ctrl+P",
     "Toggle the review flag for the focused path only", selected, view_count},
    {"decisions", "cc-decisions", "Inspect decisions", "",
     "Inspect labels, collections and decisions for the focused path", selected, view_count},
    {"review", "object-select-symbolic", "Mark reviewed", "",
     "Review all marks, including paths outside the view", marked, view_count},
    {"unreview", "edit-clear-symbolic", "Mark unreviewed", "", "Review changes to this tab's marks",
     marked, view_count},
    {"reject", "changes-prevent-symbolic", "Reject in project", "F8",
     "Remove this path or subtree from consideration. The source stays intact", selected,
     view_count},
    {"restore", "edit-undo-symbolic", "Restore eligibility", "Shift+F8", "Undo project rejection",
     selected, view_count},
    {"exclude", "list-remove-all-symbolic", "Exclude from catalog", "",
     "Remove indexed paths from all linked projects after review", source_view, scan},
    {"unlink", "list-remove-symbolic", "Remove source from project", "",
     "Review the link without deleting the catalog", source_view, source_details},
    {"refresh", "view-refresh-symbolic", "Refresh folder", "", "Choose check, update or rehash",
     folder, view_count},
    {"scan", "drive-harddisk-symbolic", "Scan source", "Ctrl+R",
     "Review coverage before an incremental scan", source_view, scan},
    {"fullscan", "drive-multidisk-symbolic", "Rehash entire source", "Ctrl+Shift+R",
     "Open Scan for a full read", source_view, scan},
    {"newsource", "folder-new-symbolic", "Add source or attach catalog", "",
     "Select root or offline catalog", anywhere, add_source},
    {"verify", "drive-harddisk-symbolic", "Verify database · source catalog", "",
     "Review the selected source database", source_view, scan},
    {"verifyproject", "document-properties-symbolic", "Verify database · project", "",
     "Review the current project database", anywhere, jobs},
    {"verifyarchive", "folder-documents-symbolic", "Verify database · archive", "",
     "Check the archive ledger separately from its payloads", anywhere, archive},
    {"usage", "cc-usage", "Disk Usage", "Ctrl+Shift+B", "View the selected scope", scope_view,
     view_count},
    {"stats", "cc-statistics", "Statistics", "Ctrl+Alt+B", "Inspect or pin the selected scope",
     subject, view_count},
    {"balance", "view-grid-symbolic", "Project balance", "Ctrl+B", "Overview of all sources",
     anywhere, overview},
    {"compare", "cc-compare", "Compare sources", "", "Open graph, matrix and intersections",
     anywhere, compare},
    {"capacity", "cc-capacity", "Capacity Planner", "", "Estimate required storage and reserve",
     anywhere, capacity},
    {"analysis", "preferences-system-search-symbolic",
     "Source loss, similarity and metadata quality", "", "Choose a scope before running", anywhere,
     analysis},
    {"curation", "cc-decisions", "Project decisions and coverage", "",
     "Manage collections and labels", anywhere, curation},
    {"collections", "cc-tags", "Collections and tags", "", "Organize decisions and labels",
     anywhere, curation},
    {"plan", "folder-documents-symbolic", "Virtual output", "Tab",
     "Review planned files and folders", anywhere, output},
    {"edit-output", "document-edit-symbolic", "Move or rename", "F6",
     "Edit the focused virtual file or folder", output_row, view_count},
    {"new-folder", "folder-new-symbolic", "New folder", "F7", "Create a virtual folder in the plan",
     anywhere, view_count},
    {"unplan", "list-remove-symbolic", "Remove from plan", "",
     "Review a virtual placement. Archive files stay intact", output_row, view_count},
    {"archive-move", "document-edit-symbolic", "Review physical move", "F6",
     "Open Manage files for an archive path", archive_page, view_count},
    {"archive-folder", "folder-new-symbolic", "Review new physical folder", "F7",
     "Open Manage files for a new archive folder", archive_page, view_count},
    {"copy", "edit-copy-symbolic", "Compile and copy jobs", "",
     "Check the approved result before starting", anywhere, jobs},
    {"history", "document-open-recent-symbolic", "Original paths", "Ctrl+H",
     "Archive evidence and restore", anywhere, archive},
    {"audit", "edit-select-all-symbolic", "Audit destination", "Ctrl+A",
     "Select an archive and audit scope", anywhere, archive},
    {"reconcile", "folder-saved-search-symbolic", "Find relocated copies", "Ctrl+E",
     "Inspect actual destination files", anywhere, archive},
    {"export", "document-send-symbolic", "Export archive JSONL", "", "Choose a new report file",
     anywhere, archive},
    {"remove", "user-trash-symbolic", "Remove physical copy", "Ctrl+Delete",
     "Archive only. Requires a verified live original and confirmation", anywhere, archive},
    {"integrity", "x-office-calendar-symbolic", "Scheduled integrity checks", "",
     "Review scope and due dates", anywhere, integrity},
    {"log", "view-list-ordered-symbolic", "Activity", "Ctrl+L", "Recent job messages", anywhere,
     jobs},
    {"logfilter", "folder-saved-search-symbolic", "Filter activity", "Ctrl+Shift+L",
     "Set the display level", anywhere, jobs},
    {"logfollow", "go-bottom-symbolic", "Follow latest", "Ctrl+Shift+End", "Resume live messages",
     anywhere, jobs},
    {"sort", "view-sort-ascending-symbolic", "Sort folder", "Ctrl+S",
     "Choose a column and direction", folder, view_count},
    {"sort-name", "view-sort-ascending-symbolic", "Sort by name", "Ctrl+F3",
     "Order the entire result by name", listing, view_count},
    {"sort-size", "view-sort-descending-symbolic", "Sort by size", "Ctrl+F6",
     "Order the entire result by size", listing, view_count},
    {"reverse", "view-sort-descending-symbolic", "Reverse sort", "Ctrl+Shift+S",
     "Keep folders first", listing, view_count},
    {"columns", "view-dual-symbolic", "Column widths", "Ctrl+Alt+C", "Edit one column", listing,
     view_count},
    {"autofit", "zoom-fit-best-symbolic", "Fit visible columns", "Ctrl+Alt+W",
     "Fit columns to loaded rows", listing, view_count},
    {"resetcolumns", "zoom-original-symbolic", "Reset column widths", "Ctrl+Alt+X",
     "Defaults for this tab", listing, view_count},
    {"file", "document-open-symbolic", "File", "", "Open the project and archive controls",
     anywhere, view_count},
    {"appearance", "preferences-desktop-appearance-symbolic", "Appearance", "Ctrl+,",
     "Customize this workspace", anywhere, view_count},
    {"shortcuts", "input-keyboard-symbolic", "Keyboard shortcuts", "",
     "Record, clear or restore shortcuts", anywhere, view_count},
    {"scale", "zoom-in-symbolic", "Text scale", "Ctrl+,", "Enter scale 50 to scale 400", anywhere,
     view_count},
    {"themes", "color-select-symbolic", "Color theme", "Ctrl+Alt+T", "Preview before applying",
     anywhere, view_count},
    {"fonts", "preferences-desktop-font-symbolic", "Monospace font", "Ctrl+Alt+F",
     "Search installed fonts", anywhere, view_count},
    {"explorer", "sidebar-show-symbolic", "Show or hide Project Explorer", "Ctrl+Alt+H",
     "Toggle the project tree", anywhere, view_count},
    {"layout", "view-grid-symbolic", "Layout and group sizes", "Ctrl+Alt+L",
     "Arrange and restore the workspace", anywhere, view_count},
    {"legend", "dialog-information-symbolic", "File status legend", "F1",
     "Symbols, labels and safety", anywhere, view_count},
    {"help", "system-help-symbolic", "Keyboard and safety help", "F1", "Shortcuts for this view",
     anywhere, view_count},
};

/* A source focused in Explorer is not the previous tab's file selection.
 * Keep its UUID through filtering and look it up again at activation. */
static const char *explorer_source(struct page *p)
{
    return p && p->type == commands ? g_object_get_data(G_OBJECT(p->box), "explorer-source") : NULL;
}

static struct page *command_subject(struct page *owner)
{
    return explorer_source(owner) ? owner : cc_subject(owner, FALSE);
}

static const char *reason(const struct command *op, struct page *p)
{
    if (!op || op->need == anywhere) {
        return NULL;
    }
    gboolean list = p && (p->type == files || p->type == search);
    const char *source = explorer_source(p);
    if (source && *source && (op->need == source_view || op->need == subject ||
                              op->need == scope_view)) {
        char **src = lookup(p->desk, source);
        if (!src)
            return "This source is no longer linked to the project";
        if ((op->page == scan || op->need == scope_view) && !g_strcmp0(src[field_count], "missing"))
            return "Locate the missing source catalog first";
        return NULL;
    }
    switch (op->need) {
    case folder:
        return p && p->type == files ? NULL : "Open a folder in Files";
    case listing:
        if (!list || !p->table)
            return "Open Files or Find and wait for the results";
        if (!strcmp(op->name, "mark-all") && (cc_whole_marks(p) || g_hash_table_size(p->marks)))
            return "Clear prior marks first";
        return NULL;
    case markable:
        if (list && cc_visible_selection(p))
            return NULL;
        return "Focus a row in Files or Find";
    case has_marks:
        return list && (cc_whole_marks(p) || g_hash_table_size(p->marks)) ? NULL
                                                                          : "Mark paths first";
    case child_folder:
        return list && cc_visible_selection(p) && cc_listing_folder(p) ? NULL
                                                                       : "Focus a folder first";
    case output_row:
        return cc_output_selection(p) ? NULL : "Focus a row in Virtual output";
    case archive_page:
        return p && p->type == archive && *p->desk->project ? NULL : "Open Archive in a project";
    case subject:
        return p ? NULL : "Open Actions from the view you want to inspect";
    case plannable:
        if (!list)
            return "Open Files or Find";
        if (g_hash_table_size(p->marks) && cc_hidden_marks(p) && !cc_include_hidden(p))
            return "Choose Include hidden or Keep visible only first";
        return cc_whole_marks(p) || g_hash_table_size(p->marks) || cc_visible_selection(p)
                   ? NULL
                   : "Select or mark files and folders first";
    case selected:
        if (list && cc_visible_selection(p) && cc_listing_folder(p) &&
            (!strcmp(op->name, "open") || !strcmp(op->name, "hex")))
            return "Focus a regular file first";
        if (list)
            return cc_visible_selection(p) ? NULL : "Focus a visible file or folder first";
        return p && (p->type == preview || p->type == file_details) && p->selection && *p->selection
                   ? NULL
                   : "Focus a file first";
    case marked:
        if (list && g_hash_table_size(p->marks) && cc_hidden_marks(p) && !cc_include_hidden(p))
            return "Choose Include hidden or Keep visible only first";
        return list && (g_hash_table_size(p->marks) || (cc_whole_marks(p) && cc_whole_count(p)))
                   ? NULL
                   : "Mark paths in Files or Find first";
    case scope_view:
        return cc_usage_transferable(p)
                   ? NULL
                   : "Choose Files, Find, Compare, Virtual output or visible marks";
    case source_view: {
        char **src = p && p->id && *p->id ? lookup(p->desk, p->id) : NULL;
        if (!src)
            return "Choose a source tab first";
        if (op->page == scan && !g_strcmp0(src[field_count], "missing"))
            return "Locate the missing source catalog first";
        return NULL;
    }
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
    /* Select the requested operation on the form. Opening a command never
     * starts a whole-device read or resets the user's other input fields. */
    if (!strcmp(name, "unlink")) {
        cc_review_removal(page);
    } else if (op->page == scan || g_str_has_prefix(name, "verify")) {
        g_autofree char *key = g_strconcat("palette-", name, NULL);
        GtkWidget *control = find_target(page->content, key);
        if (control && gtk_widget_grab_focus(control)) {
            GtkRoot *window = gtk_widget_get_root(control);
            if (GTK_IS_WINDOW(window))
                gtk_window_set_focus_visible(GTK_WINDOW(window), TRUE);
        } else {
            message(d, "This operation is unavailable in the current view.");
        }
    } else if (op->page == archive) {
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

static void run_command(struct desk *d, const struct command *op, struct page *p)
{
    const char *name = op->name;
    const char *source = explorer_source(p);
    if (source && *source) {
        if (op->need == source_view) {
            open_page(op, d, source);
            return;
        }
        if (!strcmp(name, "usage")) {
            show(d, usage, source, main_group);
            return;
        }
        if (!strcmp(name, "stats")) {
            cc_statistics_open(show(d, source_details, source, main_group));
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
    if (!strcmp(name, "new-folder")) {
        output_edit_key(d, GDK_KEY_F7);
    } else if (!strcmp(name, "edit-output") || !strcmp(name, "unplan")) {
        GtkMenuButton *menu = cc_output_selection(p);
        if (menu) {
            gtk_widget_grab_focus(GTK_WIDGET(menu));
            gtk_menu_button_popup(menu);
            if (!strcmp(name, "unplan")) {
                GtkPopover *popup = gtk_menu_button_get_popover(menu);
                GtkWidget *remove = g_object_get_data(G_OBJECT(popup), "remove");
                if (remove)
                    gtk_widget_grab_focus(remove);
            }
        }
    } else if (!strcmp(name, "archive-move") || !strcmp(name, "archive-folder")) {
        GtkExpander *panel = g_object_get_data(G_OBJECT(p->box), "manage");
        if (panel) {
            gtk_expander_set_expanded(panel, TRUE);
            gtk_widget_grab_focus(g_object_get_data(G_OBJECT(p->box), "actual"));
        }
    } else if (!strcmp(name, "file")) {
        cc_file_page(cc_file_tab(d));
    } else if (!strcmp(name, "shortcuts")) {
        cc_open_appearance(d, "shortcuts");
    } else if (!strcmp(name, "appearance") || !strcmp(name, "scale") || !strcmp(name, "themes") ||
               !strcmp(name, "fonts")) {
        cc_open_appearance(d, !strcmp(name, "themes")  ? "palette"
                              : !strcmp(name, "fonts") ? "font"
                                                       : "scale");
    } else if (!strcmp(name, "help") || !strcmp(name, "legend")) {
        if (!strcmp(name, "legend") && p && p->table && (p->type == files || p->type == search))
            gtk_menu_button_popup(g_object_get_data(G_OBJECT(p->actions), "legend-button"));
        else
            g_signal_emit_by_name(d->help_button, "clicked");
    } else if (!strcmp(name, "explorer")) {
        cc_toggle_explorer(d);
    } else if (!strcmp(name, "layout") || !strcmp(name, "sort")) {
        const char *role = !strcmp(name, "sort") ? "folder-sort" : "layout-button";
        cc_toolbar_popup(g_object_get_data(G_OBJECT(d->window), role));
    } else if (p && !strcmp(name, "refresh")) {
        GtkWidget *menu = find_target(p->header, "folder-watch");
        if (menu) {
            gtk_menu_button_popup(GTK_MENU_BUTTON(menu));
        }
    } else if (p && !strcmp(name, "usage")) {
        cc_inspect_usage(p);
    } else if (p && !strcmp(name, "stats")) {
        cc_statistics_open(p);
    } else if (p && !strcmp(name, "add")) {
        add_selected(p);
    } else if (p && (!strcmp(name, "review") || !strcmp(name, "unreview"))) {
        cc_review_selection(p, !strcmp(name, "review"));
    } else if (p && !strcmp(name, "toggle-review")) {
        review_action(p, "review", "toggle");
    } else if (p && (!strcmp(name, "reject") || !strcmp(name, "restore"))) {
        review_action(p, "reject", !strcmp(name, "reject") ? "on" : "off");
    } else if (p && !strcmp(name, "decisions")) {
        inspect_decisions(NULL, p);
    } else if (p && !strcmp(name, "copy-path")) {
        g_autofree char *path = cc_display_path(p->selection);
        gdk_clipboard_set_text(gtk_widget_get_clipboard(p->box), path);
        message(d, "Copied the displayed relative path.");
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
        cc_hex_selected(p);
    } else if (p && !strcmp(name, "reverse")) {
        cc_reverse_sort(p);
    } else if (p && !strcmp(name, "resetcolumns")) {
        cc_reset_columns(p);
    } else if (p && (!strcmp(name, "columns") || !strcmp(name, "autofit"))) {
        cc_columns(p, !strcmp(name, "autofit"));
    } else if (p) {
        cc_listing_command(p, name);
    }
}

gboolean cc_shortcut_command(struct desk *d, struct page *origin, const char *command)
{
    if ((!d->project || !*d->project) && strcmp(command, "shortcuts"))
        return FALSE;
    /* The original shortcut ID "mark-page" means invert visible rows.
     * The F9 command with this spelling has always meant mark visible rows. */
    if (!strcmp(command, "mark-visible"))
        command = "mark-page";
    for (guint i = 0; i < G_N_ELEMENTS(actions); ++i) {
        const struct command *op = actions + i;
        if (strcmp(op->name, command))
            continue;
        if (origin && origin->type == commands)
            origin = command_subject(origin);
        const char *why = reason(op, origin);
        if (why)
            message(d, why);
        else
            run_command(d, op, origin);
        return TRUE;
    }
    return FALSE;
}

static const char *binding(struct desk *d, const struct command *op)
{
    if (*op->shortcut)
        return cc_shortcut_label(d, op->shortcut);
    if (!strcmp(op->name, "mark-page"))
        return cc_shortcut_label(d, "mark-visible");
    const char *shortcut = cc_shortcut_label(d, op->name);
    return strcmp(shortcut, op->name) ? shortcut : "";
}

static void invoke_item(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const struct command *op = g_object_get_data(G_OBJECT(button), "command");
    const char *why = reason(op, p);
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    if (why)
        message(p->desk, why);
    else
        run_command(p->desk, op, p);
}

static void append_items(GtkWidget *body, struct page *p, const char *names)
{
    g_auto(GStrv) verbs = g_strsplit(names, " ", -1);
    for (char **verb = verbs; *verb; ++verb) {
        for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
            const struct command *op = actions + i;
            if (strcmp(op->name, *verb))
                continue;
            const char *key = binding(p->desk, op);
            const char *title = op->label_text;
            if (!strcmp(*verb, "add") && (cc_whole_marks(p) || g_hash_table_size(p->marks)))
                title = "Review marked batch in plan";
            g_autofree char *text = *key ? g_strconcat(title, "    ", key, NULL) : g_strdup(title);
            GtkWidget *b = action(body, text, "link", G_CALLBACK(invoke_item), p);
            cc_button_icon(b, op->icon);
            g_object_set_data(G_OBJECT(b), "command", (gpointer)op);
            const char *why = reason(op, p);
            gtk_widget_set_tooltip_text(b, why ? why : op->effect);
            gtk_widget_set_sensitive(b, !why);
            break;
        }
    }
}

/* Archive and output rows already own the verified path, source and any
 * revision token. Forward only to controls in this exact row. */
static void invoke_control(GtkWidget *button, GtkWidget *control)
{
    g_object_ref(control);
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
    if (gtk_widget_get_root(control) && gtk_widget_is_sensitive(control))
        g_signal_emit_by_name(control, "clicked");
    g_object_unref(control);
}

static void row_controls(GtkWidget *box, GtkWidget *line)
{
    for (GtkWidget *w = gtk_widget_get_first_child(line); w; w = gtk_widget_get_next_sibling(w)) {
        if (!GTK_IS_BUTTON(w))
            continue;
        const char *title = g_object_get_data(G_OBJECT(w), "open-output");
        if (!title)
            title = g_object_get_data(G_OBJECT(w), "uuid") ? "Browse originals"
                                                           : gtk_button_get_label(GTK_BUTTON(w));
        if (!title)
            continue;
        GtkWidget *item = action(box, title, "link", NULL, NULL);
        cc_button_icon(item, "go-next-symbolic");
        g_signal_connect_object(item, "clicked", G_CALLBACK(invoke_control), w, 0);
        gtk_widget_set_sensitive(item, gtk_widget_is_sensitive(w));
    }
}

static void copy_path(GtkWidget *button, gpointer data)
{
    (void)data;
    const char *path = g_object_get_data(G_OBJECT(button), "display-path");
    gdk_clipboard_set_text(gtk_widget_get_clipboard(button), path);
    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
}

static void release_popup(GtkWidget *popup, gpointer data)
{
    (void)data;
    gtk_widget_unparent(popup);
}

/* The surrounding scrolled window also handles arrows. Give them to the
 * menu first so the focus follows the visible choice at every text scale. */
static gboolean row_menu_key(GtkEventControllerKey *keys, guint key, guint code,
                             GdkModifierType state, gpointer unused)
{
    (void)code;
    (void)unused;
    if (state & gtk_accelerator_get_default_mod_mask())
        return FALSE;
    GtkWidget *popup = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    if (key == GDK_KEY_Escape) {
        GtkWidget *line = gtk_widget_get_parent(popup);
        GtkWidget *origin = g_object_get_data(G_OBJECT(line), "name-button");
        if (!origin)
            origin = g_object_get_data(G_OBJECT(line), "output-edit");
        g_autoptr(GtkWidget) focus = g_object_ref(origin ? origin : line);
        gtk_popover_popdown(GTK_POPOVER(popup));
        if (gtk_widget_get_mapped(focus))
            gtk_widget_grab_focus(focus);
        return TRUE;
    }
    if (key != GDK_KEY_Up && key != GDK_KEY_Down && key != GDK_KEY_Home && key != GDK_KEY_End)
        return FALSE;
    GtkWidget *body = cc_menu_get_content(popup);
    GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(popup));
    gboolean reverse = key == GDK_KEY_Up || key == GDK_KEY_End;
    GtkWidget *first = NULL;
    gboolean next = key == GDK_KEY_Home || key == GDK_KEY_End;
    for (GtkWidget *w = reverse ? gtk_widget_get_last_child(body) : gtk_widget_get_first_child(body);
         w; w = reverse ? gtk_widget_get_prev_sibling(w) : gtk_widget_get_next_sibling(w)) {
        if (!GTK_IS_BUTTON(w) || !gtk_widget_is_sensitive(w) || !gtk_widget_get_visible(w))
            continue;
        if (!first)
            first = w;
        if (next)
            return gtk_widget_grab_focus(w);
        next = w == focus;
    }
    return first && gtk_widget_grab_focus(first);
}

static void row_menu(GtkWidget *line, struct page *p, double x, double y)
{
    if (!gtk_widget_get_mapped(line) || p->desk->closing)
        return;
    gboolean listing_row = p->type == files || p->type == search;
    if (listing_row && !cc_row_visible(line)) {
        message(p->desk, "Focus a visible file or folder first");
        return;
    }
    GtkWidget *body = column(NULL, 2);
    if (listing_row) {
        cc_focus_listing_item(p, line);
        g_autofree char *path = cc_display_path(p->selection);
        GtkWidget *title = caption(body, "strong", "%s", path);
        gtk_label_set_max_width_chars(GTK_LABEL(title), 36);
        gtk_widget_set_tooltip_text(title, path);
        append_items(body, p, cc_listing_folder(p) ? "enter details copy-path"
                                                     : "preview details hex open copy-path");
        put(body, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
        append_items(body, p, "toggle-mark selection add tree");
        if (cc_whole_marks(p) || g_hash_table_size(p->marks))
            append_items(body, p, "review unreview clear-marks");
        else
            append_items(body, p, "mark-all");
        put(body, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
        append_items(body, p, "usage stats decisions toggle-review reject restore");
        if (p->type == files)
            append_items(body, p, "history");
    } else {
        GtkWidget *edit = g_object_get_data(G_OBJECT(line), "output-edit");
        if (edit)
            gtk_widget_grab_focus(edit);
        else
            gtk_widget_grab_focus(line);
        caption(body, "strong", "%s", edit ? "Virtual output" : "Archive");
        row_controls(body, line);
        if (edit)
            append_items(body, p, "edit-output unplan new-folder stats usage");
        else {
            const char *path = g_object_get_data(G_OBJECT(line), "archive-row");
            if (path) {
                GtkWidget *copy =
                    action(body, "Copy displayed path", "link", G_CALLBACK(copy_path), NULL);
                cc_button_icon(copy, "edit-copy-symbolic");
                g_object_set_data_full(G_OBJECT(copy), "display-path", g_strdup(path), g_free);
            }
        }
    }
    GtkWidget *popup = gtk_popover_new();
    gtk_widget_set_parent(popup, line);
    GdkRectangle anchor = {(int)x, (int)y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(popup), &anchor);
    gtk_popover_set_has_arrow(GTK_POPOVER(popup), FALSE);
    cc_menu_content(popup, body);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(row_menu_key), NULL);
    gtk_widget_add_controller(popup, keys);
    g_signal_connect(popup, "closed", G_CALLBACK(release_popup), NULL);
    gtk_popover_popup(GTK_POPOVER(popup));
}

static gboolean menu_key(GtkEventControllerKey *keys, guint key, guint code, GdkModifierType state,
                         gpointer data)
{
    (void)code;
    if (key != GDK_KEY_Menu &&
        (key != GDK_KEY_F10 || (state & gtk_accelerator_get_default_mod_mask()) != GDK_SHIFT_MASK))
        return FALSE;
    GtkWidget *line = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(line));
    if (!focus || gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER))
        return FALSE;
    graphene_rect_t pos;
    double x = gtk_widget_compute_bounds(focus, line, &pos) ? pos.origin.x + 12 : 12;
    row_menu(line, data, x, gtk_widget_get_height(line) / 2.);
    return TRUE;
}

static void row_click(GtkGestureClick *gesture, int count, double x, double y, gpointer data)
{
    if (count != 1)
        return;
    GtkWidget *line = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    row_menu(line, data, x, y);
}

void cc_row_context(GtkWidget *line, struct page *p)
{
    if (p->type == archive)
        gtk_widget_set_focusable(line, TRUE);
    GtkGesture *right = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right), GDK_BUTTON_SECONDARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(right), GTK_PHASE_CAPTURE);
    g_signal_connect(right, "pressed", G_CALLBACK(row_click), p);
    gtk_widget_add_controller(line, GTK_EVENT_CONTROLLER(right));
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(menu_key), p);
    gtk_widget_add_controller(line, keys);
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
    struct page *p = command_subject(owner);
    const char *why = reason(op, p);
    if (why) {
        gtk_label_set_text(GTK_LABEL(owner->summary), why);
        return;
    }
    if (id) {
        char **source = lookup(d, id);
        if (source)
            show(d, !g_strcmp0(source[field_count], "missing") ? scan : files, id, main_group);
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
    if (op->page == view_count && p != owner)
        p = cc_subject(owner, TRUE);
    run_command(d, op, p);
}

static void append_command(struct page *p, const char *why, const struct command *op,
                           const char *id, const char *title, const char *tip)
{
    GtkListBox *box = g_object_get_data(G_OBJECT(p->entry), "list");
    GtkWidget *item = gtk_list_box_row_new();
    GtkWidget *band = row(NULL, 12);
    gtk_widget_add_css_class(band, "band");
    GtkWidget *icon = put(band, cc_icon(op ? op->icon : "folder-symbolic"), "command-icon");
    gtk_widget_set_sensitive(icon, !why);
    GtkWidget *content = stretch(column(band, 3));
    GtkWidget *line = row(content, 10);
    GtkWidget *heading = stretch(caption(line, "strong", "%s", title));
    /* Keep shortcut and command on the same baseline. The description
     * below wraps independently, even with large text in a narrow split. */
    gtk_label_set_single_line_mode(GTK_LABEL(heading), TRUE);
    if (op) {
        const char *shortcut = binding(p->desk, op);
        if (*shortcut)
            gtk_widget_set_valign(caption(line, "shortcut", "%s", shortcut), GTK_ALIGN_CENTER);
        caption(line, "mono", "%s", op->name);
        g_object_set_data(G_OBJECT(item), "command", (gpointer)op);
    } else {
        g_object_set_data_full(G_OBJECT(item), "id", g_strdup(id), g_free);
    }
    g_autofree char *context = why ? g_strdup_printf("%s    /    %s", why, tip) : NULL;
    const char *description_text = context ? context : tip;
    GtkWidget *description = caption(content, why ? "gold" : "sub", "%s", description_text);
    gtk_label_set_wrap(GTK_LABEL(description), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(description), PANGO_ELLIPSIZE_NONE);
    if (op)
        g_object_set_data(G_OBJECT(item), "action-name", (gpointer)op->name);
    gtk_widget_set_tooltip_text(item, description_text);
    gtk_accessible_update_property(GTK_ACCESSIBLE(item), GTK_ACCESSIBLE_PROPERTY_LABEL, title,
                                   GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, description_text, -1);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item), band);
    gtk_list_box_append(box, item);
}

static void filter(GtkEditable *entry, gpointer data)
{
    struct page *p = data;
    struct page *origin = command_subject(p);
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
            append_command(p, reason(op, origin), op, NULL, op->label_text, op->effect);
            exact = TRUE;
            break;
        }
    }
    if (!typed || !exact) {
        /* Lead with usable actions. Explicit command names still win, even
         * when the answer is an explanation of the required context. */
        const char *deferred[G_N_ELEMENTS(actions)] = {0};
        for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
            const struct command *op = actions + i;
            if (!strcmp(op->name, query) ||
                (!strcmp(op->name, "scale") && g_str_has_prefix(query, "scale "))) {
                continue;
            }
            const char *shortcut = binding(p->desk, op);
            g_autofree char *line = g_strjoin(" ", op->label_text, shortcut, op->effect, NULL);
            g_autofree char *lower = g_utf8_casefold(line, -1);
            if (strstr(op->name, query) || (!typed && strstr(lower, query))) {
                deferred[i] = reason(op, origin);
                if (!deferred[i])
                    append_command(p, NULL, op, NULL, op->label_text, op->effect);
            }
        }
        for (guint i = 0; !typed && i < p->desk->sources->len; i++) {
            char **src = g_ptr_array_index(p->desk->sources, i);
            gboolean missing = !g_strcmp0(src[field_count], "missing");
            g_autofree char *line = g_strdup_printf("%s    /    %s    /    %.8s",
                                                    missing ? "Locate catalog" : "Files",
                                                    src[label], src[uuid]);
            g_autofree char *lower = g_utf8_casefold(line, -1);
            if (strstr(lower, query)) {
                append_command(p, NULL, NULL, src[uuid], line,
                               missing ? "Locate the missing source catalog" : "Open the saved catalog");
            }
        }
        for (guint i = 0; i < G_N_ELEMENTS(actions); ++i) {
            const struct command *op = actions + i;
            if (deferred[i])
                append_command(p, deferred[i], op, NULL, op->label_text, op->effect);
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
    struct page *origin = command_subject(p);
    gboolean typed = g_object_get_data(G_OBJECT(p->box), "typed") != NULL;
    caption(p->header, "strong", "%s    /    %s", typed ? "Command" : "Actions", d->name);
    if (origin == p) {
        const char *source = explorer_source(p);
        char **src = lookup(d, source);
        caption(p->header, "mono", "Project Explorer   %s   %.8s", src ? src[label] : "", source);
    } else if (origin) {
        gboolean inspector = origin->type == preview || origin->type == file_details;
        const char *id = inspector ? origin->path
                         : origin->selection_id && *origin->selection_id ? origin->selection_id
                                                                         : origin->id;
        char **src = lookup(d, id);
        const char *name =
            origin->selection && *origin->selection ? origin->selection : origin->path;
        g_autofree char *path = cc_display_path(name ? name : "");
        guint64 count = cc_whole_marks(origin) ? cc_whole_count(origin)
                                               : g_hash_table_size(origin->marks);
        caption(p->header, "mono", "%s   %s   %s   /   %" G_GUINT64_FORMAT " marks",
                cc_view_name(origin->type), src ? src[label] : "", path, count);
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
