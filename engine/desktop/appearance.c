#include "appearance_io.h"
#include "ccurate/base.h"
#include "icons.h"
#include "shortcuts.h"
#include "typography.h"
#include "ui.h"
#include <math.h>

static const char *const families[] = {
    "Sans", "Monospace", "DejaVu Sans Mono", "Liberation Mono", "Noto Sans Mono", NULL};

/* Persist an installed family by name. Font enumeration order varies between
 * desktops and a project can move to a machine with a different font set. */
static gboolean safe_family(const char *name)
{
    if (!name || !*name || strlen(name) > 200 || !g_utf8_validate(name, -1, NULL)) {
        return FALSE;
    }
    for (const char *s = name; *s; ++s) {
        if (*s == '"' || *s == '\\' || (guchar)*s < 32) {
            return FALSE;
        }
    }
    return TRUE;
}

static void apply_appearance(GtkWidget *button, gpointer data);
static void sync_controls(GObject *form, struct desk *d);
static void accept_current_style(GObject *form, struct desk *d);
static void save_values(const struct desk *d, GKeyFile *key);

/* Font discovery owns a private font map. The worker never borrows a GTK
 * widget, a display font map or the lifetime of the open project. */
struct face {
    char *family, *title, *search;
    guint weight, builtin;
    PangoStyle style;
};

enum { font_batch = 24 };

static void free_face(gpointer data)
{
    struct face *f = data;
    g_free(f->family);
    g_free(f->title);
    g_free(f->search);
    g_free(f);
}

static struct face *new_face(const char *family, const char *name, guint weight, PangoStyle style)
{
    struct face *f = g_new0(struct face, 1);
    f->family = g_strdup(family);
    f->title = name ? g_strdup_printf("%s    %s", family, name) : g_strdup(family);
    f->weight = weight;
    f->style = style;
    f->search = g_utf8_casefold(f->title, -1);
    f->builtin = 1;
    return f;
}

static void discover_fonts(GTask *task, gpointer source, gpointer state, GCancellable *cancel)
{
    (void)source;
    (void)state;
    GPtrArray *index = g_ptr_array_new_with_free_func(free_face);
    PangoFontMap *map = pango_cairo_font_map_new();
    PangoFontFamily **fonts = NULL;
    int count = 0;
    if (map)
        pango_font_map_list_families(map, &fonts, &count);
    for (int i = 0; i < count && !g_cancellable_is_cancelled(cancel); ++i) {
        const char *name = pango_font_family_get_name(fonts[i]);
        if (!pango_font_family_is_monospace(fonts[i]) || !safe_family(name))
            continue;
        PangoFontFace **faces = NULL;
        int n = 0;
        pango_font_family_list_faces(fonts[i], &faces, &n);
        for (int j = 0; j < n; ++j) {
            g_autoptr(PangoFontDescription) desc = pango_font_face_describe(faces[j]);
            guint weight = pango_font_description_get_weight(desc);
            PangoStyle style = pango_font_description_get_style(desc);
            if (weight == PANGO_WEIGHT_NORMAL && style == PANGO_STYLE_NORMAL &&
                g_strv_contains(families, name))
                continue;
            const char *face = pango_font_face_get_face_name(faces[j]);
            g_ptr_array_add(index, new_face(name, face, weight, style));
        }
        g_free(faces);
    }
    g_free(fonts);
    g_clear_object(&map);
    g_task_return_pointer(task, index, (GDestroyNotify)g_ptr_array_unref);
}

/* Keep discovery and filtering independent of widget creation. Only a
 * small batch of matching names is appended as the viewport approaches it.
 * The sample and workspace preview only the selected face. */
static void append_fonts(GtkListBox *list)
{
    GObject *obj = G_OBJECT(list);
    struct desk *d = g_object_get_data(obj, "desk");
    GPtrArray *faces = g_object_get_data(obj, "matches");
    guint start = GPOINTER_TO_UINT(g_object_get_data(obj, "start"));
    guint end = start + MIN(faces->len - start, (guint)font_batch);
    const char *current = d->custom_font ? d->custom_font : families[d->family];
    GtkListBoxRow *active = NULL;
    g_object_set_data(obj, "loading", GINT_TO_POINTER(1));
    for (guint i = start; i < end; ++i) {
        struct face *f = faces->pdata[i];
        GtkWidget *item = gtk_list_box_row_new();
        GtkWidget *text = gtk_label_new(f->title);
        gtk_label_set_xalign(GTK_LABEL(text), 0);
        gtk_label_set_ellipsize(GTK_LABEL(text), PANGO_ELLIPSIZE_END);
        gtk_widget_set_tooltip_text(text, f->title);
        g_object_set_data_full(G_OBJECT(item), "family", g_strdup(f->family), g_free);
        g_object_set_data(G_OBJECT(item), "weight", GUINT_TO_POINTER(f->weight));
        g_object_set_data(G_OBJECT(item), "style", GINT_TO_POINTER(f->style));
        g_object_set_data(G_OBJECT(item), "builtin", GUINT_TO_POINTER(f->builtin));
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item), text);
        gtk_list_box_append(list, item);
        if (!strcmp(f->family, current) && f->weight == d->font_weight && f->style == d->font_style)
            active = GTK_LIST_BOX_ROW(item);
    }
    if (!start)
        gtk_list_box_select_row(list, active);
    g_object_set_data(obj, "loading", NULL);
    g_object_set_data(obj, "start", GUINT_TO_POINTER(end));
}

static void scroll_fonts(GtkAdjustment *vertical, gpointer data)
{
    GObject *obj = G_OBJECT(data);
    GPtrArray *faces = g_object_get_data(obj, "matches");
    if (!faces || g_object_get_data(obj, "loading") ||
        GPOINTER_TO_UINT(g_object_get_data(obj, "start")) >= faces->len)
        return;
    if (gtk_adjustment_get_value(vertical) + gtk_adjustment_get_page_size(vertical) + 140 >=
        gtk_adjustment_get_upper(vertical))
        append_fonts(GTK_LIST_BOX(data));
}

