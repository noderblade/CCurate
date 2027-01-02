#ifndef CCURATE_UI_H
#define CCURATE_UI_H

#include <gtk/gtk.h>
#include "shortcuts.h"
#include "palette.h"
#include "toolbar.h"

#define CC_VISIBLE_ROWS 100
#define CC_FILE_BATCH 50

enum pane { main_group, side_group, lower_group, base_groups, max_groups = 64 };
enum split_edge { split_left, split_right, split_above, split_below };

struct split_step {
    int anchor;
    enum split_edge edge;
};
enum view {
    overview,
    files,
    usage,
    scan,
    output,
    compare,
    preview,
    jobs,
    add_source,
    search,
    capacity,
    analysis,
    commands,
    archive,
    curation,
    integrity,
    folder_compare,
    originals,
    file_details,
    source_details,
    statistics,
    file_menu_view,
    appearance_view,
    view_count
};
enum field {
    kind,
    uuid,
    label,
    root,
    catalog,
    n_files,
    groups,
    logical,
    distinct,
    pending,
    catalog_size,
    note,
    n_dirs,
    field_count,
    scan_timestamp,
    empty_files,
    binding_state,
    expected_volume,
    observed_volume,
    bound_path,
    publication_token,
    original_root,
    partial_metadata,
    saved_birth,
    observed_birth,
    overlapping_root
};

static inline gboolean binding_conflict(char **source)
{
    return source && g_strv_length(source) > bound_path &&
           !strcmp(source[binding_state], "conflict");
}

static inline const char *connection_label(char **s)
{
    if (!s || g_strv_length(s) <= binding_state)
        return s && *s[root] ? "Online" : "Offline";
    const char *state = s[binding_state];
    if (!strcmp(state, "conflict"))
        return "Check mount";
    if (!strcmp(state, "ambiguous"))
        return "Ambiguous";
    if (!strcmp(state, "uncertain"))
        return "Uncertain";
    if (!strcmp(state, "missing"))
        return "Root missing";
    if (!strcmp(state, "inaccessible"))
        return "Inaccessible";
    if (!strcmp(state, "disconnected"))
        return "Disconnected";
    if (!strcmp(state, "reconnected"))
        return "Reconnected";
    return *s[root] ? "Online" : "Offline";
}

static inline const char *review_root(char **source)
{
    return binding_conflict(source) ? source[bound_path] : source[root];
}

struct desk {
    GtkWidget *window, *body, *status, *project_title, *activity, *tree;
    int n_groups, maximized;
    struct split_step branches[max_groups];
    gulong switch_handler[max_groups];
    GtkWidget *books[max_groups], *panes[max_groups], *workspace, *home;
    GtkWidget *docks[max_groups], *floating[max_groups];
    guint monitor_restore[max_groups];
    gboolean locked[max_groups];
    struct layout_change *layout_undo, *layout_probe;
    guint64 layout_serial;
    int float_width[max_groups], float_height[max_groups];
    GtkCssProvider *style;
    char *cli, *project, *name, *dest, *selected, *selected_id, *recent, *target;
    GPtrArray *sources;
    char source_revision[37];
    const char *verified_revision;
    const struct cc_inspection *inspection_reply;
    const struct cc_status *status_reply;
    const struct cc_overview *overview_reply;
    const struct cc_binding_report *binding_reply;
    guint mount_timer;
    GHashTable *stats, *expanded, *layouts, *searches;
    char *pending_name, *pending_layout;
    struct operation *writer;
    GSList *operations;
    gboolean stopped;
    char *new_id, *log_path;
    guint job_token;
    gboolean log_failed;
    char snapshot[65];
    GString *log;
    guint64 planned, placements, project_bytes;
    unsigned generation, revision, busy, loading, path_checks;
    int active;
    struct cc_binding shortcuts[CC_BINDING_LIMIT];
    guint palette, family, font_weight, grip, accent, scan_progress_ms;
    gboolean high_edges, stripes;
    PangoStyle font_style;
    double scale;
    guint ui_size, tree_size, file_size, icon_scale;
    guint file_scroll_width, ui_scroll_width;
    gboolean file_scroll_always, ui_scroll_always;
    gboolean hide_file_icons;
    void (*rescale)(struct desk *d);
    char *custom_font;
    struct cc_custom_palette custom_palette;
    struct cc_toolbar_config toolbar;
    GtkWidget *project_menu;
    char *next_project;
    GtkWidget *destination_hint, *help_button, *tree_scroll;
    guint64 last_visit;
    gboolean explorer_right;
    gboolean approved, closing, compact, restoring, reversed, unavailable;
};

