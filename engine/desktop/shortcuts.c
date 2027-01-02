#include "shortcuts.h"
#include "ui.h"
#include <string.h>

/* Persist stable command identifiers, never display labels or array indexes.
 * Existing context-sensitive keys continue to use their original handlers.
 * Commands without a built-in accelerator use the same path as Actions. */
#define C GDK_CONTROL_MASK
#define A GDK_ALT_MASK
#define S GDK_SHIFT_MASK
#define B(id, group, name, label, key, mods) {id, group, name, label, GDK_KEY_##key, mods}
#define U(id, group, name) {id, group, name, "", 0, 0}
static const struct cc_shortcut_spec bindings[] = {
    B("help", "Workspace", "Keyboard and safety help", "F1", F1, 0),
    B("actions", "Workspace", "Search actions", "F2", F2, 0),
    B("command", "Workspace", "Type a command", "F9", F9, 0),
    B("exit", "Workspace", "Save and exit", "F10", F10, 0),
    U("file", "Workspace", "Open File tab"),
    B("find", "Workspace", "Find files", "Ctrl+K", k, C),
    B("balance", "Workspace", "Project balance", "Ctrl+B", b, C),
    B("appearance", "Workspace", "Appearance", "Ctrl+,", comma, C),
    U("shortcuts", "Workspace", "Keyboard shortcuts"),
    B("themes", "Workspace", "Color theme", "Ctrl+Alt+T", t, C | A),
    B("fonts", "Workspace", "Typeface", "Ctrl+Alt+F", f, C | A),
    B("zoom-in", "Workspace", "Increase text size", "Ctrl++", plus, C),
    B("zoom-out", "Workspace", "Decrease text size", "Ctrl+-", minus, C),
    B("zoom-reset", "Workspace", "Reset text size", "Ctrl+0", 0, C),
    B("save", "Workspace", "Save workspace", "Ctrl+Alt+S", s, C | A),
    B("storage", "Workspace", "Project and catalog sizes", "Ctrl+Alt+I", i, C | A),
    B("explorer", "Workspace", "Show or hide Explorer", "Ctrl+Alt+H", h, C | A),
    B("focus-tree", "Workspace", "Focus Explorer", "Ctrl+Alt+J", j, C | A),
    B("move-tree", "Workspace", "Move Explorer", "Ctrl+Alt+E", e, C | A),
    B("source-folder", "Workspace", "Choose source folder", "Alt+S", s, A),
    B("target-folder", "Workspace", "Choose archive or copy target", "Alt+D", d, A),
    B("recent", "Tabs", "Recent tab", "Ctrl+Tab", Tab, C),
    B("previous", "Tabs", "Previous tab", "Ctrl+Shift+Tab", Tab, C | S),
    B("pin", "Tabs", "Pin or unpin tab", "Ctrl+Alt+P", p, C | A),
    B("close", "Tabs", "Close tab", "Ctrl+W", w, C),
    B("reopen", "Tabs", "Reopen closed tab", "Ctrl+Shift+T", t, C | S),
    B("move", "Tabs", "Move tab to next group", "Ctrl+M", m, C),
    B("float", "Tabs", "Float or dock group", "Ctrl+Shift+M", m, C | S),
    B("layout", "Layout", "Group sizes", "Ctrl+Alt+L", l, C | A),
    B("layout-name", "Layout", "Save a named layout", "Ctrl+Alt+N", n, C | A),
    B("split-left", "Layout", "Split left", "Ctrl+Alt+Left", Left, C | A),
    B("split-right", "Layout", "Split right", "Ctrl+Alt+Right", Right, C | A),
    B("split-up", "Layout", "Split above", "Ctrl+Alt+Up", Up, C | A),
    B("split-down", "Layout", "Split below", "Ctrl+Alt+Down", Down, C | A),
    B("maximize", "Layout", "Maximize or restore group", "Ctrl+Alt+Space", space, C | A),
    B("merge", "Layout", "Merge group", "Ctrl+Alt+Return", Return, C | A),
    B("next-group", "Layout", "Next group or scroll inspector down", "Ctrl+Alt+PgDn", Page_Down, C | A),
    B("prev-group", "Layout", "Previous group or scroll inspector up", "Ctrl+Alt+PgUp", Page_Up, C | A),
    B("lock", "Layout", "Lock or unlock group", "Ctrl+Alt+G", g, C | A),
    B("undo-layout", "Layout", "Undo layout change", "Ctrl+Alt+Z", z, C | A),
    B("reset-layout", "Layout", "Reset arrangement", "Ctrl+Alt+R", r, C | A),
    B("reset-sizes", "Layout", "Reset pane sizes", "Ctrl+Alt+0", 0, C | A),
    B("preview", "Files", "Preview or reveal", "F3", F3, 0),
    B("open", "Files", "Open in default application", "Ctrl+Enter", Return, C),
    B("details", "Files", "Details and locations", "Ctrl+D", d, C),
    B("hex", "Files", "Hex view", "Ctrl+X", x, C),
    U("copy-path", "Files", "Copy displayed path"),
    U("decisions", "Files", "Inspect decisions"),
    B("add", "Files", "Add to plan", "F5", F5, 0),
    B("tree", "Files", "Add complete tree", "Ctrl+F5", F5, C),
    B("plan", "Files", "Switch between Files and output", "Tab", Tab, 0),
    B("toggle-review", "Files", "Toggle reviewed", "Ctrl+P", p, C),
    U("review", "Files", "Mark reviewed"),
    U("unreview", "Files", "Mark unreviewed"),
    B("reject", "Files", "Reject in project", "F8", F8, 0),
    B("restore", "Files", "Restore eligibility", "Shift+F8", F8, S),
    B("mark", "Files", "Mark and advance", "Insert", Insert, 0),
    U("selection", "Files", "Selection menu"),
    U("mark-visible", "Files", "Mark visible rows"),
    U("mark-all", "Files", "Mark all matching results"),
    U("clear-marks", "Files", "Clear marks"),
    B("mark-page", "Files", "Invert visible rows", "*", asterisk, 0),
    B("filter", "Files", "Filter eligible files", "Ctrl+F", f, C),
    B("name", "Files", "Filter by name", "/", slash, 0),
    B("path", "Files", "Go to folder", "Ctrl+G", g, C),
    B("sort", "Files", "Sort folder or save workspace", "Ctrl+S", s, C),
    B("reverse", "Files", "Reverse sort", "Ctrl+Shift+S", s, C | S),
    B("sort-name", "Files", "Sort by name", "Ctrl+F3", F3, C),
    B("sort-size", "Files", "Sort by size", "Ctrl+F6", F6, C),
    B("date", "Files", "Switch date column", "Ctrl+T", t, C),
    B("page-up", "Files", "Scroll up one screen", "Ctrl+PgUp", Page_Up, C),
    B("page-down", "Files", "Scroll down one screen", "Ctrl+PgDn", Page_Down, C),
    B("pan-left", "Files", "Pan left or go back", "Alt+Left", Left, A),
    B("pan-right", "Files", "Pan right", "Alt+Right", Right, A),
    B("back", "Files", "Previous folder", "Alt+Shift+Left", Left, A | S),
    B("forward", "Files", "Next folder", "Alt+Shift+Right", Right, A | S),
    B("columns", "Files", "Column widths", "Ctrl+Alt+C", c, C | A),
    B("autofit", "Files", "Fit visible columns", "Ctrl+Alt+W", w, C | A),
    B("resetcolumns", "Files", "Reset column widths", "Ctrl+Alt+X", x, C | A),
    U("refresh", "Files", "Refresh folder"),
    B("scan", "Sources", "Incremental scan or reload", "Ctrl+R", r, C),
    B("fullscan", "Sources", "Rehash source", "Ctrl+Shift+R", r, C | S),
    U("newsource", "Sources", "Add source or catalog"),
    U("verify", "Sources", "Verify source database"),
    U("exclude", "Sources", "Review catalog exclusions"),
    U("unlink", "Sources", "Review source removal"),
    B("usage", "Inspect", "Disk Usage", "Ctrl+Shift+B", b, C | S),
    B("usage-root", "Inspect", "Usage root", "Ctrl+Home", Home, C),
    B("stats", "Inspect", "Statistics", "Ctrl+Alt+B", b, C | A),
    U("compare", "Inspect", "Compare sources"),
    U("capacity", "Inspect", "Capacity Planner"),
    U("analysis", "Inspect", "Analysis"),
    U("curation", "Inspect", "Project decisions and coverage"),
    U("collections", "Inspect", "Collections and tags"),
    B("edit-output", "Output", "Move or rename", "F6", F6, 0),
    B("new-folder", "Output", "New folder", "F7", F7, 0),
    U("unplan", "Output", "Review plan removal"),
    U("copy", "Output", "Compile and copy jobs"),
    U("verifyproject", "Output", "Verify project database"),
    B("log", "Activity", "Show or hide activity", "Ctrl+L", l, C),
    B("logfilter", "Activity", "Filter activity", "Ctrl+Shift+L", l, C | S),
    B("logfocus", "Activity", "Focus activity", "Ctrl+Shift+D", d, C | S),
    B("logfollow", "Activity", "Follow latest", "Ctrl+Shift+End", End, C | S),
    B("history", "Archive", "Original paths", "Ctrl+H", h, C),
    B("audit", "Archive", "Audit destination", "Ctrl+A", a, C),
    B("reconcile", "Archive", "Find relocated copies", "Ctrl+E", e, C),
    B("remove", "Archive", "Review physical removal", "Ctrl+Delete", Delete, C),
    U("export", "Archive", "Export archive JSONL"),
    U("integrity", "Archive", "Scheduled integrity checks"),
    U("verifyarchive", "Archive", "Verify archive database"),
    B("new-project", "Home", "New project", "Ctrl+N", n, C),
    B("open-project", "Home", "Open project or project menu", "Ctrl+O", o, C),
    B("index-source", "Home", "Index source", "Ctrl+1", 1, C),
    B("open-catalog", "Home", "Open catalog", "Ctrl+2", 2, C),
    B("open-archive", "Home", "Open archive", "Ctrl+3", 3, C),
};
#undef B
#undef U
G_STATIC_ASSERT(G_N_ELEMENTS(bindings) <= CC_BINDING_LIMIT);