static void show_fonts(GtkListBox *list)
{
    GObject *obj = G_OBJECT(list);
    GPtrArray *defaults = g_object_get_data(obj, "defaults");
    GPtrArray *index = g_object_get_data(obj, "index");
    const char *term = g_object_get_data(obj, "term");
    g_object_set_data(obj, "loading", GINT_TO_POINTER(1));
    GtkListBoxRow *child;
    while ((child = gtk_list_box_get_row_at_index(list, 0)))
        gtk_list_box_remove(list, GTK_WIDGET(child));
    GPtrArray *faces = g_ptr_array_new();
    guint total = defaults->len + (index ? index->len : 0);
    for (guint i = 0; i < total; ++i) {
        struct face *f = i < defaults->len ? defaults->pdata[i] : index->pdata[i - defaults->len];
        if (!term || strstr(f->search, term))
            g_ptr_array_add(faces, f);
    }
    g_object_set_data_full(obj, "matches", faces, (GDestroyNotify)g_ptr_array_unref);
    g_object_set_data(obj, "start", NULL);
    append_fonts(list);
    GtkScrolledWindow *frame = g_object_get_data(obj, "frame");
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(frame), 0);
    GtkLabel *status = g_object_get_data(obj, "status");
    g_autofree char *shown = g_strdup_printf("%u matching styles", faces->len);
    gtk_label_set_text(status, g_object_get_data(obj, "lookup") ? "Loading…" : shown);
}

static void fonts_done(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    GWeakRef *ref = data;
    g_autoptr(GObject) obj = g_weak_ref_get(ref);
    g_weak_ref_clear(ref);
    g_free(ref);
    GTask *task = G_TASK(result);
    g_autoptr(GPtrArray) index = g_task_propagate_pointer(task, NULL);
    if (!obj || !index || !gtk_widget_get_root(GTK_WIDGET(obj)) ||
        g_object_get_data(obj, "lookup") != g_task_get_cancellable(task))
        return;
    g_object_set_data(obj, "lookup", NULL);
    g_object_set_data_full(obj, "index", g_ptr_array_ref(index), (GDestroyNotify)g_ptr_array_unref);
    show_fonts(GTK_LIST_BOX(obj));
}

static void cancel_lookup(gpointer data)
{
    g_cancellable_cancel(data);
    g_object_unref(data);
}

static void refresh_fonts(GtkWidget *button, gpointer data)
{
    (void)button;
    GObject *obj = G_OBJECT(data);
    if (g_object_get_data(obj, "lookup"))
        return;
    GCancellable *cancel = g_cancellable_new();
    g_object_set_data_full(obj, "lookup", cancel, cancel_lookup);
    GWeakRef *ref = g_new0(GWeakRef, 1);
    g_weak_ref_init(ref, obj);
    gtk_label_set_text(g_object_get_data(obj, "status"), "Loading…");
    g_autoptr(GTask) task = g_task_new(NULL, cancel, fonts_done, ref);
    cc_background(task, discover_fonts);
}

static void font_filter(GtkEditable *entry, gpointer data)
{
    GObject *obj = G_OBJECT(data);
    g_object_set_data_full(obj, "term", g_utf8_casefold(gtk_editable_get_text(entry), -1), g_free);
    if (!g_object_get_data(obj, "index"))
        refresh_fonts(NULL, data);
    show_fonts(GTK_LIST_BOX(data));
}

static void font_confirm(GtkListBox *list, GtkListBoxRow *item, gpointer data)
{
    if (item && gtk_widget_get_child_visible(GTK_WIDGET(item))) {
        gtk_list_box_select_row(list, item);
        apply_appearance(NULL, data);
    }
}

static gboolean appearance_key(GtkEventControllerKey *keys, guint key, guint code,
                               GdkModifierType state, gpointer data)
{
    (void)code;
    GtkListBox *list = data;
    GtkWidget *form = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
    GtkRoot *focus_root = gtk_widget_get_root(form);
    GtkWidget *focus = focus_root ? gtk_root_get_focus(focus_root) : NULL;
    if (!focus || gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER))
        return FALSE;
    GtkEditable *entry = g_object_get_data(G_OBJECT(list), "entry");
    GdkModifierType mods = state & gtk_accelerator_get_default_mod_mask();
    GtkNotebook *book = g_object_get_data(G_OBJECT(form), "preferences");
    gboolean general = gtk_notebook_get_current_page(book) == 0;
    if (general && !mods && key == GDK_KEY_F5) {
        refresh_fonts(NULL, list);
        return TRUE;
    }
    if (mods == GDK_CONTROL_MASK && (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter)) {
        apply_appearance(NULL, form);
        return TRUE;
    }
    if (general && mods == GDK_CONTROL_MASK && gdk_keyval_to_lower(key) == GDK_KEY_u) {
        gtk_editable_set_text(entry, "");
        gtk_widget_grab_focus(GTK_WIDGET(entry));
        return TRUE;
    }
    /* Only the filter needs help navigating its results. Other controls
     * retain their native activation and cursor keys. */
    if (mods || (focus != GTK_WIDGET(entry) && !gtk_widget_is_ancestor(focus, GTK_WIDGET(entry))))
        return FALSE;
    if (key != GDK_KEY_Down && key != GDK_KEY_Up && key != GDK_KEY_Return &&
        key != GDK_KEY_KP_Enter) {
        return FALSE;
    }
    GtkListBoxRow *selected = gtk_list_box_get_selected_row(list);
    gboolean enter = key == GDK_KEY_Return || key == GDK_KEY_KP_Enter;
    int step = key == GDK_KEY_Up ? -1 : 1;
    GtkWidget *target = GTK_WIDGET(selected);
    if (!target || !gtk_widget_get_child_visible(target)) {
        target = step > 0 ? gtk_widget_get_first_child(GTK_WIDGET(list))
                          : gtk_widget_get_last_child(GTK_WIDGET(list));
    } else if (!enter) {
        target =
            step > 0 ? gtk_widget_get_next_sibling(target) : gtk_widget_get_prev_sibling(target);
    }
    for (; target; target = step > 0 ? gtk_widget_get_next_sibling(target)
                                     : gtk_widget_get_prev_sibling(target)) {
        if (!GTK_IS_LIST_BOX_ROW(target) || !gtk_widget_get_child_visible(target)) {
            continue;
        }
        gtk_list_box_select_row(list, GTK_LIST_BOX_ROW(target));
        GtkScrolledWindow *frame = g_object_get_data(G_OBJECT(list), "frame");
        GtkAdjustment *pos = gtk_scrolled_window_get_vadjustment(frame);
        graphene_rect_t bounds;
        if (gtk_widget_compute_bounds(target, GTK_WIDGET(list), &bounds)) {
            gtk_adjustment_clamp_page(pos, bounds.origin.y, bounds.origin.y + bounds.size.height);
        }
        if (enter) {
            g_signal_emit_by_name(list, "row-activated", target);
        }
        break;
    }
    return TRUE;
}