static inline void cc_update_destination(struct desk *d)
{
    if (!d->destination_hint) {
        return;
    }
    g_autofree char *path = g_utf8_make_valid(d->dest && *d->dest ? d->dest : "/", -1);
    const char *shortcut = cc_shortcut_label(d, "F5");
    g_autofree char *title = g_strdup_printf("%s   →   %s", *shortcut ? shortcut : "Plan", path);
    gtk_label_set_text(GTK_LABEL(d->destination_hint), title);
    gtk_widget_set_tooltip_text(d->destination_hint, title);
}

enum { file_column_count = 8 };

/* The graph and matrix are recreated when the comparison is refreshed.
 * Only source UUIDs and the threshold persist. Recompute the numeric
 * block starts in the current selection order. */
struct cc_compare_view {
    char pair[74], focus[37], anchor[2][37];
    guint minimum, start[2];
};

struct page {
    struct cc_compare_view comparison;
    struct desk *desk;
    enum view type;
    GtkWidget *box, *content, *header, *entry, *actions;
    char *id, *path, *selection, *selection_id;
    guint64 offset;
    guint64 layout_serial, action_owner;
    unsigned serial;
    gboolean pinned, hex_view;
    guint64 byte_offset;
    guint media_position;
    guint64 visit_order;
    gboolean tab_pinned;
    gboolean portable_names;
    GtkWidget *scroller;
    double scroll_x, scroll_y;
    guint scroll_tries;
    GHashTable *omit;
    GPtrArray *back, *forward;
    GHashTable *marks;
    guint hidden_excluded;
    GtkWidget *review, *summary, *apply, *table, *headings;
    gboolean impact_pending, impact_valid;
    int widths[file_column_count], sort_key;
    char *batch_dest, *folder_filter, *publication;
    struct operation *directory_request;
    GtkWidget *stop, *job_label, *activity_text, *log_filter;
    guint stop_token, activity_level;
    gboolean activity_paused;
    gboolean show_created, output_details, advance, reordering;
    guint usage_mode, usage_measure;
    guint usage_depth, usage_scope;
    gboolean usage_treemap;
    guint usage_columns, usage_layout;
    char *usage_query;
};

void cc_job_attention(struct page *p);
void cc_statistics_page(struct page *p);
void cc_statistics_follow(struct page *p);
void cc_statistics_open(struct page *p);
void cc_statistics_source(GtkWidget *parent, struct desk *d, char **source);
struct page *cc_new_tab(struct desk *d, enum view type, const char *id, int pane);
void cc_review_edit(struct desk *d, struct page *p, char **args, double scroll_y);
void cc_review_synced(struct desk *d);
gboolean browser_key(struct page *p, guint key, GdkModifierType state);
char *search_publication(struct desk *d);
struct page *show_details(struct desk *d, gboolean explicit_focus);
gboolean output_edit_key(struct desk *d, guint key);
void cc_manual_busy(struct page *p, gboolean busy);
void cc_manual_review(struct page *p, GtkWidget *box);
void cc_inspect_usage(struct page *p);
void cc_usage_follow(struct page *p);
gboolean cc_usage_key(struct page *p, guint key, GdkModifierType state);
void cc_usage_button(GtkWidget *box, struct page *p);
void stop_directory(struct page *p);
void cc_reorder_page(struct page *p);
void cc_reverse_sort(struct page *p);
void toggle_file_date(struct page *p);
void focus_folder_filter(struct page *p);
void open_selected(struct page *p);
struct page *show_preview(struct desk *d, gboolean explicit_focus);
void preview_selected(struct page *p);
void cc_hex_selected(struct page *p);
void request_locations_hint(struct desk *d, GtkWidget *button);
void show_locations_hint(struct desk *d, GtkWidget *button, const struct cc_inspection *info);

