#include "ui.h"
#include "appearance_io.h"
#include "icons.h"
#include "typography.h"
#include <fcntl.h>
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#endif

GtkWidget *put(GtkWidget *parent, GtkWidget *widget, const char *style)
{
    /* GTK reserves link for hyperlinks and title for window decorations.
     * Keep our in-app actions and section headings out of those selectors. */
    if (style) {
        const char *role = !strcmp(style, "link") ? "navigate" :
                           !strcmp(style, "title") ? "section-title" : style;
        gtk_widget_add_css_class(widget, role);
    }
    if (parent)
        gtk_box_append(GTK_BOX(parent), widget);
    return widget;
}

/* A split can submit a fresh request in the same event that closes the
 * last window. Keep the application and its engine alive until even those
 * workers have returned and their main-context callbacks have finished. */
static void background_finished(GObject *task, GParamSpec *property, gpointer data)
{
    (void)task;
    (void)property;
    g_application_release(data);
}

void cc_background(GTask *task, GTaskThreadFunc run)
{
    GApplication *app = g_application_get_default();
    if (app) {
        g_application_hold(app);
        g_signal_connect(task, "notify::completed", G_CALLBACK(background_finished), app);
    }
    g_task_run_in_thread(task, run);
}

GtkWidget *row(GtkWidget *parent, int spacing)
{
    return put(parent, gtk_box_new(GTK_ORIENTATION_HORIZONTAL, spacing), NULL);
}

GtkWidget *column(GtkWidget *parent, int spacing)
{
    return put(parent, gtk_box_new(GTK_ORIENTATION_VERTICAL, spacing), NULL);
}

GtkWidget *stretch(GtkWidget *widget)
{
    gtk_widget_set_hexpand(widget, TRUE);
    return widget;
}

/* GTK can query the pointer on every tooltip update to a visible widget,
 * even during construction of a detached table. Install the same native
 * tooltip before showing a new cell. Never hide a rooted control or reveal
 * a control the caller has already hidden. */
void cc_initial_tooltip(GtkWidget *widget, const char *text)
{
    gboolean building = !gtk_widget_get_root(widget) && gtk_widget_get_visible(widget);
    if (building)
        gtk_widget_set_visible(widget, FALSE);
    gtk_widget_set_tooltip_text(widget, text);
    if (building)
        gtk_widget_set_visible(widget, TRUE);
}

GtkWidget *caption(GtkWidget *parent, const char *style, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    g_autofree char *text = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    g_autofree char *utf8 = g_utf8_make_valid(text, -1);
    GtkWidget *widget = gtk_label_new(utf8);
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_END);
    cc_initial_tooltip(widget, utf8);
    return put(parent, widget, style);
}

GtkWidget *action(GtkWidget *parent, const char *title, const char *style, GCallback fn,
                  gpointer context)
{
    g_autofree char *utf8 = g_utf8_make_valid(title, -1);
    GtkWidget *button = gtk_button_new_with_label(utf8);
    GtkWidget *child = gtk_button_get_child(GTK_BUTTON(button));
    gtk_label_set_xalign(GTK_LABEL(child), style && g_str_equal(style, "primary") ? .5 : 0);
    gtk_label_set_ellipsize(GTK_LABEL(child), PANGO_ELLIPSIZE_END);
    cc_initial_tooltip(button, utf8);
    if (fn)
        g_signal_connect(button, "clicked", fn, context);
    return put(parent, button, style);
}

void cc_button_icon(GtkWidget *button, const char *name)
{
    GtkWidget *label_widget = gtk_button_get_child(GTK_BUTTON(button));
    g_return_if_fail(GTK_IS_LABEL(label_widget));
    GtkWidget *line = row(NULL, 8);
    put(line, cc_icon(name), "action-icon");
    g_object_ref(label_widget);
    gtk_button_set_child(GTK_BUTTON(button), line);
    put(line, label_widget, NULL);
    g_object_unref(label_widget);
    gtk_widget_set_can_target(line, FALSE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   gtk_label_get_text(GTK_LABEL(label_widget)), -1);
}

void cc_control_name(GtkWidget *control, const char *name)
{
    g_autofree char *text = g_utf8_make_valid(name, -1);
    cc_initial_tooltip(control, text);
    gtk_accessible_update_property(GTK_ACCESSIBLE(control), GTK_ACCESSIBLE_PROPERTY_LABEL, text, -1);
}

static void field_name(GtkEntry *entry, GParamSpec *property, gpointer data)
{
    (void)property;
    (void)data;
    const char *hint = gtk_entry_get_placeholder_text(entry);
    if (hint && *hint)
        gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, hint, -1);
    else
        gtk_accessible_reset_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL);
}