static GtkWidget *font_picker(GtkWidget *box, struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *section = column(box, 4);
    GtkWidget *bar = row(section, 4);
    GtkWidget *entry = input(bar, "Filter families and styles", "");
    GtkWidget *list = gtk_list_box_new();
    gtk_widget_add_css_class(list, "typefaces");
    gtk_accessible_update_property(GTK_ACCESSIBLE(list), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Monospace families and styles", -1);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list), FALSE);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(list),
                                 gtk_label_new("No matching fonts. Ctrl+U clears the filter."));
    GtkWidget *frame = scroll(section, list);
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(frame));
    g_signal_connect_object(vertical, "value-changed", G_CALLBACK(scroll_fonts), list, 0);
    g_signal_connect_object(vertical, "changed", G_CALLBACK(scroll_fonts), list, 0);
    gtk_widget_set_size_request(frame, 240, 180);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(frame), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    g_object_set_data(G_OBJECT(list), "frame", frame);
    g_object_set_data(G_OBJECT(list), "entry", entry);
    g_object_set_data(G_OBJECT(list), "desk", d);
    GPtrArray *defaults = g_ptr_array_new_with_free_func(free_face);
    for (guint i = 0; families[i]; ++i) {
        struct face *f = new_face(families[i], NULL, 0, PANGO_STYLE_NORMAL);
        f->builtin = i;
        g_ptr_array_add(defaults, f);
    }
    g_object_set_data_full(G_OBJECT(list), "defaults", defaults, (GDestroyNotify)g_ptr_array_unref);
    action(bar, "Browse fonts    F5", "border", G_CALLBACK(refresh_fonts), list);
    GtkWidget *status = caption(section, "sub", "%s", "");
    g_object_set_data(G_OBJECT(list), "status", status);
    g_signal_connect_object(entry, "changed", G_CALLBACK(font_filter), list, 0);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect_object(keys, "key-pressed", G_CALLBACK(appearance_key), list, 0);
    gtk_widget_add_controller(p->box, keys);
    return list;
}

/* The page can move between groups and windows. Look it up on demand rather
 * than holding on to a closed tab through the layout history. */
static GObject *settings_form(const struct desk *d)
{
    for (int i = 0; i < d->n_groups; ++i) {
        if (!d->books[i])
            continue;
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *child = gtk_notebook_get_nth_page(book, j);
            if (g_object_get_data(G_OBJECT(child), "typefaces"))
                return G_OBJECT(child);
        }
    }
    return NULL;
}

static void load_values(struct desk *d, GKeyFile *key)
{
    double scale = g_key_file_get_double(key, "ui", "scale", NULL);
    d->scale = isfinite(scale) && scale ? CLAMP(scale, 50, 400) : 100;
    d->compact = g_key_file_get_boolean(key, "ui", "compact", NULL);
    d->scan_progress_ms = cc_scan_interval(g_key_file_get_integer(key, "ui", "scan-progress-ms", NULL));
    d->file_scroll_width = cc_scroll_width(
        g_key_file_get_integer(key, "ui", "file-scroll-width", NULL), CC_FILE_SCROLL_WIDTH);
    d->ui_scroll_width = cc_scroll_width(
        g_key_file_get_integer(key, "ui", "ui-scroll-width", NULL), CC_UI_SCROLL_WIDTH);
    d->file_scroll_always = g_key_file_get_boolean(key, "ui", "file-scroll-always", NULL);
    d->ui_scroll_always = g_key_file_get_boolean(key, "ui", "ui-scroll-always", NULL);
    d->grip = g_key_file_get_integer(key, "ui", "grip", NULL);
    if (d->grip < 8 || d->grip > 20)
        d->grip = 12;
    d->high_edges = g_key_file_get_boolean(key, "ui", "high-edges", NULL);
    d->stripes = g_key_file_get_boolean(key, "ui", "stripes", NULL);
    d->accent = g_key_file_get_integer(key, "ui", "accent", NULL);
    if (d->accent > 4)
        d->accent = 0;
    d->palette = g_key_file_get_integer(key, "ui", "palette", NULL);
    if (d->palette >= CC_PRESET_COUNT)
        d->palette = 0;
    d->family = g_key_file_get_integer(key, "ui", "font", NULL);
    if (d->family >= G_N_ELEMENTS(families) - 1)
        d->family = 0;
    d->font_weight = g_key_file_get_integer(key, "ui", "font-weight", NULL);
    if (d->font_weight > 1000 || d->font_weight < 100)
        d->font_weight = 0;
    int style = g_key_file_get_integer(key, "ui", "font-style", NULL);
    d->font_style = style == PANGO_STYLE_ITALIC || style == PANGO_STYLE_OBLIQUE
                        ? (PangoStyle)style
                        : PANGO_STYLE_NORMAL;
    g_clear_pointer(&d->custom_font, g_free);
    g_autofree char *name = g_key_file_get_string(key, "ui", "font-name", NULL);
    if (safe_family(name)) {
        d->custom_font = g_steal_pointer(&name);
        d->family = 1;
    }
    cc_typography_load(d, key);
    if (!cc_toolbar_load(d, key)) {
        g_autoptr(GKeyFile) defaults = g_key_file_new();
        cc_toolbar_load(d, defaults);
    }
    if (!cc_shortcuts_load(d, key)) {
        g_autoptr(GKeyFile) defaults = g_key_file_new();
        cc_shortcuts_load(d, defaults);
    }
    if (!cc_palette_load(d, key))
        d->custom_palette = (struct cc_custom_palette){0};
    theme(d);
}