const struct cc_shortcut_spec *cc_shortcut_defaults(gsize *length)
{
    *length = G_N_ELEMENTS(bindings);
    return bindings;
}

static const char *label_at(const struct desk *d, guint i)
{
    return d && d->shortcuts[i].key ? d->shortcuts[i].label : bindings[i].label;
}

const char *cc_shortcut_label(const struct desk *d, const char *standard)
{
    if (*standard) {
        for (guint i = 0; i < G_N_ELEMENTS(bindings); ++i) {
            if (!strcmp(standard, bindings[i].label) || !strcmp(standard, bindings[i].id))
                return label_at(d, i);
        }
    }
    return standard;
}

static void normalize(guint *key, GdkModifierType *mods)
{
    *mods &= gtk_accelerator_get_default_mod_mask();
    *key = gdk_keyval_to_lower(*key);
    if (*key == GDK_KEY_ISO_Left_Tab) {
        *key = GDK_KEY_Tab;
        *mods |= S;
    } else if (*key == GDK_KEY_KP_Enter) {
        *key = GDK_KEY_Return;
    } else if (*key >= GDK_KEY_KP_0 && *key <= GDK_KEY_KP_9) {
        *key += GDK_KEY_0 - GDK_KEY_KP_0;
    } else if (*key == GDK_KEY_KP_Multiply || *key == GDK_KEY_asterisk) {
        *key = GDK_KEY_asterisk;
        *mods &= ~S;
    } else if (*key == GDK_KEY_KP_Add || *key == GDK_KEY_plus ||
               (*key == GDK_KEY_equal && (*mods & C))) {
        *key = GDK_KEY_plus;
        *mods &= ~S;
    } else if (*key == GDK_KEY_KP_Subtract) {
        *key = GDK_KEY_minus;
    }
}