void cc_field_problem(GtkWidget *entry, const char *hint)
{
    GtkWidget *hint_label = g_object_get_data(G_OBJECT(entry), "field-hint");
    gtk_label_set_text(GTK_LABEL(hint_label), hint ? hint : "");
    gtk_widget_set_visible(hint_label, hint != NULL);
    gtk_accessible_update_state(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_STATE_INVALID,
                                hint ? GTK_ACCESSIBLE_INVALID_TRUE : GTK_ACCESSIBLE_INVALID_FALSE,
                                -1);
}

static void field_edited(GtkEditable *entry, gpointer data)
{
    (void)data;
    cc_field_problem(GTK_WIDGET(entry), NULL);
}

void cc_field_hint(GtkWidget *box, GtkWidget *entry)
{
    GtkWidget *hint_label = caption(box, "gold", "%s", "");
    gtk_label_set_wrap(GTK_LABEL(hint_label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(hint_label), 36);
    gtk_widget_set_visible(hint_label, FALSE);
    gtk_accessible_update_relation(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_RELATION_DESCRIBED_BY,
                                   hint_label, NULL, -1);
    g_object_set_data(G_OBJECT(entry), "field-hint", hint_label);
    g_signal_connect_object(entry, "changed", G_CALLBACK(field_edited), hint_label, 0);
}

GtkWidget *input(GtkWidget *parent, const char *placeholder, const char *value)
{
    GtkWidget *w = put(parent, gtk_entry_new(), NULL);
    g_signal_connect(w, "notify::placeholder-text", G_CALLBACK(field_name), NULL);
    gtk_entry_set_placeholder_text(GTK_ENTRY(w), placeholder);
    if (value)
        gtk_editable_set_text(GTK_EDITABLE(w), value);
    return stretch(w);
}

/* The CSS provider is shared by the windows on this display. Store only
 * the visibility bits there, never references to windows or project data.
 * A new or previously hidden tab picks up the current settings on map. */
enum { show_file_scroll = 1, show_ui_scroll = 2 };

static void scroll_policy(GtkWidget *frame, gpointer unused)
{
    (void)unused;
    GdkDisplay *display = gtk_widget_get_display(frame);
    guint flags = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(display), "cc-scroll-policy"));
    guint bit = gtk_widget_has_css_class(frame, "file-scroll") ? show_file_scroll : show_ui_scroll;
    GtkScrolledWindow *window = GTK_SCROLLED_WINDOW(frame);
    GtkPolicyType x, y;
    gtk_scrolled_window_get_policy(window, &x, &y);
    if (y != GTK_POLICY_AUTOMATIC && y != GTK_POLICY_ALWAYS) {
        return;
    }
    /* A notebook shell and its inner list would otherwise reserve two
     * adjacent tracks even when the shell fits entirely in its pane. */
    gboolean shell = gtk_widget_has_css_class(frame, "scroll-shell");
    GtkPolicyType prefer = !shell && (flags & bit) ? GTK_POLICY_ALWAYS : GTK_POLICY_AUTOMATIC;
    if (y != prefer) {
        gtk_scrolled_window_set_policy(window, x, prefer);
    }
}

static void refresh_scrollbars(GtkWidget *widget)
{
    if (!gtk_widget_get_mapped(widget)) {
        return;
    }
    if (GTK_IS_SCROLLED_WINDOW(widget) && gtk_widget_has_css_class(widget, "cc-scroll")) {
        scroll_policy(widget, NULL);
    }
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child)) {
        refresh_scrollbars(child);
    }
}

static void scrollbar_preferences(const struct desk *d)
{
    GdkDisplay *display = d->window ? gtk_widget_get_display(d->window) : gdk_display_get_default();
    guint flags = (d->file_scroll_always ? show_file_scroll : 0) |
                  (d->ui_scroll_always ? show_ui_scroll : 0);
    if (!display || flags == GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(display),
                                                               "cc-scroll-policy"))) {
        return;
    }
    g_object_set_data(G_OBJECT(display), "cc-scroll-policy", GUINT_TO_POINTER(flags));
    GListModel *windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
        g_autoptr(GtkWidget) window = g_list_model_get_item(windows, i);
        if (gtk_widget_get_display(window) == display) {
            refresh_scrollbars(window);
        }
    }
}

GtkWidget *cc_panel_scroll(GtkWidget *frame)
{
    gtk_widget_remove_css_class(frame, "file-scroll");
    if (gtk_widget_get_mapped(frame)) {
        scroll_policy(frame, NULL);
    }
    return frame;
}

GtkWidget *cc_file_scroll(GtkWidget *frame)
{
    gtk_widget_add_css_class(frame, "file-scroll");
    if (gtk_widget_get_mapped(frame)) {
        scroll_policy(frame, NULL);
    }
    return frame;
}

/* Keep the thumb in its own gutter so it cannot cover row actions.
 * Let GTK handle the wheel, touchpad, keyboard and focus adjustments. */