void restore_appearance(struct desk *d, GKeyFile *key)
{
    load_values(d, key);
    GObject *form = settings_form(d);
    if (form) {
        accept_current_style(form, d);
        sync_controls(form, d);
    }
}

static char *defaults_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "ccurate", "appearance.ini", NULL);
}

static GKeyFile *default_values(void)
{
    g_autofree char *path = defaults_path();
    GKeyFile *key = g_key_file_new();
    if (!g_key_file_load_from_file(key, path, G_KEY_FILE_NONE, NULL)) {
        g_key_file_unref(key);
        return g_key_file_new();
    }
    return key;
}

void cc_load_default_appearance(struct desk *d)
{
    g_autoptr(GKeyFile) key = default_values();
    restore_appearance(d, key);
}

static gboolean save_defaults(struct desk *d)
{
    g_autoptr(GKeyFile) key = g_key_file_new();
    save_values(d, key);
    g_autofree char *path = defaults_path();
    g_autofree char *folder = g_path_get_dirname(path);
    g_autofree char *contents = g_key_file_to_data(key, NULL, NULL);
    return !g_mkdir_with_parents(folder, 0700) &&
           g_file_set_contents_full(path, contents, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
}

void save_appearance(const struct desk *d, GKeyFile *key)
{
    /* A session save or layout snapshot during preview must never commit
     * an edit. Only Apply replaces the accepted preferences. */
    GObject *form = settings_form(d);
    GKeyFile *accepted = form ? g_object_get_data(form, "original-style") : NULL;
    if (accepted) {
        g_key_file_remove_key(key, "ui", "font-name", NULL);
        g_auto(GStrv) names = g_key_file_get_keys(accepted, "ui", NULL, NULL);
        for (char **name = names; name && *name; ++name) {
            g_autofree char *value = g_key_file_get_value(accepted, "ui", *name, NULL);
            g_key_file_set_value(key, "ui", *name, value);
        }
        return;
    }
    save_values(d, key);
}

static void save_values(const struct desk *d, GKeyFile *key)
{
    g_key_file_set_integer(key, "ui", "scan-progress-ms", cc_scan_interval(d->scan_progress_ms));
    g_key_file_set_integer(key, "ui", "file-scroll-width",
                           cc_scroll_width(d->file_scroll_width, CC_FILE_SCROLL_WIDTH));
    g_key_file_set_integer(key, "ui", "ui-scroll-width",
                           cc_scroll_width(d->ui_scroll_width, CC_UI_SCROLL_WIDTH));
    g_key_file_set_boolean(key, "ui", "file-scroll-always", d->file_scroll_always);
    g_key_file_set_boolean(key, "ui", "ui-scroll-always", d->ui_scroll_always);
    g_key_file_set_integer(key, "ui", "grip", d->grip);
    g_key_file_set_boolean(key, "ui", "high-edges", d->high_edges);
    g_key_file_set_boolean(key, "ui", "stripes", d->stripes);
    g_key_file_set_integer(key, "ui", "accent", d->accent);
    g_key_file_set_integer(key, "ui", "palette", d->palette);
    g_key_file_set_integer(key, "ui", "font", d->family);
    g_key_file_set_integer(key, "ui", "font-weight", d->font_weight);
    g_key_file_set_integer(key, "ui", "font-style", d->font_style);
    if (d->custom_font) {
        g_key_file_set_string(key, "ui", "font-name", d->custom_font);
    } else {
        g_key_file_remove_key(key, "ui", "font-name", NULL);
    }
    g_key_file_set_double(key, "ui", "scale", d->scale);
    g_key_file_set_boolean(key, "ui", "compact", d->compact);
    cc_typography_save(d, key);
    cc_toolbar_save(d, key);
    cc_shortcuts_save(d, key);
    cc_palette_save(d, key);
}

char *appearance_css(struct desk *d)
{
    if (!d->scale)
        d->scale = 100;
    if (!d->grip)
        d->grip = 12;
    d->file_scroll_width = cc_scroll_width(d->file_scroll_width, CC_FILE_SCROLL_WIDTH);
    d->ui_scroll_width = cc_scroll_width(d->ui_scroll_width, CC_UI_SCROLL_WIDTH);
    g_autoptr(GString) css = g_string_new(NULL);
    cc_palette_buttons(d, css);
    if (d->family)
        g_string_append_printf(css,
                               "window.cc, .cc notebook, .cc stack, .cc *, .cc .mono, .cc .small "
                               "{font-family:\"%s\",\"Roboto Mono\",monospace;}",
                               d->custom_font ? d->custom_font : families[d->family]);
    if (d->font_weight) {
        const char *style = d->font_style == PANGO_STYLE_ITALIC    ? "italic"
                            : d->font_style == PANGO_STYLE_OBLIQUE ? "oblique"
                                                                   : "normal";
        g_string_append_printf(
            css, "window.cc, .cc notebook, .cc stack, .cc .mono {font-weight:%u;font-style:%s;}",
            d->font_weight, style);
    }
    g_string_append(css, ".cc .settings {background:@bg;color:@fg;}"
                         ".cc .settings > flowboxchild {padding:0;}"
                         ".cc .settings dropdown stack {background:transparent;}"
                         ".cc .settings scale highlight {background:@blue;border-color:@blue;}"
                         ".cc .settings scale slider {background:@fg;border:2px solid @tab;}"
                         ".cc .settings.general {background:@frame;}"
                         ".cc .settings.general > flowboxchild {background:@surf;}"
                         ".cc .settings.colors {background:@surf;}"
                         ".cc .settings.colors > flowboxchild {padding:8px;background:@panel;"
                         "border:1px solid @frame;}"
                         ".cc .settings .settings-section {padding:4px 12px;}"
                         ".cc .settings .sample {background:@tab;padding:8px;}"
                         ".cc .settings .file-rows {background:@bg;border:1px solid @frame;}"
                         ".cc .settings .file-rows > box {padding:5px 8px;}"
                         ".cc .typefaces {background:@tab;color:@fg;}"
                         ".cc .typefaces row {padding:3px 8px;}"
                         ".cc .typefaces row:hover {background:@hover;color:@fg;}"
                         ".cc .typefaces row:selected {background:@hover;color:@fg;"
                         "box-shadow:inset 4px 0 @rose;}"
                         ".cc .typefaces row:focus-visible {outline:2px solid @blue;"
                         "outline-offset:-2px;}");
    if (d->scale >= 250)
        g_string_append(css, ".cc .pad,.cc .card,.cc .band,.cc .side {padding:2px 3px;}"
                             ".cc button,.cc button.primary,.cc entry {padding:1px 5px;}"
                             ".cc notebook tab {padding:0 2px;}");
    if (d->compact)
        g_string_append(
            css, ".cc button, .cc entry, .cc button.primary {padding:2px 6px;min-height:16px;}"
                 ".cc .pad, .cc .card, .cc .side, .cc .band {padding:5px;}"
                 ".cc notebook tab {min-height:24px;padding:1px 3px;}");
    g_string_append(css, ".cc .column-strip .pad {padding-top:0;padding-bottom:0;}");
    if (d->palette == 3 && !d->custom_palette.enabled)
        g_string_append(
            css, ".cc button,.cc entry {border:1px solid @line;}"
                 ".cc button:focus-visible, .cc entry:focus-within {outline:3px solid @blue;}"
                 ".cc button.primary:focus-visible {outline:3px solid white;}");
    return g_string_free(g_steal_pointer(&css), FALSE);
}

void zoom(struct desk *d, double amount)
{
    double scale = d->scale + amount;
    scale = amount ? CLAMP(scale, 50, 400) : 100;
    GObject *form = settings_form(d);
    if (form) {
        gtk_spin_button_set_value(g_object_get_data(form, "scale"), scale);
    } else {
        d->scale = scale;
        theme(d);
    }
    g_autofree char *notice = g_strdup_printf("Text scale    /    %g%%", d->scale);
    message(d, notice);
}

static void read_controls(GObject *form)
{
    struct page *p = g_object_get_data(form, "page");
    struct desk *d = p->desk;
    GtkListBox *font = g_object_get_data(form, "typefaces");
    GtkListBoxRow *chosen = gtk_list_box_get_selected_row(font);
    if (chosen) {
        GObject *item = G_OBJECT(chosen);
        const char *name = g_object_get_data(item, "family");
        d->font_weight = GPOINTER_TO_UINT(g_object_get_data(item, "weight"));
        d->font_style = GPOINTER_TO_INT(g_object_get_data(item, "style"));
        g_clear_pointer(&d->custom_font, g_free);
        d->family = GPOINTER_TO_UINT(g_object_get_data(item, "builtin"));
        if (d->font_weight)
            d->custom_font = g_strdup(name);
    }
    guint old_palette = d->palette, old_accent = d->accent;
    d->palette = gtk_drop_down_get_selected(g_object_get_data(form, "palette"));
    d->accent = gtk_drop_down_get_selected(g_object_get_data(form, "accent"));
    d->scale = gtk_spin_button_get_value(g_object_get_data(form, "scale"));
    d->grip = gtk_spin_button_get_value_as_int(g_object_get_data(form, "grip"));
    d->file_scroll_width = gtk_spin_button_get_value_as_int(g_object_get_data(form, "file-scroll-width"));
    d->ui_scroll_width = gtk_spin_button_get_value_as_int(g_object_get_data(form, "ui-scroll-width"));
    d->file_scroll_always = gtk_check_button_get_active(g_object_get_data(form, "file-scroll-always"));
    d->ui_scroll_always = gtk_check_button_get_active(g_object_get_data(form, "ui-scroll-always"));
    d->scan_progress_ms = gtk_spin_button_get_value_as_int(
        g_object_get_data(form, "scan-progress-ms"));
    d->compact = gtk_check_button_get_active(g_object_get_data(form, "compact"));
    d->high_edges = gtk_check_button_get_active(g_object_get_data(form, "high-edges"));
    d->stripes = gtk_check_button_get_active(g_object_get_data(form, "stripes"));
    cc_typography_read(form, d);
    if ((old_palette != d->palette || old_accent != d->accent) && !d->custom_palette.colors[0][0] &&
        cc_palette_valid(form))
        cc_palette_sync(form, d);
    theme(d);
}

static void preview_controls(GObject *control, GParamSpec *prop, gpointer data)
{
    (void)control;
    (void)prop;
    if (!g_object_get_data(data, "syncing"))
        read_controls(data);
}

static void font_preview(GtkListBox *list, GtkListBoxRow *item, gpointer data)
{
    if (item && !g_object_get_data(G_OBJECT(list), "loading"))
        preview_controls(G_OBJECT(list), NULL, data);
}

/* Block cascaded previews when loading a layout or resetting all preferences.
 * The current custom face must remain selectable before discovery finishes. */
static void sync_controls(GObject *form, struct desk *d)
{
    g_object_set_data(form, "syncing", GINT_TO_POINTER(1));
    gtk_drop_down_set_selected(g_object_get_data(form, "palette"), d->palette);
    gtk_drop_down_set_selected(g_object_get_data(form, "accent"), d->accent);
    gtk_spin_button_set_value(g_object_get_data(form, "scale"), d->scale);
    gtk_spin_button_set_value(g_object_get_data(form, "grip"), d->grip);
    gtk_spin_button_set_value(g_object_get_data(form, "file-scroll-width"), d->file_scroll_width);
    gtk_spin_button_set_value(g_object_get_data(form, "ui-scroll-width"), d->ui_scroll_width);
    gtk_check_button_set_active(g_object_get_data(form, "file-scroll-always"), d->file_scroll_always);
    gtk_check_button_set_active(g_object_get_data(form, "ui-scroll-always"), d->ui_scroll_always);
    gtk_spin_button_set_value(g_object_get_data(form, "scan-progress-ms"),
                              cc_scan_interval(d->scan_progress_ms));
    gtk_check_button_set_active(g_object_get_data(form, "compact"), d->compact);
    gtk_check_button_set_active(g_object_get_data(form, "high-edges"), d->high_edges);
    gtk_check_button_set_active(g_object_get_data(form, "stripes"), d->stripes);
    GObject *list = g_object_get_data(form, "typefaces");
    GPtrArray *defaults = g_object_get_data(list, "defaults");
    g_ptr_array_set_size(defaults, G_N_ELEMENTS(families) - 1);
    if (d->custom_font)
        g_ptr_array_add(defaults,
                        new_face(d->custom_font, "Current", d->font_weight, d->font_style));
    show_fonts(GTK_LIST_BOX(list));
    struct page *p = g_object_get_data(form, "page");
    cc_typography_sync(form, d);
    cc_toolbar_sync(p);
    cc_shortcuts_sync(p);
    cc_palette_sync(form, d);
    g_object_set_data(form, "syncing", NULL);
}

static void accept_current_style(GObject *form, struct desk *d)
{
    GKeyFile *original = g_key_file_new();
    save_values(d, original);
    g_object_set_data_full(form, "original-style", original, (GDestroyNotify)g_key_file_unref);
}

void cc_appearance_closed(struct page *p)
{
    GObject *form = G_OBJECT(p->box);
    GObject *list = g_object_get_data(form, "typefaces");
    if (list)
        g_object_set_data(list, "lookup", NULL);
    g_object_set_data(form, "transfer", NULL);
    g_autoptr(GKeyFile) saved = g_object_steal_data(form, "original-style");
    if (saved && !p->desk->closing)
        load_values(p->desk, saved);
}

gboolean cc_appearance_escape(struct desk *d)
{
    GObject *form = settings_form(d);
    if (!form)
        return FALSE;
    cc_close_settings(g_object_get_data(form, "page"));
    return TRUE;
}

static void update_controls(GObject *form)
{
    gtk_spin_button_update(g_object_get_data(form, "scale"));
    gtk_spin_button_update(g_object_get_data(form, "grip"));
    gtk_spin_button_update(g_object_get_data(form, "file-scroll-width"));
    gtk_spin_button_update(g_object_get_data(form, "ui-scroll-width"));
    gtk_spin_button_update(g_object_get_data(form, "scan-progress-ms"));
    cc_typography_update(form);
    read_controls(form);
}

GKeyFile *cc_appearance_snapshot(GObject *form)
{
    update_controls(form);
    struct page *p = g_object_get_data(form, "page");
    GKeyFile *key = g_key_file_new();
    save_values(p->desk, key);
    return key;
}

gboolean cc_appearance_preview(GObject *form, GKeyFile *key)
{
    if (g_key_file_has_key(key, "ui", "font-name", NULL)) {
        g_autofree char *name = g_key_file_get_string(key, "ui", "font-name", NULL);
        if (!safe_family(name))
            return FALSE;
    }
    struct page *p = g_object_get_data(form, "page");
    load_values(p->desk, key);
    sync_controls(form, p->desk);
    return TRUE;
}

static void apply_appearance(GtkWidget *button, gpointer data)
{
    (void)button;
    GObject *form = data;
    if (!cc_palette_valid(form) || g_object_get_data(form, "transfer"))
        return;
    update_controls(form);
    struct page *p = g_object_get_data(form, "page");
    if (g_object_get_data(form, "defaults") && !save_defaults(p->desk)) {
        gtk_widget_set_visible(g_object_get_data(form, "save-error"), TRUE);
        return;
    }
    g_object_set_data(form, "original-style", NULL);
    cc_close_settings(p);
}

static void cancel_appearance(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_appearance_escape(data);
}

static void reset_appearance(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    g_autoptr(GKeyFile) defaults =
        g_object_get_data(G_OBJECT(p->box), "defaults") ? g_key_file_new() : default_values();
    load_values(p->desk, defaults);
    sync_controls(G_OBJECT(p->box), p->desk);
}

static void reset_scale(GtkWidget *widget, gpointer data)
{
    (void)widget;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(data), 100);
}