static gboolean permitted(guint key, GdkModifierType mods)
{
    if (mods & ~(C | S | A) || key == GDK_KEY_Escape || (key == GDK_KEY_F10 && mods == S))
        return FALSE;
    if (key >= GDK_KEY_F1 && key <= GDK_KEY_F24)
        return TRUE;
    if (!mods)
        return key == GDK_KEY_Insert || key == GDK_KEY_slash || key == GDK_KEY_asterisk ||
               key == GDK_KEY_Tab;
    if (!(mods & (C | A)))
        return FALSE;
    if (key == GDK_KEY_Tab)
        return (mods & ~S) == C;
    if (key == GDK_KEY_Return || key == GDK_KEY_Insert || key == GDK_KEY_Delete ||
        key == GDK_KEY_BackSpace || (key >= GDK_KEY_Home && key <= GDK_KEY_End))
        return TRUE;
    gunichar c = gdk_keyval_to_unicode(key);
    return c && g_unichar_isprint(c) && gdk_keyval_name(key);
}

static void assign(struct cc_binding *map, guint i, guint key, GdkModifierType mods)
{
    struct cc_binding *entry = &map[i];
    *entry = (struct cc_binding){0};
    if (key == bindings[i].key && mods == bindings[i].mods)
        return;
    entry->key = key ? key : GDK_KEY_VoidSymbol;
    entry->modifiers = mods;
    if (key) {
        g_autofree char *text = gtk_accelerator_get_label(key, mods);
        g_strlcpy(entry->label, text, sizeof(entry->label));
    }
}