GtkWidget *cc_scrolled_window_new(void)
{
    GtkWidget *frame = gtk_scrolled_window_new();
    gtk_widget_add_css_class(frame, "cc-scroll");
    g_signal_connect(frame, "map", G_CALLBACK(scroll_policy), NULL);
    gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(frame), FALSE);
    gtk_scrolled_window_set_kinetic_scrolling(GTK_SCROLLED_WINDOW(frame), FALSE);
    return frame;
}

GtkWidget *scroll(GtkWidget *parent, GtkWidget *content)
{
    GtkWidget *w = stretch(put(parent, cc_scrolled_window_new(), NULL));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(w), content);
    gtk_widget_set_vexpand(w, TRUE);
    return w;
}

/* Popovers get clipped to their monitor by GTK. Keep the whole form, including
 * confirmation controls, reachable when the text exceeds the available area. */
void cc_menu_content(GtkWidget *popover, GtkWidget *content)
{
    GtkWidget *parent_window = GTK_WIDGET(gtk_widget_get_root(popover));
    int width = parent_window ? gtk_widget_get_width(parent_window) : 0;
    int height = parent_window ? gtk_widget_get_height(parent_window) : 0;
    GtkScrolledWindow *frame = GTK_SCROLLED_WINDOW(cc_scrolled_window_new());
    gtk_scrolled_window_set_max_content_width(frame, width ? MAX(240, width - 88) : 960);
    gtk_scrolled_window_set_max_content_height(frame, height ? MAX(180, height - 200) : 500);
    gtk_scrolled_window_set_propagate_natural_width(frame, TRUE);
    gtk_scrolled_window_set_propagate_natural_height(frame, TRUE);
    GtkWidget *viewport = gtk_viewport_new(NULL, NULL);
    gtk_scrollable_set_hscroll_policy(GTK_SCROLLABLE(viewport), GTK_SCROLL_NATURAL);
    gtk_scrollable_set_vscroll_policy(GTK_SCROLLABLE(viewport), GTK_SCROLL_NATURAL);
    gtk_viewport_set_scroll_to_focus(GTK_VIEWPORT(viewport), TRUE);
    gtk_viewport_set_child(GTK_VIEWPORT(viewport), content);
    gtk_scrolled_window_set_child(frame, viewport);
    gtk_popover_set_child(GTK_POPOVER(popover), GTK_WIDGET(frame));
}

GtkWidget *cc_menu_get_content(GtkWidget *popover)
{
    GtkWidget *frame = gtk_popover_get_child(GTK_POPOVER(popover));
    if (!frame) {
        return NULL;
    }
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(frame));
    return gtk_viewport_get_child(GTK_VIEWPORT(viewport));
}

void clear_box(GtkWidget *box)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(box)))
        gtk_box_remove(GTK_BOX(box), child);
}

void replace(char **dest, const char *value)
{
    char *copy = g_strdup(value ? value : "");
    g_free(*dest);
    *dest = copy;
}

char *size_text(const char *value)
{
    return g_format_size_full(g_ascii_strtoull(value, NULL, 10), G_FORMAT_SIZE_IEC_UNITS);
}

char **fields(const char *line, size_t count)
{
    char **values = g_strsplit(line, "\t", -1);
    if (g_strv_length(values) < count) {
        g_strfreev(values);
        return NULL;
    }
    for (char **v = values; *v; v++) {
        char *to = *v;
        for (char *from = *v; *from; from++) {
            if (*from == '%' && g_ascii_isxdigit(from[1]) && g_ascii_isxdigit(from[2])) {
                int n = 16 * g_ascii_xdigit_value(from[1]) + g_ascii_xdigit_value(from[2]);
                if (n) {
                    *to++ = (char)n;
                    from += 2;
                    continue;
                }
            }
            *to++ = *from;
        }
        *to = 0;
    }
    return values;
}

char **lookup(struct desk *d, const char *id)
{
    for (guint i = 0; i < d->sources->len; i++) {
        char **s = g_ptr_array_index(d->sources, i);
        if (!g_strcmp0(s[uuid], id))
            return s;
    }
    return NULL;
}

/* Keep a recent tail for the widget. Full diagnostics stay in the user's
 * private state directory and never become a second source of job state. */
enum { history_size = 128 * 1024 };

#ifdef G_OS_UNIX
static int open_log(const char *file, gboolean append)
{
    int flags = append ? O_WRONLY | O_APPEND | O_CREAT : O_RDONLY;
    int fd = g_open(file, flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0)
        return -1;
    struct stat st;
    if (fstat(fd, &st) || st.st_uid != geteuid() || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        (st.st_mode & 0077)) {
        close(fd);
        errno = EACCES;
        return -1;
    }
    return fd;
}
#endif