static void bind_preview(GObject *form, const char *name, GtkWidget *control, const char *signal)
{
    g_object_set_data(form, name, control);
    g_signal_connect_object(control, signal, G_CALLBACK(preview_controls), form, 0);
}

static GtkWidget *section(GtkWidget *flow, const char *name, const char *icon)
{
    GtkWidget *box = column(NULL, 10);
    gtk_widget_add_css_class(box, "settings-section");
    GtkWidget *heading = row(box, 8);
    put(heading, cc_icon(icon), "accent");
    caption(heading, "strong", "%s", name);
    gtk_flow_box_insert(GTK_FLOW_BOX(flow), box, -1);
    return box;
}

static void choice(GObject *form, GtkWidget *box, const char *name, const char *title,
                   const char *const *options)
{
    GtkWidget *line = row(box, 12);
    stretch(caption(line, NULL, "%s", title));
    GtkWidget *picker = put(line, gtk_drop_down_new_from_strings(options), NULL);
    cc_control_name(picker, title);
    bind_preview(form, name, picker, "notify::selected");
}

static void check(GObject *form, GtkWidget *box, const char *name, const char *title)
{
    GtkWidget *toggle = put(box, gtk_check_button_new_with_label(title), NULL);
    bind_preview(form, name, toggle, "notify::active");
}

