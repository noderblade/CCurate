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

/* Font discovery owns a private font map. The worker never borrows a GTK
 * widget, a display font map or the lifetime of the open project. */
struct face {
    char *family, *title, *search;
    guint weight, builtin;
    PangoStyle style;
};

enum { page_size = 24 };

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

/* Paint at most one page, using the current UI font. The sample and workspace
 * preview only the selected face. Never shape every installed face on open. */
static void show_fonts(GtkListBox *list)
{
    GObject *obj = G_OBJECT(list);
    struct desk *d = g_object_get_data(obj, "desk");
    GPtrArray *defaults = g_object_get_data(obj, "defaults");
    GPtrArray *index = g_object_get_data(obj, "index");
    GtkListBoxRow *active = NULL;
    const char *current = d->custom_font ? d->custom_font : families[d->family];
    const char *term = g_object_get_data(obj, "term");
    guint start = GPOINTER_TO_UINT(g_object_get_data(obj, "start"));
    guint matches = 0;
    g_object_set_data(obj, "loading", GINT_TO_POINTER(1));
    GtkListBoxRow *child;
    while ((child = gtk_list_box_get_row_at_index(list, 0)))
        gtk_list_box_remove(list, GTK_WIDGET(child));
    guint total = defaults->len + (index ? index->len : 0);
    for (guint i = 0; i < total; ++i) {
        struct face *f = i < defaults->len ? defaults->pdata[i] : index->pdata[i - defaults->len];
        if (term && !strstr(f->search, term))
            continue;
        if (matches++ < start || matches > start + page_size)
            continue;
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
        if (!strcmp(f->family, current) && f->weight == d->font_weight &&
            f->style == d->font_style)
            active = GTK_LIST_BOX_ROW(item);
    }
    gtk_list_box_select_row(list, active);
    gtk_widget_set_sensitive(g_object_get_data(obj, "prev"), start > 0);
    gtk_widget_set_sensitive(g_object_get_data(obj, "next"), matches > start + page_size);
    GtkLabel *status = g_object_get_data(obj, "status");
    g_autofree char *range = g_strdup_printf("%u–%u / %u", matches ? start + 1 : 0,
                                            MIN(matches, start + page_size), matches);
    gtk_label_set_text(status, g_object_get_data(obj, "lookup") ? "Loading…" : range);
    g_object_set_data(obj, "loading", NULL);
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
    g_object_set_data(obj, "start", NULL);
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
    g_object_set_data(obj, "start", NULL);
    if (!g_object_get_data(obj, "index"))
        refresh_fonts(NULL, data);
    show_fonts(GTK_LIST_BOX(data));
}

static void turn_page(GtkWidget *button, gpointer data)
{
    GObject *obj = G_OBJECT(data);
    guint start = GPOINTER_TO_UINT(g_object_get_data(obj, "start"));
    if (button == g_object_get_data(obj, "prev"))
        start -= MIN(start, (guint)page_size);
    else
        start += page_size;
    g_object_set_data(obj, "start", GUINT_TO_POINTER(start));
    GtkScrolledWindow *frame = g_object_get_data(obj, "frame");
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(frame), 0);
    show_fonts(GTK_LIST_BOX(data));
}