static int match(const struct cc_binding *map, guint key, GdkModifierType mods, int skip)
{
    if (!key || key == GDK_KEY_VoidSymbol)
        return -1;
    for (guint i = 0; i < G_N_ELEMENTS(bindings); ++i) {
        if ((int)i == skip)
            continue;
        if (map && map[i].key) {
            if (map[i].key == key && map[i].modifiers == mods)
                return i;
        } else if (bindings[i].key == key && bindings[i].mods == mods) {
            return i;
        }
    }
    return -1;
}

gboolean cc_shortcut_custom(const struct desk *d, guint key, GdkModifierType state)
{
    normalize(&key, &state);
    int i = match(d->shortcuts, key, state, -1);
    return i >= 0 && d->shortcuts[i].key;
}

gboolean cc_shortcut_resolve(const struct desk *d, guint *key, GdkModifierType *state,
                             gboolean editing, const char **command)
{
    guint physical = *key;
    GdkModifierType mods = *state;
    *command = NULL;
    normalize(&physical, &mods);
    if (mods & ~(C | A | S))
        return FALSE;
    int i = match(d->shortcuts, physical, mods, -1);
    if (i < 0) {
        /* Do not fall through to a permissive legacy handler for a cleared
         * key, an unassigned function key or an extra modifier. */
        if (match(NULL, physical, mods, -1) >= 0 ||
            (physical >= GDK_KEY_F1 && physical <= GDK_KEY_F24))
            return FALSE;
        return !(mods & C) || physical == GDK_KEY_Escape;
    }
    const struct cc_shortcut_spec *def = bindings + i;
    if (editing) {
        if (!(mods & (A | C)) && !(physical >= GDK_KEY_F1 && physical <= GDK_KEY_F24))
            return FALSE;
        if ((mods & (A | C)) == C &&
            (physical == GDK_KEY_a || physical == GDK_KEY_c || physical == GDK_KEY_x ||
             physical == GDK_KEY_v || physical == GDK_KEY_z || physical == GDK_KEY_y ||
             physical == GDK_KEY_u || physical == GDK_KEY_BackSpace || physical == GDK_KEY_Delete ||
             (physical >= GDK_KEY_Home && physical <= GDK_KEY_End)))
            return FALSE;
        /* Ordering checks the applied query before refreshing the view.
         * Resetting widths only updates the existing columns in place.
         * Selection operations must never act behind an editor. */
        gboolean ordering = !strcmp(def->id, "sort") || !strcmp(def->id, "reverse") ||
                            !strcmp(def->id, "sort-name") || !strcmp(def->id, "sort-size") ||
                            !strcmp(def->id, "date") || !strcmp(def->id, "path");
        if ((!strcmp(def->group, "Files") && !ordering && strcmp(def->id, "resetcolumns")) ||
            !strcmp(def->group, "Sources") || !strcmp(def->group, "Archive"))
            return FALSE;
    }
    if (!def->key) {
        *key = 0;
        *state = 0;
        *command = def->id;
    } else {
        *key = def->key;
        *state = def->mods;
    }
    return TRUE;
}

void cc_shortcuts_save(const struct desk *d, GKeyFile *key)
{
    g_auto(GStrv) lines = g_new0(char *, G_N_ELEMENTS(bindings) + 1);
    gsize n = 0;
    for (guint i = 0; i < G_N_ELEMENTS(bindings); ++i) {
        const struct cc_binding *entry = d->shortcuts + i;
        if (!entry->key)
            continue;
        g_autofree char *accel = entry->key == GDK_KEY_VoidSymbol
                                     ? g_strdup("")
                                     : gtk_accelerator_name(entry->key, entry->modifiers);
        lines[n++] = g_strconcat(bindings[i].id, "=", accel, NULL);
    }
    g_key_file_set_string_list(key, "ui", "shortcuts", (const char *const *)lines, n);
}