static void range(GObject *form, GtkWidget *box, gboolean zoom_control)
{
    const char *name = zoom_control ? "scale" : "grip";
    const char *title = zoom_control ? "Text scale (%)" : "Divider width (px)";
    GtkWidget *line = row(box, 8);
    stretch(caption(line, NULL, "%s", title));
    GtkWidget *field = zoom_control ? gtk_spin_button_new_with_range(50, 400, 12.5)
                                    : gtk_spin_button_new_with_range(8, 20, 1);
    put(line, field, NULL);
    cc_control_name(field, title);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(field), zoom_control ? 1 : 0);
    gtk_editable_set_width_chars(GTK_EDITABLE(field), zoom_control ? 7 : 3);
    bind_preview(form, name, field, "notify::value");
    if (zoom_control)
        action(line, "Reset", "border", G_CALLBACK(reset_scale), field);
    GtkAdjustment *adjustment = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(field));
    GtkWidget *slider = put(box, gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, adjustment), NULL);
    gtk_scale_set_digits(GTK_SCALE(slider), zoom_control ? 1 : 0);
    gtk_range_set_round_digits(GTK_RANGE(slider), zoom_control ? 1 : 0);
    cc_control_name(slider, title);
}

static void sample_row(GtkWidget *box, gboolean folder, const char *name, const char *style,
                       const char *status)
{
    GtkWidget *line = row(box, 8);
    cc_type_icon_sample(line, name, folder);
    stretch(caption(line, NULL, "%s", name));
    caption(line, style, "%s", status);
}