typedef void (*response_fn)(struct desk *, struct page *, char **, const char *);
GtkWidget *row(GtkWidget *parent, int spacing);
GtkWidget *column(GtkWidget *parent, int spacing);
GtkWidget *put(GtkWidget *parent, GtkWidget *widget, const char *style);
GtkWidget *caption(GtkWidget *parent, const char *style, const char *fmt, ...) G_GNUC_PRINTF(3, 4);
typedef void (*cc_tail_action)(GtkWidget *row, gpointer data);
void cc_watch_tail(GtkWidget *row, cc_tail_action next, gpointer data);
GtkWidget *action(GtkWidget *parent, const char *title, const char *style, GCallback fn,
                  gpointer context);
void cc_initial_tooltip(GtkWidget *widget, const char *text);
void cc_control_name(GtkWidget *control, const char *name);
GtkWidget *input(GtkWidget *parent, const char *placeholder, const char *value);
void cc_field_hint(GtkWidget *box, GtkWidget *entry);
void cc_field_problem(GtkWidget *entry, const char *hint);
GtkWidget *stretch(GtkWidget *widget);
GtkWidget *cc_scrolled_window_new(void);
GtkWidget *cc_file_scroll(GtkWidget *frame);
GtkWidget *cc_panel_scroll(GtkWidget *frame);
void cc_grid_strip(GtkWidget *frame, GtkWidget *grid, guint columns);
void cc_column_strip(GtkWidget *frame, GtkWidget *heading, int inset);
GtkWidget *scroll(GtkWidget *parent, GtkWidget *content);
void cc_menu_content(GtkWidget *popover, GtkWidget *content);
GtkWidget *cc_menu_get_content(GtkWidget *popover);
void clear_box(GtkWidget *box);
void replace(char **dest, const char *value);
char **fields(const char *line, size_t count);
char *size_text(const char *value);
char **lookup(struct desk *desk, const char *id);
void message(struct desk *desk, const char *text);
void diagnostic(struct desk *desk, const char *level, const char *text);
void load_diagnostics(struct desk *desk);
void display_log(struct page *p);
void cc_activity_controls(struct page *p, GtkWidget *box);
void cc_activity_focus(struct page *p, guint key);
void cc_review_selection(struct page *p, gboolean on);
void cc_columns(struct page *p, gboolean fit);
void cc_toggle_explorer(struct desk *d);
void cc_button_icon(GtkWidget *button, const char *name);
struct page *cc_file_tab(struct desk *d);
void cc_file_page(struct page *p);
void cc_switch_project(struct desk *d, const char *path, const char *name, GtkWidget *warning);
struct page *cc_settings_tab(struct desk *d);
void cc_close_settings(struct page *p);
void cc_appearance_closed(struct page *p);
gboolean cc_appearance_escape(struct desk *d);
void cc_load_default_appearance(struct desk *d);
void cc_open_appearance(struct desk *d, const char *control);
void theme(struct desk *desk);
void saved_searches(struct page *p, GtkWidget *parent, GtkWidget *entry);
GString *search_expression(const char *query);
void store_searches(struct desk *d, GKeyFile *key);
void restore_searches(struct desk *d, GKeyFile *key);
void cc_open_beside(struct desk *d, enum view type, const char *id);
void cc_source_row(struct desk *d, char **source, guint index);
void cc_open_source_root(struct desk *d, const char *id);
void cc_project_menu(GtkWidget *parent, struct desk *d);
gboolean cc_notes_pending(struct desk *d);
void appearance_button(GtkWidget *parent, struct desk *d);
char *appearance_css(struct desk *d);
void restore_appearance(struct desk *d, GKeyFile *key);
void save_appearance(const struct desk *d, GKeyFile *key);
void zoom(struct desk *d, double amount);
void cc_scale_columns(struct desk *d);
void request(struct desk *desk, struct page *page, response_fn done, const char *verb,
             const char *file, ...) G_GNUC_NULL_TERMINATED;