gboolean cc_shortcuts_load(struct desk *d, GKeyFile *key)
{
    struct cc_binding map[CC_BINDING_LIMIT] = {0};
    gboolean seen[CC_BINDING_LIMIT] = {0};
    if (g_key_file_has_key(key, "ui", "shortcuts", NULL)) {
        gsize n = 0;
        g_auto(GStrv) lines = g_key_file_get_string_list(key, "ui", "shortcuts", &n, NULL);
        if (!lines || n > G_N_ELEMENTS(bindings))
            return FALSE;
        for (gsize j = 0; j < n; ++j) {
            char *value = strchr(lines[j], '=');
            if (!value || strlen(value) > 96)
                return FALSE;
            *value++ = 0;
            guint i = 0;
            while (i < G_N_ELEMENTS(bindings) && strcmp(bindings[i].id, lines[j]))
                ++i;
            if (i == G_N_ELEMENTS(bindings) || seen[i])
                return FALSE;
            seen[i] = TRUE;
            guint physical = 0;
            GdkModifierType mods = 0;
            if (*value) {
                if (!gtk_accelerator_parse(value, &physical, &mods))
                    return FALSE;
                normalize(&physical, &mods);
                if (!permitted(physical, mods))
                    return FALSE;
            }
            assign(map, i, physical, mods);
        }
        /* Check the whole proposed map. Swapping two keys is valid in
         * either serialization order, but a collision rejects the lot. */
        for (guint i = 0; i < G_N_ELEMENTS(bindings); ++i)
            if (match(map, map[i].key, map[i].modifiers, i) >= 0)
                return FALSE;
    }
    if (d && memcmp(d->shortcuts, map, sizeof(map))) {
        memcpy(d->shortcuts, map, sizeof(map));
        cc_shortcuts_refresh(d);
    }
    return TRUE;
}

/* Controls own their registrations. Never walk every file cell or reopen a
 * directory when changing an accelerator or rolling back a live preview. */
struct hint {
    GHashTable *registry;
    GtkWidget *widget;
    char *title, *standard;
    enum cc_hint_mode mode;
};

static void release_hint(gpointer data)
{
    struct hint *hint = data;
    g_hash_table_remove(hint->registry, hint);
    g_hash_table_unref(hint->registry);
    g_free(hint->title);
    g_free(hint->standard);
    g_free(hint);
}

static void update_hint(const struct desk *d, const struct hint *hint)
{
    const char *key = cc_shortcut_label(d, hint->standard);
    const char *title = hint->title;
    g_autofree char *text = !*key                          ? g_strdup(title)
                            : hint->mode == CC_HINT_PREFIX ? g_strconcat(key, "    ", title, NULL)
                                                           : g_strconcat(title, "    ", key, NULL);
    if (GTK_IS_LABEL(hint->widget)) {
        gtk_label_set_text(GTK_LABEL(hint->widget), text);
    } else if (GTK_IS_MENU_BUTTON(hint->widget) && hint->mode != CC_HINT_TOOLTIP) {
        gtk_menu_button_set_label(GTK_MENU_BUTTON(hint->widget), text);
    } else if (hint->mode != CC_HINT_TOOLTIP) {
        GtkWidget *child = gtk_button_get_child(GTK_BUTTON(hint->widget));
        if (GTK_IS_BOX(child))
            child = gtk_widget_get_last_child(child);
        if (GTK_IS_LABEL(child))
            gtk_label_set_text(GTK_LABEL(child), text);
    }
    if (hint->mode != CC_HINT_TEXT)
        cc_control_name(hint->widget, text);
}

GtkWidget *cc_shortcut_hint(struct desk *d, GtkWidget *widget, const char *title,
                            const char *standard, enum cc_hint_mode mode)
{
    if (!d->window) {
        struct hint fallback = {.widget = widget, .title = (char *)title, .standard = (char *)standard,
                                .mode = mode};
        update_hint(d, &fallback);
        return widget;
    }
    GObject *window = G_OBJECT(d->window);
    GHashTable *registry = g_object_get_data(window, "shortcut-hints");
    if (!registry) {
        registry = g_hash_table_new(g_direct_hash, g_direct_equal);
        g_object_set_data_full(window, "shortcut-hints", registry,
                               (GDestroyNotify)g_hash_table_unref);
    }
    struct hint *hint = g_object_get_data(G_OBJECT(widget), "shortcut-hint");
    if (!hint) {
        hint = g_new0(struct hint, 1);
        hint->registry = g_hash_table_ref(registry);
        hint->widget = widget;
        g_hash_table_add(registry, hint);
        g_object_set_data_full(G_OBJECT(widget), "shortcut-hint", hint, release_hint);
    }
    g_free(hint->title);
    g_free(hint->standard);
    hint->title = g_strdup(title);
    hint->standard = g_strdup(standard);
    hint->mode = mode;
    update_hint(d, hint);
    return widget;
}

static void control_hint(GtkWidget *button, const char *title, const char *key, gboolean prefix)
{
    if (!button || !GTK_IS_BUTTON(button))
        return;
    GtkWidget *text = gtk_button_get_child(GTK_BUTTON(button));
    if (GTK_IS_BOX(text))
        text = gtk_widget_get_last_child(text);
    g_autofree char *hint = !*key    ? g_strdup(title)
                            : prefix ? g_strconcat(key, "   ", title, NULL)
                                     : g_strconcat(title, "   ", key, NULL);
    if (GTK_IS_LABEL(text))
        gtk_label_set_text(GTK_LABEL(text), hint);
    cc_control_name(button, hint);
}