static GtkWidget *preference_page(GObject *form, const char *id, const char *name, const char *icon)
{
    GtkNotebook *book = g_object_get_data(form, "preferences");
    GtkWidget *tab = row(NULL, 6);
    put(tab, cc_icon(icon), NULL);
    GtkWidget *title = caption(tab, NULL, "%s", name);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_NONE);
    GtkWidget *body = column(NULL, 8);
    gtk_widget_set_valign(body, GTK_ALIGN_START);
    GtkWidget *frame = scroll(NULL, body);
    gtk_notebook_append_page(book, frame, tab);
    g_object_set_data(form, id, body);
    return body;
}

/* Keep the settings tabs above each page's own scrolling body. The project
 * scroller still handles groups smaller than the notebook header. */
static void show_heading(GtkNotebook *book, GtkWidget *page, guint index, gpointer data)
{
    (void)book;
    (void)index;
    (void)data;
    GtkScrolledWindow *frame = GTK_SCROLLED_WINDOW(page);
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(frame), 0);
    gtk_adjustment_set_value(gtk_scrolled_window_get_hadjustment(frame), 0);
}

static GtkWidget *preferences(struct page *p)
{
    GObject *form = G_OBJECT(p->box);
    GtkWidget *book = put(p->content, gtk_notebook_new(), "preferences");
    gtk_widget_set_vexpand(book, TRUE);
    g_signal_connect(book, "switch-page", G_CALLBACK(show_heading), NULL);
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(book), TRUE);
    g_object_set_data(form, "preferences", book);
    return preference_page(form, "general-page", "General", "preferences-system-symbolic");
}

static void scrollbar_controls(GObject *form, GtkWidget *page, gboolean file_list)
{
    const char *width = file_list ? "file-scroll-width" : "ui-scroll-width";
    const char *always = file_list ? "file-scroll-always" : "ui-scroll-always";
    const char *name = file_list ? "File list scrollbar width (px)" : "Panel scrollbar width (px)";
    GtkWidget *box = column(page, 8);
    gtk_widget_add_css_class(box, "card");
    GtkWidget *heading = row(box, 8);
    put(heading, cc_icon(file_list ? "folder-symbolic" : "view-list-symbolic"), "accent");
    caption(heading, "strong", "%s", file_list ? "Files and folders" : "Other panels");
    caption(box, "sub", "%s", file_list ? "Files, Find, Virtual output, Disk Usage and folder selection"
                                         : "Project Explorer, Appearance, activity logs and menus");
    GtkWidget *line = row(box, 12);
    caption(line, NULL, "Width (px)");
    GtkWidget *spin = gtk_spin_button_new_with_range(CC_SCROLL_MIN_WIDTH, CC_SCROLL_MAX_WIDTH, 1);
    GtkAdjustment *value = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(spin));
    GtkWidget *slider = stretch(put(line, gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, value), NULL));
    gtk_range_set_round_digits(GTK_RANGE(slider), 0);
    gtk_scale_set_digits(GTK_SCALE(slider), 0);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), TRUE);
    cc_control_name(spin, name);
    cc_control_name(slider, name);
    put(line, spin, NULL);
    bind_preview(form, width, spin, "notify::value");
    check(form, box, always, "Always show the vertical scrollbar");
    cc_control_name(g_object_get_data(form, always),
                    file_list ? "Always show vertical scrollbars in file lists"
                              : "Always show vertical scrollbars in other panels");
}

static void preference_editors(struct page *p)
{
    GObject *form = G_OBJECT(p->box);
    GtkWidget *toolbar = preference_page(form, "toolbar-page", "Toolbar", "view-list-symbolic");
    cc_toolbar_editor(toolbar, p);
    GtkWidget *shortcuts =
        preference_page(form, "shortcuts-page", "Shortcuts", "input-keyboard-symbolic");
    /* The list owns vertical scrolling. Let its box fill the tab instead
     * of stopping at the controls' minimum height. */
    GtkWidget *shell = gtk_widget_get_ancestor(shortcuts, GTK_TYPE_SCROLLED_WINDOW);
    gtk_widget_add_css_class(shell, "scroll-shell");
    gtk_widget_set_valign(shortcuts, GTK_ALIGN_FILL);
    gtk_widget_set_vexpand(shortcuts, TRUE);
    g_object_set_data(form, "shortcuts", cc_shortcuts_editor(shortcuts, p));
    GtkWidget *bars = preference_page(form, "scrollbars-page", "Scrollbars", "view-list-symbolic");
    scrollbar_controls(form, bars, TRUE);
    scrollbar_controls(form, bars, FALSE);
    caption(bars, "sub", "Horizontal bars use the same thickness and appear only when needed.");
    GtkWidget *editor =
        preference_page(form, "colors-page", "Theme editor", "preferences-color-symbolic");
    cc_palette_editor(form, editor);
    GtkWidget *paths =
        preference_page(form, "files-page", "Import & export", "folder-open-symbolic");
    cc_appearance_files(paths, form);
}

static void edit_colors(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_open_appearance(data, "color-bg");
}