void submit(struct desk *desk, struct page *page, response_fn done, const char **argv);
void job_controls(struct page *p);
void sync_job(struct page *p);
gboolean cc_catalog_read_blocked(const struct desk *d);
gboolean cc_refresh_blocked(const struct desk *d);
void cc_background(GTask *task, GTaskThreadFunc run);
void cc_window_removed(GtkApplication *app, GtkWindow *window, gpointer data);
void release_project_cache(void);
void export_report(struct desk *desk, const char *path, const char *archive_root,
                   const char *format);
void changed(struct desk *desk, struct page *page, char **lines, const char *error);
void load_project(struct desk *desk, const char *path);
void update_project(struct desk *desk);
void render(struct page *page);
void filter_matches(struct desk *desk, const char *a, const char *b);
void reset_tabs(struct desk *desk);
struct page *show(struct desk *desk, enum view type, const char *id, int pane);
void go(GtkWidget *button, gpointer context);
GtkWidget *link_view(GtkWidget *parent, struct desk *desk, enum view type, const char *id,
                     const char *title, const char *style);
void add_selected(struct page *page);
void browse(struct page *page);
void history(struct page *page, gboolean forward);
void dashboard(struct page *page);
void cc_source_mount_changed(struct page *p);
void edit_source(struct page *page);
void refresh_folder_controls(struct page *p, GtkWidget *parent);
void transfer(struct page *page);
void cc_loss_groups(struct page *p, GtkWidget *box, char **lines);
void source_order_controls(struct page *p, GtkWidget *box);
void originals_page(struct page *p);
void inspect_originals(GtkWidget *button, gpointer data);
void cc_preview_original(GtkWidget *button, gpointer data);
void cc_show_placement(GtkWidget *button, gpointer data);
void integrity_page(struct page *p);
void open_schedule(GtkWidget *button, gpointer data);
void folder_comparison(struct page *p);
void rank_folder(GtkWidget *button, gpointer data);
void decisions_page(struct page *p);
void inspect_decisions(GtkWidget *button, gpointer data);
void review_action(struct page *p, const char *verb, const char *state);
void win_catalog_home(struct desk *d);
void report_menu(struct page *p, GtkWidget *parent);
void project_report(struct desk *d, const char *path, const char **argv);
char *cc_display_path(const char *path);
void cc_preview_archive(struct page *p, gboolean open_external);
void cc_archive_history(struct page *p);
void cc_decode_file(struct desk *d, struct page *p, gboolean open_external);
void cc_index_controls(GtkWidget *parent, struct page *p);
void cc_archive_management(GtkWidget *parent, struct page *p);
gboolean cc_archive_key(struct page *p, guint key, GdkModifierType state);
void inventory_button(GtkWidget *box, struct page *p);
void archive_comparison(GtkWidget *parent, struct page *p);
void cc_plan_capture(struct page *p, const char **argv);
void cc_plan_single(struct page *p, const char *id, const char *path, const char *dest);
void cc_plan_notices(GtkWidget *parent, struct page *p);
gboolean cc_plan_choices(struct page *p, char **lines, const char *error);
void output_folder_menu(GtkWidget *parent, struct page *p);
void output_tree(struct page *p);
void output_actions(GtkWidget *parent, struct page *p, const char *path, const char *count);
void choose(GtkWidget *parent, GtkWidget *entry, GtkFileChooserAction mode);
void hotkeys(struct page *page);
void cc_palette(struct desk *d, gboolean typed);
struct page *cc_subject(struct page *owner, gboolean focus);
const char *cc_view_name(enum view type);
void home_screen(struct desk *desk);
void save_layout(struct desk *desk);
void reload_layout(struct desk *desk);
#endif