void cc_shortcuts_refresh(struct desk *d)
{
    if (!d->window)
        return;
    GObject *window = G_OBJECT(d->window);
    GHashTable *hints = g_object_get_data(window, "shortcut-hints");
    if (hints) {
        GHashTableIter iter;
        gpointer hint;
        g_hash_table_iter_init(&iter, hints);
        while (g_hash_table_iter_next(&iter, &hint, NULL))
            update_hint(d, hint);
    }
    control_hint(g_object_get_data(window, "actions-button"), "Actions", cc_shortcut_label(d, "F2"),
                 FALSE);
    control_hint(g_object_get_data(window, "find-button"), "Find files",
                 cc_shortcut_label(d, "Ctrl+K"), FALSE);
    control_hint(d->help_button, "Help", cc_shortcut_label(d, "F1"), TRUE);
    control_hint(g_object_get_data(window, "file-button"), "File", cc_shortcut_label(d, "file"),
                 FALSE);
    GtkWidget *appearance = g_object_get_data(window, "appearance");
    if (appearance) {
        g_autofree char *hint = g_strconcat("Appearance    ", cc_shortcut_label(d, "Ctrl+,"), NULL);
        cc_control_name(appearance, hint);
    }
    cc_update_destination(d);
    for (int i = 0; i < d->n_groups; ++i) {
        if (!d->books[i])
            continue;
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (p && p->type == commands && p->entry &&
                g_object_get_data(G_OBJECT(p->entry), "list"))
                g_signal_emit_by_name(p->entry, "changed");
        }
    }
}

struct editor {
    struct desk *desk;
    GtkWidget *filter, *record, *clear, *reset, *all, *status, *selection;
    GtkListBox *list;
    GtkLabel *keys[CC_BINDING_LIMIT];
    char *query;
};

static void free_editor(gpointer data)
{
    struct editor *e = data;
    g_free(e->query);
    g_free(e);
}

static int selected(const struct editor *e)
{
    GtkListBoxRow *item = gtk_list_box_get_selected_row(e->list);
    return item ? gtk_list_box_row_get_index(item) : -1;
}

static void notice(struct editor *e, const char *text, gboolean error)
{
    gtk_label_set_text(GTK_LABEL(e->status), text);
    gtk_widget_set_tooltip_text(e->status, text);
    if (error)
        gtk_widget_add_css_class(e->status, "gold");
    else
        gtk_widget_remove_css_class(e->status, "gold");
}

static void stop_recording(struct editor *e)
{
    g_object_set_data(G_OBJECT(e->record), "shortcut-recording", NULL);
    gtk_button_set_label(GTK_BUTTON(e->record), "Record shortcut");
}

static void switched(GtkListBox *list, GtkListBoxRow *item, gpointer data)
{
    (void)list;
    struct editor *e = data;
    int i = item ? gtk_list_box_row_get_index(item) : -1;
    stop_recording(e);
    gtk_widget_set_sensitive(e->clear, i >= 0 && *label_at(e->desk, i));
    gtk_widget_set_sensitive(e->reset, i >= 0 && e->desk->shortcuts[i].key);
    gtk_widget_set_sensitive(e->record, i >= 0);
    if (i < 0) {
        gtk_label_set_text(GTK_LABEL(e->selection), "No matching commands");
        notice(e, "Try another command or shortcut.", FALSE);
        return;
    }
    const struct cc_shortcut_spec *def = bindings + i;
    g_autofree char *line = g_strdup_printf("%s    ·    Default    %s", def->name,
                                            *def->label ? def->label : "Unassigned");
    gtk_label_set_text(GTK_LABEL(e->selection), line);
    gtk_widget_set_tooltip_text(e->selection, line);
    notice(e, "Select a command and record a new shortcut. Apply keeps your changes.", FALSE);
}

static gboolean matches(GtkListBoxRow *row_widget, gpointer data)
{
    struct editor *e = data;
    if (!e->query || !*e->query)
        return TRUE;
    int i = gtk_list_box_row_get_index(row_widget);
    if (i < 0)
        return FALSE;
    const struct cc_shortcut_spec *def = bindings + i;
    g_autofree char *all =
        g_strjoin(" ", def->group, def->name, def->id, def->label, label_at(e->desk, i), NULL);
    g_autofree char *text = g_utf8_casefold(all, -1);
    return strstr(text, e->query) != NULL;
}