static void font_confirm(GtkListBox *list, GtkListBoxRow *item, gpointer data)
{
    if (item && gtk_widget_get_child_visible(GTK_WIDGET(item))) {
        gtk_list_box_select_row(list, item);
        GtkWidget *apply = data;
        apply_appearance(apply, g_object_get_data(G_OBJECT(apply), "desk"));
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
    GtkWidget *popup = gtk_widget_get_ancestor(form, GTK_TYPE_POPOVER);
    if (!focus || !popup || gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER) != popup)
        return FALSE;
    GtkEditable *entry = g_object_get_data(G_OBJECT(list), "entry");
    GdkModifierType mods = state & gtk_accelerator_get_default_mod_mask();
    if (!mods && key == GDK_KEY_F5) {
        refresh_fonts(NULL, list);
        return TRUE;
    }
    if (mods == GDK_CONTROL_MASK && (key == GDK_KEY_0 || key == GDK_KEY_KP_0)) {
        gtk_spin_button_set_value(g_object_get_data(G_OBJECT(popup), "scale"), 100);
        return TRUE;
    }
    if (mods == GDK_CONTROL_MASK && gdk_keyval_to_lower(key) == GDK_KEY_u) {
        gtk_editable_set_text(entry, "");
        gtk_widget_grab_focus(GTK_WIDGET(entry));
        return TRUE;
    }
    /* Only the filter needs help navigating its results. Let the list, page
     * buttons, palette and scale keep their native activation and cursor keys. */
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

static GtkWidget *font_menu(GtkWidget *box, struct desk *d)
{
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
    gtk_widget_set_size_request(frame, 260, 135);
    g_object_set_data(G_OBJECT(list), "frame", frame);
    g_object_set_data(G_OBJECT(list), "entry", entry);
    g_object_set_data(G_OBJECT(list), "desk", d);
    GPtrArray *defaults = g_ptr_array_new_with_free_func(free_face);
    for (guint i = 0; families[i]; ++i) {
        struct face *f = new_face(families[i], NULL, 0, PANGO_STYLE_NORMAL);
        f->builtin = i;
        g_ptr_array_add(defaults, f);
    }
    if (d->custom_font)
        g_ptr_array_add(defaults, new_face(d->custom_font, "Current", d->font_weight, d->font_style));
    g_object_set_data_full(G_OBJECT(list), "defaults", defaults, (GDestroyNotify)g_ptr_array_unref);
    action(bar, "Browse fonts    F5", "border", G_CALLBACK(refresh_fonts), list);
    GtkWidget *nav = row(section, 6);
    GtkWidget *prev = action(nav, "Previous", "link", G_CALLBACK(turn_page), list);
    GtkWidget *status = stretch(caption(nav, "sub", "%s", ""));
    GtkWidget *next = action(nav, "Next", "link", G_CALLBACK(turn_page), list);
    g_object_set_data(G_OBJECT(list), "prev", prev);
    g_object_set_data(G_OBJECT(list), "status", status);
    g_object_set_data(G_OBJECT(list), "next", next);
    show_fonts(GTK_LIST_BOX(list));
    g_signal_connect_object(entry, "changed", G_CALLBACK(font_filter), list, 0);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect_object(keys, "key-pressed", G_CALLBACK(appearance_key), list, 0);
    gtk_widget_add_controller(box, keys);
    return list;
}

void restore_appearance(struct desk *d, GKeyFile *key)
{
    double scale = g_key_file_get_double(key, "ui", "scale", NULL);
    d->scale = isfinite(scale) && scale ? CLAMP(scale, 50, 400) : 100;
    d->compact = g_key_file_get_boolean(key, "ui", "compact", NULL);
    d->palette = g_key_file_get_integer(key, "ui", "palette", NULL);
    if (d->palette > 9)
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
    theme(d);
}

void save_appearance(const struct desk *d, GKeyFile *key)
{
    g_key_file_set_integer(key, "ui", "palette", d->palette);
    g_key_file_set_integer(key, "ui", "font", d->family);
    g_key_file_set_integer(key, "ui", "font-weight", d->font_weight);
    g_key_file_set_integer(key, "ui", "font-style", d->font_style);
    if (d->custom_font) {
        g_key_file_set_string(key, "ui", "font-name", d->custom_font);
    }
    g_key_file_set_double(key, "ui", "scale", d->scale);
    g_key_file_set_boolean(key, "ui", "compact", d->compact);
}

static int px(const struct desk *d, int normal)
{
    return MAX(1, (int)((normal * d->scale + 50) / 100));
}

char *appearance_css(struct desk *d)
{
    if (!d->scale)
        d->scale = 100;
    g_autoptr(GString) css = g_string_new(NULL);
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
    if (d->scale != 100) {
        g_string_append_printf(
            css,
            "window.cc, .cc notebook, .cc stack, .cc button, .cc entry, .cc dropdown "
            "{font-size:%dpx;}"
            ".cc .small {font-size:%dpx;} .cc .mono {font-size:%dpx;}"
            ".cc .title {font-size:%dpx;} .cc .brand {font-size:%dpx;}"
            ".cc .lead {font-size:%dpx;} .cc .strong,.cc button.strong {font-size:%dpx;}"
            ".cc .welcome button {font-size:%dpx;}",
            px(d, 14), px(d, 12), px(d, 13), px(d, 26), px(d, 48), px(d, 20), px(d, 16), px(d, 18));
    }
    g_string_append(css, ".cc .typefaces {background:@tab;color:@fg;}"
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
    if (d->palette == 3)
        g_string_append(
            css, ".cc button,.cc entry {border:1px solid @line;}"
                 ".cc button:focus-visible, .cc entry:focus-within {outline:3px solid @blue;}"
                 ".cc button.primary:focus-visible {outline:3px solid white;}");
    return g_string_free(g_steal_pointer(&css), FALSE);
}

void zoom(struct desk *d, double amount)
{
    double scale = d->scale + amount;
    d->scale = amount ? CLAMP(scale, 50, 400) : 100;
    theme(d);
    g_autofree char *notice = g_strdup_printf("Text scale    /    %g%%", d->scale);
    message(d, notice);
}

static void read_controls(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    GObject *obj = G_OBJECT(button);
    GtkListBox *font = g_object_get_data(obj, "family");
    GtkListBoxRow *chosen = gtk_list_box_get_selected_row(font);
    if (chosen) {
        GObject *item = G_OBJECT(chosen);
        const char *name = g_object_get_data(item, "family");
        d->font_weight = GPOINTER_TO_UINT(g_object_get_data(item, "weight"));
        d->font_style = GPOINTER_TO_INT(g_object_get_data(item, "style"));
        g_clear_pointer(&d->custom_font, g_free);
        d->family = 1;
        if (!d->font_weight) {
            d->family = GPOINTER_TO_UINT(g_object_get_data(item, "builtin"));
        } else {
            d->custom_font = g_strdup(name);
        }
    }
    d->palette = gtk_drop_down_get_selected(g_object_get_data(obj, "palette"));
    d->scale = gtk_spin_button_get_value(g_object_get_data(obj, "scale"));
    d->compact = gtk_check_button_get_active(g_object_get_data(obj, "compact"));
    theme(d);
}

static void preview_controls(GObject *control, GParamSpec *prop, gpointer data)
{
    (void)control;
    (void)prop;
    GtkWidget *apply = data;
    if (gtk_widget_get_mapped(apply)) {
        read_controls(apply, g_object_get_data(G_OBJECT(apply), "desk"));
    }
}

static void font_preview(GtkListBox *list, GtkListBoxRow *item, gpointer data)
{
    if (item && !g_object_get_data(G_OBJECT(list), "loading")) {
        preview_controls(G_OBJECT(list), NULL, data);
    }
}

static void discard_preview(GtkPopover *popover, gpointer data)
{
    struct desk *d = data;
    GObject *list = g_object_get_data(G_OBJECT(popover), "typefaces");
    if (list)
        g_object_set_data(list, "lookup", NULL);
    g_autoptr(GKeyFile) saved = g_object_steal_data(G_OBJECT(popover), "original-style");
    if (saved && !d->closing) {
        restore_appearance(d, saved);
    }
}

static void apply_appearance(GtkWidget *button, gpointer data)
{
    GtkWidget *popover = gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER);
    read_controls(button, data);
    g_object_set_data(G_OBJECT(popover), "original-style", NULL);
    gtk_popover_popdown(GTK_POPOVER(popover));
}

static void reset_scale(GtkWidget *widget, gpointer data)
{
    (void)widget;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(data), 100);
}