void load_diagnostics(struct desk *d)
{
    g_clear_pointer(&d->log_path, g_free);
    g_string_truncate(d->log, 0);
    d->log_failed = FALSE;
#ifdef G_OS_UNIX
    g_autofree char *dir = g_build_filename(g_get_user_state_dir(), "ccurate", NULL);
    if (g_mkdir_with_parents(dir, 0700)) {
        d->log_failed = TRUE;
        return;
    }
    g_autofree char *path = g_canonicalize_filename(d->project, NULL);
    g_autofree char *key = g_compute_checksum_for_string(G_CHECKSUM_SHA256, path, -1);
    d->log_path = g_strdup_printf("%s/%s.log", dir, key);
    int fd = open_log(d->log_path, FALSE);
    if (fd < 0) {
        d->log_failed = errno != ENOENT;
        return;
    }
    off_t size = lseek(fd, 0, SEEK_END);
    off_t offset = MAX(0, size - history_size);
    g_autofree char *data = g_malloc(history_size + 1);
    ssize_t n = pread(fd, data, history_size, offset);
    close(fd);
    if (n < 0) {
        d->log_failed = TRUE;
        return;
    }
    data[n] = 0;
    g_autofree char *clean = g_utf8_make_valid(data, n);
    g_auto(GStrv) lines = g_strsplit(clean, "\n", -1);
    for (guint i = 0; lines[i]; i++) {
        if ((i || !offset) && *lines[i]) {
            g_string_prepend_c(d->log, '\n');
            g_string_prepend(d->log, lines[i]);
        }
    }
#endif
}

static const char *const levels[] = {"All activity", "Warnings and errors", "Errors",
                                     "Information", "Warnings", "Debug", NULL};

static void display_records(struct page *p)
{
    if (!p->activity_text || !p->log_filter) {
        return;
    }
    const char *records = g_object_get_data(G_OBJECT(p->box), "activity-snapshot");
    if (!records) {
        records = p->desk->log->str;
    }
    const char *tags[] = {NULL, NULL, "\tERROR\t", "\tINFO\t", "\tWARN\t", "\tDEBUG\t"};
    guint level = gtk_drop_down_get_selected(GTK_DROP_DOWN(p->log_filter));
    p->activity_level = level < G_N_ELEMENTS(tags) ? level : 0;
    if (!p->activity_level) {
        gtk_label_set_text(GTK_LABEL(p->activity_text), records);
        return;
    }
    g_autoptr(GString) filtered = g_string_new("");
    g_auto(GStrv) lines = g_strsplit(records, "\n", -1);
    for (char **s = lines; *s; s++) {
        const char *field = strchr(*s, '\t');
        if (field && (level == 1 ? g_str_has_prefix(field, tags[2]) ||
                                     g_str_has_prefix(field, tags[4])
                                 : g_str_has_prefix(field, tags[level]))) {
            g_string_append_printf(filtered, "%s\n", *s);
        }
    }
    gtk_label_set_text(GTK_LABEL(p->activity_text),
                       filtered->len ? filtered->str : "No matching recent entries");
}

void display_log(struct page *p)
{
    if (p->activity_text) {
        GtkWidget *warning = g_object_get_data(G_OBJECT(p->activity_text), "log-warning");
        gtk_widget_set_visible(warning, p->desk->log_failed);
    }
    if (!p->activity_paused) {
        display_records(p);
    }
}

static void filter_log(GtkDropDown *control, GParamSpec *property, gpointer data)
{
    (void)control;
    (void)property;
    display_records(data);
}

static void follow_log(GtkCheckButton *toggle, gpointer data)
{
    struct page *p = data;
    p->activity_paused = !gtk_check_button_get_active(toggle);
    /* Refreshing Jobs replaces its controls. Keep the frozen records with
     * the tab until the user explicitly resumes following this log. */
    GObject *page_box = G_OBJECT(p->box);
    if (p->activity_paused) {
        if (!g_object_get_data(page_box, "activity-snapshot"))
            g_object_set_data_full(page_box, "activity-snapshot", g_strdup(p->desk->log->str),
                                   g_free);
    } else {
        g_object_set_data(page_box, "activity-snapshot", NULL);
        GtkAdjustment *vertical = g_object_get_data(G_OBJECT(toggle), "vertical");
        gtk_adjustment_set_value(vertical, 0);
        display_records(p);
    }
}

static void pause_log(GtkAdjustment *vertical, gpointer data)
{
    if (gtk_adjustment_get_value(vertical) > 1.) {
        gtk_check_button_set_active(GTK_CHECK_BUTTON(data), FALSE);
    }
}

void cc_activity_focus(struct page *p, guint key)
{
    if (!p->activity_text || !p->log_filter) {
        return;
    }
    if (key == GDK_KEY_l) {
        gtk_widget_grab_focus(p->log_filter);
        gtk_widget_activate(p->log_filter);
        return;
    }
    GtkCheckButton *toggle = g_object_get_data(G_OBJECT(p->activity_text), "follow");
    if (key == GDK_KEY_End) {
        gtk_check_button_set_active(toggle, TRUE);
    }
    gtk_widget_grab_focus(p->activity_text);
}