static void refilter(GtkEditable *filter, gpointer data)
{
    struct editor *e = data;
    g_free(e->query);
    e->query = g_utf8_casefold(gtk_editable_get_text(filter), -1);
    g_strstrip(e->query);
    gtk_list_box_invalidate_filter(e->list);
    GtkListBoxRow *first = NULL;
    for (guint i = 0; i < G_N_ELEMENTS(bindings); ++i) {
        GtkListBoxRow *item = gtk_list_box_get_row_at_index(e->list, i);
        if (gtk_widget_get_child_visible(GTK_WIDGET(item))) {
            first = item;
            break;
        }
    }
    gtk_list_box_select_row(e->list, first);
    switched(e->list, first, e);
}

static void redraw(struct editor *e)
{
    gboolean changed = FALSE;
    for (guint i = 0; i < G_N_ELEMENTS(bindings); ++i) {
        const char *text = label_at(e->desk, i);
        gtk_label_set_text(e->keys[i], *text ? text : "Unassigned");
        gtk_widget_set_tooltip_text(GTK_WIDGET(e->keys[i]), *text ? text : "Unassigned");
        if (e->desk->shortcuts[i].key) {
            gtk_widget_add_css_class(GTK_WIDGET(e->keys[i]), "mint");
            changed = TRUE;
        } else
            gtk_widget_remove_css_class(GTK_WIDGET(e->keys[i]), "mint");
    }
    gtk_widget_set_sensitive(e->all, changed);
    gtk_list_box_invalidate_filter(e->list);
    GtkListBoxRow *item = gtk_list_box_get_selected_row(e->list);
    if (item && gtk_widget_get_child_visible(GTK_WIDGET(item)))
        switched(e->list, item, e);
    else
        refilter(GTK_EDITABLE(e->filter), e);
}

static void change_binding(struct editor *e, guint key, GdkModifierType mods)
{
    int i = selected(e);
    if (i < 0)
        return;
    int other = match(e->desk->shortcuts, key, mods, i);
    if (other >= 0) {
        g_autofree char *warning =
            g_strdup_printf("%s is already assigned to %s. Clear it there first.",
                            label_at(e->desk, other), bindings[other].name);
        notice(e, warning, TRUE);
        return;
    }
    assign(e->desk->shortcuts, i, key, mods);
    redraw(e);
    cc_shortcuts_refresh(e->desk);
    g_autofree char *status = g_strdup_printf("%s    ·    %s", bindings[i].name,
                                              key ? label_at(e->desk, i) : "Shortcut cleared");
    notice(e, status, FALSE);
}

static void lost_focus(GObject *button, GParamSpec *param, gpointer data)
{
    (void)param;
    struct editor *e = data;
    if (!gtk_widget_has_focus(GTK_WIDGET(button)) &&
        g_object_get_data(button, "shortcut-recording")) {
        stop_recording(e);
        notice(e, "Recording cancelled.", FALSE);
    }
}

static void edit_shortcut(GtkWidget *button, gpointer data)
{
    struct editor *e = data;
    int i = selected(e);
    if (button == e->all) {
        memset(e->desk->shortcuts, 0, sizeof(e->desk->shortcuts));
        redraw(e);
        cc_shortcuts_refresh(e->desk);
        notice(e, "Restored all built-in shortcuts. Apply keeps these changes.", FALSE);
    } else if (i >= 0 && button == e->record) {
        if (g_object_get_data(G_OBJECT(button), "shortcut-recording")) {
            stop_recording(e);
            notice(e, "Recording cancelled.", FALSE);
        } else if (gtk_widget_grab_focus(button)) {
            g_object_set_data(G_OBJECT(button), "shortcut-recording", e);
            gtk_button_set_label(GTK_BUTTON(button), "Stop recording");
            notice(e, "Press your shortcut now. Escape cancels recording.", FALSE);
        }
    } else if (i >= 0 && button == e->clear)
        change_binding(e, 0, 0);
    else if (i >= 0 && button == e->reset)
        change_binding(e, bindings[i].key, bindings[i].mods);
}

gboolean cc_shortcut_record(GtkWidget *focus, guint key, GdkModifierType state)
{
    struct editor *e = focus ? g_object_get_data(G_OBJECT(focus), "shortcut-recording") : NULL;
    if (!e)
        return FALSE;
    if ((key >= GDK_KEY_Shift_L && key <= GDK_KEY_Hyper_R) || key == GDK_KEY_ISO_Level3_Shift)
        return TRUE;
    stop_recording(e);
    normalize(&key, &state);
    if (key == GDK_KEY_Escape)
        notice(e, "Recording cancelled.", FALSE);
    else if (!permitted(key, state))
        notice(e, "Use a function key or a combination with Ctrl or Alt. Escape is reserved.",
               TRUE);
    else
        change_binding(e, key, state);
    return TRUE;
}