static void build_settings(struct page *p)
{
    struct desk *d = p->desk;
    GObject *form = G_OBJECT(p->box);
    g_object_set_data(form, "syncing", GINT_TO_POINTER(1));
    GtkWidget *apply = action(p->header, "Apply", "primary", G_CALLBACK(apply_appearance), form);
    cc_control_name(apply, "Apply appearance    Ctrl+Enter");
    GtkWidget *cancel = action(p->header, "Cancel", "border", G_CALLBACK(cancel_appearance), d);
    cc_control_name(cancel, "Discard preview    Esc");
    g_object_set_data(form, "apply", apply);
    g_object_set_data(form, "cancel", cancel);
    gboolean defaults = !d->project || !*d->project;
    g_object_set_data(form, "defaults", GINT_TO_POINTER(defaults));
    GtkWidget *scope = stretch(caption(p->header, "sub", "Live preview    ·    %s",
                                       defaults ? "Home and new projects" : "This project"));
    g_object_set_data(form, "preview-scope", scope);
    GtkWidget *warning =
        action(p->header, "Check theme colors", "gold", G_CALLBACK(edit_colors), d);
    gtk_widget_set_visible(warning, FALSE);
    g_object_set_data(form, "color-warning", warning);
    GtkWidget *reset =
        action(p->header, "Restore defaults", "border", G_CALLBACK(reset_appearance), p);
    g_object_set_data(form, "reset", reset);
    GtkWidget *error = caption(
        p->content, "gold", "Cannot save appearance.ini. Check configuration folder permissions.");
    gtk_widget_set_visible(error, FALSE);
    g_object_set_data(form, "save-error", error);

    /* A narrow editor group stacks the sections. The shared action strip
     * stays reachable when scrolling the page at high magnification. */
    GtkWidget *flow = put(preferences(p), gtk_flow_box_new(), "settings");
    gtk_widget_set_valign(flow, GTK_ALIGN_START);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 2);
    gtk_widget_add_css_class(flow, "general");
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 1);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 1);
    const char *themes[] = {"Graphite",       "Daylight",         "Tango",
                            "High contrast",  "Carbon red",       "Nord",
                            "Solarized dark", "Solarized light",  "Forest",
                            "Paper",          "Catppuccin Mocha", "Tokyo Night",
                            "Dracula",        "Gruvbox Dark",     NULL};
    G_STATIC_ASSERT(G_N_ELEMENTS(themes) == CC_PRESET_COUNT + 1);
    const char *accents[] = {"Theme default", "Blue", "Deep red", "Teal", "Amber", NULL};
    GtkWidget *layout = section(flow, "Colors and layout", "preferences-color-symbolic");
    choice(form, layout, "palette", "Theme", themes);
    choice(form, layout, "accent", "Accent", accents);
    GtkWidget *colors = row(layout, 8);
    GtkWidget *enable =
        stretch(put(colors, gtk_check_button_new_with_label("Custom colors"), NULL));
    g_object_set_data(form, "custom-enabled", enable);
    action(colors, "Edit colors", "border", G_CALLBACK(edit_colors), d);
    GtkWidget *sample = column(layout, 0);
    gtk_widget_add_css_class(sample, "file-rows");
    sample_row(sample, TRUE, "Archive", "accent", "Active");
    sample_row(sample, FALSE, "Photo.jpg", "mint", "Verified");
    sample_row(sample, FALSE, "Notes.txt", "gold", "Pending");
    range(form, layout, FALSE);
    check(form, layout, "high-edges", "Stronger panel borders");
    check(form, layout, "stripes", "Alternating row colors");
    check(form, layout, "compact", "Compact spacing");
    GtkWidget *updates = row(layout, 8);
    stretch(caption(updates, NULL, "Scan updates (ms)"));
    GtkWidget *interval = put(updates, gtk_spin_button_new_with_range(
        CC_SCAN_MIN_MS, CC_SCAN_MAX_MS, 50), NULL);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(interval), TRUE);
    cc_control_name(interval, "Scan updates (ms)");
    gtk_widget_set_tooltip_text(interval,
                                "100 to 5000 ms between progress samples for new scans. Default 250 ms.");
    g_object_set_data(form, "scan-progress-ms", interval);

    GtkWidget *text = section(flow, "Text and fonts", "font-x-generic-symbolic");
    range(form, text, TRUE);
    cc_typography_controls(form, text, layout, G_CALLBACK(preview_controls));
    caption(text, "sample", "Archive  /  Q1    0O  1Il  []  Żź");
    caption(text, "sub", "Typeface    ·    Ctrl+U clears the filter");
    GtkWidget *list = font_picker(text, p);
    g_object_set_data(form, "font", g_object_get_data(G_OBJECT(list), "entry"));
    g_object_set_data(form, "typefaces", list);
    g_signal_connect_object(list, "row-selected", G_CALLBACK(font_preview), form, 0);
    g_signal_connect_object(list, "row-activated", G_CALLBACK(font_confirm), form, 0);
    preference_editors(p);
    accept_current_style(form, d);
    sync_controls(form, d);
}

void cc_open_appearance(struct desk *d, const char *control)
{
    struct page *p = cc_settings_tab(d);
    if (!p)
        return;
    GObject *form = G_OBJECT(p->box);
    if (!g_object_get_data(form, "typefaces"))
        build_settings(p);
    GtkWidget *field = g_object_get_data(form, control ? control : "palette");
    if (field) {
        GtkNotebook *book = g_object_get_data(form, "preferences");
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i) {
            GtkWidget *page = gtk_notebook_get_nth_page(book, i);
            if (page == field || gtk_widget_is_ancestor(field, page))
                gtk_notebook_set_current_page(book, i);
        }
        if (!gtk_widget_get_sensitive(field) && field == g_object_get_data(form, "palette"))
            field = g_object_get_data(form, "custom-enabled");
        gtk_widget_grab_focus(field);
        if (!g_strcmp0(control, "font"))
            refresh_fonts(NULL, g_object_get_data(form, "typefaces"));
    }
}

static void open_settings(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_open_appearance(data, "palette");
}

void appearance_button(GtkWidget *parent, struct desk *d)
{
    GtkWidget *button = action(parent, "Appearance", NULL, G_CALLBACK(open_settings), d);
    cc_control_name(button, "Appearance    Ctrl+,");
    g_object_set_data(G_OBJECT(d->window), "appearance", button);
}