void cc_activity_controls(struct page *p, GtkWidget *box)
{
    GtkWidget *filters = row(box, 6);
    stretch(caption(filters, "small", "ACTIVITY    /    NEWEST FIRST"));
    p->log_filter = put(filters, gtk_drop_down_new_from_strings(levels), NULL);
    if (p->activity_level < G_N_ELEMENTS(levels) - 1) {
        gtk_drop_down_set_selected(GTK_DROP_DOWN(p->log_filter), p->activity_level);
    }
    GtkWidget *toggle = put(filters, gtk_check_button_new_with_label("Follow latest"), NULL);
    gtk_widget_set_tooltip_text(toggle, "Scroll down to pause. Ctrl+Shift+End resumes updates.");
    GtkWidget *warning = caption(box, "gold",
        "Activity log unavailable. Check free space and permissions, then reopen the project.");
    gtk_widget_set_visible(warning, p->desk->log_failed);
    if (p->desk->log_path) {
        GtkWidget *file = caption(box, "sub", "%s", p->desk->log_path);
        gtk_label_set_selectable(GTK_LABEL(file), TRUE);
    } else if (!p->desk->log_failed) {
        caption(box, "sub", "Showing session messages only.");
    }
    GtkWidget *log = p->activity_text = caption(NULL, "mono", "%s", "");
    gtk_label_set_selectable(GTK_LABEL(log), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(log), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(log), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(log), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(log), 85);
    gtk_label_set_yalign(GTK_LABEL(log), 0);
    gtk_widget_set_focusable(log, TRUE);
    GtkWidget *window = scroll(box, log);
    gtk_widget_set_size_request(window, 280, 190);
    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(window));
    g_object_set_data(G_OBJECT(log), "log-warning", warning);
    g_object_set_data(G_OBJECT(log), "follow", toggle);
    g_object_set_data(G_OBJECT(toggle), "vertical", vertical);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(toggle), !p->activity_paused);
    g_signal_connect(p->log_filter, "notify::selected", G_CALLBACK(filter_log), p);
    g_signal_connect(toggle, "toggled", G_CALLBACK(follow_log), p);
    g_signal_connect_object(vertical, "value-changed", G_CALLBACK(pause_log), toggle, 0);
    follow_log(GTK_CHECK_BUTTON(toggle), p);
    display_records(p);
}

void diagnostic(struct desk *d, const char *level, const char *text)
{
    g_autofree char *clean = g_utf8_make_valid(text, -1);
    g_strchomp(clean);
    g_strdelimit(clean, "\t\r\n", ' ');
    g_autoptr(GDateTime) now = g_date_time_new_now_local();
    g_autofree char *time = g_date_time_format(now, "%F %T%z");
    g_autofree char *line = g_strdup_printf("%s\t%s\t%s\n", time, level, clean);
    g_string_prepend(d->log, line);
    if (d->log->len > history_size) {
        char *end = strchr(d->log->str + history_size, '\n');
        if (end)
            g_string_truncate(d->log, end + 1 - d->log->str);
    }
#ifdef G_OS_UNIX
    if (d->log_path && !d->log_failed) {
        int fd = open_log(d->log_path, TRUE);
        size_t length = strlen(line);
        if (fd < 0 || write(fd, line, length) != (ssize_t)length)
            d->log_failed = TRUE;
        if (fd >= 0 && close(fd))
            d->log_failed = TRUE;
    }
#endif
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *w = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(w), "page");
            if (p && p->type == jobs)
                display_log(p);
        }
    }
    gtk_label_set_text(GTK_LABEL(d->status), clean);
    gtk_widget_set_tooltip_text(d->status, clean);
}

void message(struct desk *d, const char *text)
{
    diagnostic(d, "INFO", text);
}

/* A custom theme may change just one chart series without changing
 * the CSS background or font of the drawing area. Invalidate those
 * cached render nodes as well as GTK's standard styled widgets. */
static void redraw_charts(GtkWidget *widget)
{
    if (GTK_IS_DRAWING_AREA(widget)) {
        gtk_widget_queue_draw(widget);
        return;
    }
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child))
        redraw_charts(child);
}

/* Style the immediate scrollbar only. File choosers and lists nested
 * inside a settings pane must keep their own track and thumb width. */
static void scrollbar_css(GString *css, const char *role, guint width)
{
    for (guint axis = 0; axis < 2; ++axis) {
        const char *orientation = axis ? "horizontal" : "vertical";
        const char *size = axis ? "height" : "width";
        const char *nodes[] = {"", " range", " trough", " slider"};
        for (guint i = 0; i < G_N_ELEMENTS(nodes); ++i) {
            g_string_append_printf(css, "scrolledwindow.%s > scrollbar.%s%s {"
                                   "min-%s:%upx;margin:0;padding:0;border:0;}", role,
                                   orientation, nodes[i], size, width);
        }
    }
}