void cc_shortcuts_sync(struct page *p)
{
    if (!p)
        return;
    struct editor *e = g_object_get_data(G_OBJECT(p->box), "shortcut-editor");
    if (e)
        redraw(e);
}

/* GtkViewport preserves the top edge on resize. Keep the selected
 * command visible when the bottom edge moves, without taking focus or
 * reacting to ordinary changes of the scroll position. */
static gboolean reveal_command(GtkWidget *list, GdkFrameClock *clock, gpointer unused)
{
    (void)clock;
    (void)unused;
    g_object_set_data(G_OBJECT(list), "reveal-command", NULL);
    GtkListBoxRow *item = gtk_list_box_get_selected_row(GTK_LIST_BOX(list));
    GtkWidget *frame = gtk_widget_get_ancestor(list, GTK_TYPE_SCROLLED_WINDOW);
    graphene_rect_t area;
    if (frame && item && gtk_widget_compute_bounds(GTK_WIDGET(item), list, &area)) {
        GtkAdjustment *y = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
        gtk_adjustment_clamp_page(y, area.origin.y, area.origin.y + area.size.height);
    }
    return G_SOURCE_REMOVE;
}

static void shortcut_view_resized(GtkAdjustment *vertical, GParamSpec *property, GtkWidget *list)
{
    (void)vertical;
    (void)property;
    /* Wait until GtkViewport has finished setting the scroll position. */
    if (gtk_widget_get_mapped(list) && !g_object_get_data(G_OBJECT(list), "reveal-command")) {
        g_object_set_data(G_OBJECT(list), "reveal-command", GINT_TO_POINTER(1));
        gtk_widget_add_tick_callback(list, reveal_command, NULL, NULL);
    }
}

GtkWidget *cc_shortcuts_editor(GtkWidget *box, struct page *p)
{
    struct editor *e = g_new0(struct editor, 1);
    e->desk = p->desk;
    g_object_set_data_full(G_OBJECT(p->box), "shortcut-editor", e, free_editor);
    e->filter = input(box, "Filter commands or shortcuts", NULL);
    cc_control_name(e->filter, "Find a command or shortcut");
    e->list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(e->list), "command-list");
    cc_control_name(GTK_WIDGET(e->list), "Keyboard shortcuts");
    gtk_list_box_set_selection_mode(e->list, GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(e->list, FALSE);
    GtkWidget *frame = scroll(box, GTK_WIDGET(e->list));
    gtk_widget_set_size_request(frame, -1, 112);
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    g_signal_connect_object(vertical, "notify::page-size", G_CALLBACK(shortcut_view_resized),
                            e->list, 0);
    g_object_set_data(G_OBJECT(box), "shortcut-frame", frame);
    gtk_widget_set_vexpand(frame, TRUE);
    for (guint i = 0; i < G_N_ELEMENTS(bindings); ++i) {
        const struct cc_shortcut_spec *def = bindings + i;
        GtkWidget *line = row(NULL, 12);
        gtk_widget_add_css_class(line, "band");
        GtkWidget *group = caption(line, "sub", "%s", def->group);
        gtk_label_set_width_chars(GTK_LABEL(group), 10);
        stretch(caption(line, "strong", "%s", def->name));
        e->keys[i] = GTK_LABEL(caption(line, "shortcut", "%s", ""));
        gtk_list_box_append(e->list, line);
    }
    gtk_list_box_set_filter_func(e->list, matches, e, NULL);
    e->selection = caption(box, "strong", "%s", "");
    GtkWidget *bar = row(box, 6);
    e->record = action(bar, "Record shortcut", "primary", G_CALLBACK(edit_shortcut), e);
    e->clear = action(bar, "Clear", "border", G_CALLBACK(edit_shortcut), e);
    e->reset = action(bar, "Reset", "border", G_CALLBACK(edit_shortcut), e);
    e->all = action(bar, "Reset all shortcuts", "border", G_CALLBACK(edit_shortcut), e);
    e->status = caption(box, "sub", "%s", "");
    gtk_label_set_wrap(GTK_LABEL(e->status), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(e->status), PANGO_ELLIPSIZE_NONE);
    g_signal_connect(e->record, "notify::has-focus", G_CALLBACK(lost_focus), e);
    g_signal_connect(e->filter, "changed", G_CALLBACK(refilter), e);
    g_signal_connect(e->list, "row-selected", G_CALLBACK(switched), e);
    redraw(e);
    return e->filter;
}