static void appearance_menu(GtkMenuButton *menu, gpointer data)
{
    struct desk *d = data;
    /* Closing the last detached preview can leave the window without a
     * focus target. Give GTK a return point before it maps the popover. */
    if (!gtk_window_get_focus(GTK_WINDOW(d->window)))
        gtk_widget_grab_focus(GTK_WIDGET(menu));
    GtkWidget *popover = GTK_WIDGET(gtk_menu_button_get_popover(menu));
    GKeyFile *original = g_key_file_new();
    save_appearance(d, original);
    g_object_set_data_full(G_OBJECT(popover), "original-style", original,
                           (GDestroyNotify)g_key_file_unref);
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 295, -1);
    caption(box, "small", "COLOR THEME");
    const char *options[] = {
        "Graphite",       "Daylight",        "Tango",  "High contrast", "Carbon red", "Nord",
        "Solarized dark", "Solarized light", "Forest", "Paper",         NULL};
    GtkWidget *palette = put(box, gtk_drop_down_new_from_strings(options), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(palette), d->palette);
    caption(box, "small", "TYPEFACE    /    Ctrl+U clears the filter");
    GtkWidget *family = font_menu(box, d);
    GtkWidget *line = row(box, 8);
    stretch(caption(line, "strong", "Text scale"));
    GtkWidget *scale = put(line, gtk_spin_button_new_with_range(50, 400, 12.5), NULL);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(scale), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(scale), d->scale);
    GtkAdjustment *adjustment = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(scale));
    GtkWidget *slider = put(box, gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, adjustment), NULL);
    gtk_scale_set_digits(GTK_SCALE(slider), 1);
    action(line, "Reset", "border", G_CALLBACK(reset_scale), scale);
    caption(line, "mono", "%%");
    GtkWidget *compact = put(box, gtk_check_button_new_with_label("Compact spacing"), NULL);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(compact), d->compact);
    caption(box, "sub", "Live preview    /    Esc to discard    ·    Ctrl+0 to reset zoom");
    GtkWidget *sample = row(box, 10);
    caption(sample, "mint", "Verified");
    caption(sample, "gold", "Pending");
    caption(sample, "link", "Planned");
    caption(sample, "mono", "0O  1Il  []  Żź");
    GtkWidget *apply = action(box, "Apply appearance", "primary", G_CALLBACK(apply_appearance), d);
    g_object_set_data(G_OBJECT(apply), "family", family);
    g_object_set_data(G_OBJECT(apply), "palette", palette);
    g_object_set_data(G_OBJECT(apply), "scale", scale);
    g_object_set_data(G_OBJECT(apply), "compact", compact);
    g_object_set_data(G_OBJECT(apply), "desk", d);
    g_object_set_data(G_OBJECT(popover), "font", g_object_get_data(G_OBJECT(family), "entry"));
    g_object_set_data(G_OBJECT(popover), "typefaces", family);
    GtkWidget *cancel = put(box, gtk_button_new_with_label("Cancel"), "border");
    g_signal_connect_object(cancel, "clicked", G_CALLBACK(gtk_popover_popdown), popover,
                            G_CONNECT_SWAPPED);
    g_object_set_data(G_OBJECT(popover), "palette", palette);
    g_object_set_data(G_OBJECT(popover), "scale", scale);
    cc_menu_content(popover, box);
    g_signal_connect_object(family, "row-selected", G_CALLBACK(font_preview), apply, 0);
    g_signal_connect_object(family, "row-activated", G_CALLBACK(font_confirm), apply, 0);
    g_signal_connect_object(palette, "notify::selected", G_CALLBACK(preview_controls), apply, 0);
    g_signal_connect_object(scale, "notify::value", G_CALLBACK(preview_controls), apply, 0);
    g_signal_connect_object(compact, "notify::active", G_CALLBACK(preview_controls), apply, 0);
}

void appearance_button(GtkWidget *parent, struct desk *d)
{
    GtkWidget *menu = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Appearance");
    GtkWidget *popover = gtk_popover_new();
    g_signal_connect(popover, "closed", G_CALLBACK(discard_preview), d);
    g_object_set_data(G_OBJECT(d->window), "appearance", menu);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
    gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(menu), appearance_menu, d, NULL);
}

void cc_open_appearance(struct desk *d, const char *control)
{
    GtkMenuButton *menu = g_object_get_data(G_OBJECT(d->window), "appearance");
    if (!menu) {
        return;
    }
    gtk_menu_button_popup(menu);
    GtkPopover *popover = gtk_menu_button_get_popover(menu);
    GtkWidget *field = g_object_get_data(G_OBJECT(popover), control);
    if (field) {
        gtk_widget_grab_focus(field);
        if (!strcmp(control, "font"))
            refresh_fonts(NULL, g_object_get_data(G_OBJECT(popover), "typefaces"));
    }
}