void theme(struct desk *d)
{
    /* Keep panel separators quiet. Interactive borders use a separate
     * color with at least 3:1 contrast even on selected and hovered rows. */
    const char *style =
        "window.cc, .cc notebook, .cc stack {background:@bg;color:@fg;font:14px Sans;}"
        ".cc * {border-radius:0;box-shadow:none;text-shadow:none;}"
        ".cc button, .cc entry {border:1px solid transparent;padding:4px 8px;"
        "min-height:19px;background:transparent;color:@fg;}"
        ".cc entry text, .cc spinbutton text {color:@fg;caret-color:@fg;}"
        ".cc entry placeholder {color:@sub;opacity:1;}"
        ".cc entry selection,.cc label selection {background:@blue;color:@tab;}"
        ".cc button:hover, .cc .selected {background:@hover;}"
        ".cc .drop-left {border-left:4px solid @blue;}"
        ".cc .drop-right {border-right:4px solid @blue;}"
        ".cc .drop-above {border-top:4px solid @blue;}"
        ".cc .drop-below {border-bottom:4px solid @blue;}"
        ".cc button:focus-visible, .cc entry:focus-within, .cc spinbutton:focus-within,"
        ".cc checkbutton:focus-visible, .cc dropdown:focus-within, .cc scale:focus-visible,"
        ".cc notebook tab:focus-visible, .cc expander:focus-visible"
        "{outline:2px solid @blue;outline-offset:-2px;}"
        ".cc .navigate {color:@blue;font-weight:600;}"
        ".cc .section-title {font-size:21px;font-weight:bold;}"
        ".cc .brand {font-size:48px;font-weight:bold;}"
        ".cc .lead {font-size:20px; color:@sub;}"
        ".cc .strong, .cc button.strong {font-size:16px;font-weight:bold;}"
        ".cc .sub {color:@sub;} .cc .small {color:@sub;font: bold 12px monospace;}"
        ".cc .mono {font:13px monospace;}"
        ".cc .mint {color:@mint;} .cc .gold, .cc button.gold {color:@gold;}"
        ".cc .accent {color:@rose;} .cc .pad {padding:14px;}"
        ".cc .card {background:@surf;border:1px solid @frame;padding:16px;}"
        ".cc .cc-toolbar {background:@tab;padding:5px 8px;border-bottom:1px solid @frame;}"
        ".cc .side {background:@panel;padding:10px;border-right:1px solid @frame;}"
        ".cc .band {background:@surf;padding:6px 10px;border-bottom:1px solid @frame;}"
        ".cc spinbutton, .cc entry, .cc button.border, .cc dropdown > button,"
        ".cc checkbutton check, .cc checkbutton radio"
        "{background:@tab;color:@fg;border:1px solid @edge;}"
        ".cc checkbutton check:checked, .cc checkbutton radio:checked"
        "{background:@blue;color:@tab;border-color:@blue;}"
        ".cc button.border:checked {background:@hover;border-color:@blue;}"
        ".cc scale trough, .cc progressbar trough {background:@tab;border:1px solid @edge;}"
        ".cc scale slider, .cc scale highlight {background:@blue;}"
        ".cc button.primary,.cc .brandbar {background:#ae2145;color:white;font-weight:bold;}"
        ".cc button.primary {padding:8px 16px;border-color:@rose;}"
        ".cc button.primary:hover {background:#c82b52;}"
        ".cc button.primary:focus-visible {outline:2px solid white;outline-offset:-4px;}"
        ".cc button:disabled, .cc button.primary:disabled"
        "{background:@tab;color:@sub;opacity:1;font-weight:normal;border-style:dashed;}"
        ".cc .brandbar {padding:7px 22px;}"
        ".cc .status {background:@panel;border-top:1px solid @frame;}"
        /* GTK paints these nodes on smooth input even with kinetic gestures
         * off. Also cover native scroll frames inside composite controls. */
        /* .top is also a GTK edge class. Never style it as a toolbar. */
        "scrolledwindow > overshoot,scrolledwindow > undershoot,"
        "window.cc scrolledwindow > overshoot.top,window.cc scrolledwindow > undershoot.top {"
        "background:none;box-shadow:none;border:0;outline:none;padding:0;}"
        ".cc scrollbar,.cc scrollbar trough {background:@tab;border:0;}"
        ".cc scrollbar slider {background:@sub;border:0;border-radius:0;}"
        ".cc scrollbar slider:hover,.cc scrollbar slider:active {background:@blue;}"
        ".cc popover>contents {background:@surf;color:@fg;border:1px solid @line;}"
        ".cc popover>arrow {background:@surf;border-color:@line;}"
        ".cc notebook {border:0;} .cc notebook header {background:@tab;border-bottom:1px solid @frame;}"
        ".cc notebook tab {margin:0;padding:1px 5px 1px 10px;min-height:31px;color:@sub;"
        "border-right:1px solid @line;border-top:3px solid transparent;}"
        ".cc notebook tab:checked {background:@bg;color:@fg;font-weight:bold;"
        "border-top-color:@rose;}"
        ".cc separator {background:@line;min-width:1px; min-height:1px;}"
        ".cc progressbar progress {background:@mint;}"
        ".cc expander title {padding:6px 2px;} .cc .welcome {padding:55px;}"
        ".cc .branch button, .cc button.branch,.cc expander.branch title {padding:2px 4px;}"
        ".cc .welcome button {font-size:16px;padding:8px 12px;}";
    const char *settings =
        "window.cc.solid-csd {border:1px solid @frame;box-shadow:none;}"
        "window.cc .work-header {padding:0;background:@tab;border-bottom:1px solid @frame;}"
        "window.cc .work-header .cc-toolbar {border-bottom:0;}"
        "window.cc .work-header .window-name {font-size:13px;font-weight:600;"
        "color:@sub;padding:4px 10px;}"
        "window.cc .work-header .window-name:hover {color:@fg;}"
        "window.cc .work-header windowcontrols button {padding:2px 6px;min-width:22px;}"
        "window.cc .work-header windowcontrols button.close:hover {background:#ae2145;color:white;}"
        ".cc .more-tools button {padding:5px 8px;}"
        ".cc .preferences {background:@surf;border:1px solid @frame;}"
        ".cc .preferences > header {background:@panel;}"
        ".cc .preferences tab {padding:4px 12px;border-top-width:2px;}"
        ".cc .preferences tab:checked {background:@surf;}"
        ".cc .preferences > stack {background:@surf;padding:12px;}"
        ".cc .tool-row {padding:2px 6px;border-bottom:1px solid @line;}"
        ".cc .tool-row:hover {background:@hover;}"
        ".cc button.tool-edit {padding:2px 5px;color:@blue;}"
        ".cc button.tool-edit:hover {border-color:@edge;background:@panel;}";
    const char *chrome =
        "window.cc headerbar, window.cc .titlebar {background:@tab;color:@fg;"
        "min-height:28px;padding:1px 6px;border-bottom:1px solid @line;}"
        "window.cc headerbar .title, window.cc .titlebar .title {font-size:13px;font-weight:600;}"
        "window.cc windowcontrols button {padding:2px 5px;min-width:20px;min-height:20px;}"
        ".cc .cc-toolbar button {padding:4px 7px;}"
        ".cc .cc-toolbar .app-name {font-weight:bold;color:@fg;}"
        ".cc .app-name .action-icon {color:@rose;}"
        ".cc .action-icon,.cc .command-icon {color:@blue;}"
        ".cc button:disabled .action-icon,.cc button:disabled .command-icon {color:@sub;}"
        ".cc button.primary .action-icon {color:white;}"
        ".cc .cc-toolbar separator {margin:4px 5px;background:@frame;}"
        ".cc .side separator {margin:6px 0;background:@frame;}"
        ".cc .side button {padding:4px 6px;}"
        ".cc .rail {background:@tab;padding:7px 4px;}"
        ".cc .rail button {padding:7px;min-width:20px;min-height:20px;color:@sub;}"
        ".cc .rail button.selected {color:@fg;box-shadow:inset 3px 0 @rose;}"
        ".cc button.navigate,.cc .band button:not(.primary),.cc .welcome button.navigate "
        "{background:@panel;border:1px solid @frame;color:@fg;}"
        ".cc .band button:not(.primary):disabled {color:@sub;background:@tab;}"
        ".cc button.navigate:hover,.cc .cc-toolbar button:hover,.cc .band button:not(.primary):not(:disabled):hover,"
        ".cc .rail button:hover,.cc .side button:hover,.cc button.border:hover "
        "{background:@hover;color:@fg;border-color:@blue;}"
        ".cc notebook tab:checked {background:@surf;}"
        ".cc notebook tab:hover {background:@hover;}"
        ".cc notebook tab button.tab-action {padding:2px;min-width:18px;min-height:18px;"
        "color:@sub;border:1px solid transparent;}"
        ".cc notebook tab button.tab-action:hover {background:@panel;color:@fg;border-color:@edge;}"
        ".cc notebook tab button.tab-action:disabled {color:@sub;opacity:0.65;}"
        ".cc .shortcut {background:@tab;color:@sub;border:1px solid @frame;padding:2px 6px;}"
        ".cc .column-strip {background:@panel;border-bottom:1px solid @frame;} "
        ".cc separator.column-grip {background:linear-gradient(to right,transparent 35%,"
        "@edge 35%,@edge 65%,transparent 65%);}"
        ".cc separator.column-grip:hover,.cc separator.column-grip:active {background:@blue;}"
        ".cc .file-rows > box.selected {background:@hover;box-shadow:inset 3px 0 @blue;}"
        ".cc .file-rows > box:hover:not(.selected) {background:mix(@bg,@hover,0.5);}"
        ".cc .welcome button.navigate {background:@surf;}"
        ".cc .welcome button.navigate:hover {background:@hover;border-color:@blue;}"
        ".cc paned > separator {background-color:@tab;background-repeat:no-repeat;"
        "background-position:center;border:0;min-height:0;min-width:0;}"
        ".cc paned.horizontal > separator {box-shadow:inset 1px 0 @frame,inset -1px 0 @frame;"
        "background-image:linear-gradient(to right,@edge 0%,@edge 32%,transparent 32%,"
        "transparent 68%,@edge 68%);background-size:6px 46px;}"
        ".cc paned.vertical > separator {box-shadow:inset 0 1px @frame,inset 0 -1px @frame;"
        "background-image:linear-gradient(to bottom,@edge 0%,@edge 32%,transparent 32%,"
        "transparent 68%,@edge 68%);background-size:46px 6px;}"
        ".cc paned > separator:hover,.cc paned > separator:active "
        "{background-color:@blue;background-image:linear-gradient(@tab,@tab);}";

    const char *lists =
        ".cc .command-list,.cc .path-list {background:@bg;color:@fg;}"
        ".cc .command-list > row,.cc .path-list > row {background:@bg;color:@fg;}"
        ".cc .path-list > row {padding:4px 8px;}"
        ".cc .path-list > row:hover,.cc .command-list > row:hover .band "
        "{background:mix(@bg,@hover,0.5);}"
        ".cc .command-list > row:selected,.cc .command-list > row:selected .band,"
        ".cc .path-list > row:selected {background:@hover;color:@fg;box-shadow:inset 4px 0 @rose;}"
        ".cc .command-list > row:focus-visible,.cc .path-list > row:focus-visible "
        "{outline:2px solid @blue;outline-offset:-2px;}";
    const char *charts =
        ".cc .graph-canvas {min-width:30.72em;min-height:24.29em;}"
        ".cc .graph-canvas.large-graph {min-width:60em;min-height:50em;}"
        ".cc .ring-canvas {min-width:16.08em;min-height:16.08em;}"
        ".cc .ring-canvas.usage-buckets {min-width:20.36em;min-height:20.36em;}"
        ".cc .usage-canvas {min-width:12.5em;min-height:20em;}"
        ".cc .usage-key {min-width:.75em;min-height:.85em;}"
        ".cc button.metric-link {min-height:0;padding:0;border:0;color:@blue;}"
        ".cc button.metric-link:hover {background:@hover;}";
    g_autofree char *palette = cc_palette_css(d);
    g_autofree char *overrides = appearance_css(d);
    g_autofree char *dividers = g_strdup_printf(
        "@define-color frame %s;"
        ".cc paned.horizontal > separator {min-width:%upx;}"
        ".cc paned.vertical > separator {min-height:%upx;}",
        d->high_edges ? "@edge" : "mix(@line,@edge,0.33)", d->grip, d->grip);
    const char *stripes = d->stripes ?
        ".cc .file-rows > box:nth-child(even):not(.selected):not(:hover) {background:@surf;}" : "";
    g_autoptr(GString) tracks = g_string_new(NULL);
    scrollbar_css(tracks, "cc-scroll", cc_scroll_width(d->ui_scroll_width, CC_UI_SCROLL_WIDTH));
    scrollbar_css(tracks, "file-scroll", cc_scroll_width(d->file_scroll_width, CC_FILE_SCROLL_WIDTH));
    scrollbar_preferences(d);
    g_autofree char *type = cc_typography_css(d);
    g_autofree char *css = g_strconcat(palette, dividers, style, chrome, settings, stripes,
                                      overrides, type, lists, charts, tracks->str, NULL);
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(d->style, css);
#else
    gtk_css_provider_load_from_data(d->style, css, -1);
#endif
    if (d->rescale) {
        d->rescale(d);
        for (int i = 0; i < d->n_groups; ++i) {
            GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
            for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
                GtkWidget *w = gtk_notebook_get_nth_page(book, j);
                struct page *p = g_object_get_data(G_OBJECT(w), "page");
                if (p && (p->type == compare || p->type == usage || p->type == overview))
                    redraw_charts(w);
            }
        }
    }
}

/* Keep original path bytes for all engine calls, including names with controls. */
char *cc_display_path(const char *path)
{
    GString *text = g_string_new(NULL);
    for (const char *cursor = path; *cursor;) {
        gunichar c = g_utf8_get_char_validated(cursor, -1);
        if (c == (gunichar)-1 || c == (gunichar)-2 || c < 32 || c == 127) {
            g_string_append_printf(text, "\\x%02X", (unsigned char)*cursor++);
        } else {
            if (c == '\\')
                g_string_append_c(text, '\\');
            g_string_append_unichar(text, c);
            cursor = g_utf8_next_char(cursor);
        }
    }
    return g_string_free(text, FALSE);
}
