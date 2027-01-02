#include "ui.h"
#include "row_window.h"
#include "ccurate/status.h"
#include "ccurate/pending.h"
#include "folder_picker.h"
#include "attempts.h"
#include "links.h"
#include "confirmation.h"
#include "path_check.h"

/* A dialog keeps its entry alive, but the form and its signal handlers'
 * page may have been replaced while the user was choosing a path. */
static void apply_chosen_path(GtkWidget *entry, GFile *file)
{
    if (!file || !gtk_widget_get_root(entry))
        return;
    g_autofree char *path = g_file_get_path(file);
    if (path && g_object_get_data(G_OBJECT(entry), "exclusion-picker"))
        cc_set_picked_path(entry, path);
    else if (path && g_utf8_validate(path, -1, NULL))
        gtk_editable_set_text(GTK_EDITABLE(entry), path);
}

#if GTK_CHECK_VERSION(4, 10, 0)
static void picked_path(GObject *source, GAsyncResult *result, gpointer data)
{
    GtkFileDialog *dialog = GTK_FILE_DIALOG(source);
    GtkFileChooserAction mode = GPOINTER_TO_INT(g_object_get_data(source, "mode"));
    g_autoptr(GFile) file = mode == GTK_FILE_CHOOSER_ACTION_SAVE
                                ? gtk_file_dialog_save_finish(dialog, result, NULL)
                            : mode == GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER
                                ? gtk_file_dialog_select_folder_finish(dialog, result, NULL)
                                : gtk_file_dialog_open_finish(dialog, result, NULL);
    apply_chosen_path(data, file);
    g_object_unref(data);
}

static void pick(GtkWidget *button, gpointer data)
{
    GtkWindow *window = GTK_WINDOW(gtk_widget_get_root(button));
    gpointer mode = g_object_get_data(G_OBJECT(button), "mode");
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    g_object_set_data(G_OBJECT(dialog), "mode", mode);
    if (GPOINTER_TO_INT(mode) == GTK_FILE_CHOOSER_ACTION_SAVE)
        gtk_file_dialog_save(dialog, window, NULL, picked_path, g_object_ref(data));
    else if (GPOINTER_TO_INT(mode) == GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER)
        gtk_file_dialog_select_folder(dialog, window, NULL, picked_path, g_object_ref(data));
    else
        gtk_file_dialog_open(dialog, window, NULL, picked_path, g_object_ref(data));
}
#else
static void chosen(GtkNativeDialog *dialog, gint result, gpointer data)
{
    if (result == GTK_RESPONSE_ACCEPT) {
        g_autoptr(GFile) file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        apply_chosen_path(data, file);
    }
    g_object_unref(data);
    g_object_unref(dialog);
}

static void pick(GtkWidget *button, gpointer data)
{
    GtkWindow *window = GTK_WINDOW(gtk_widget_get_root(button));
    GtkFileChooserAction mode = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "mode"));
    GtkFileChooserNative *chooser = gtk_file_chooser_native_new(
        mode == GTK_FILE_CHOOSER_ACTION_SAVE ? "Save as" : "Choose location", window, mode, NULL,
        NULL);
    g_signal_connect(chooser, "response", G_CALLBACK(chosen), g_object_ref(data));
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(chooser));
}

#endif

void cc_browse_folder(GtkWidget *entry)
{
    cc_show_picker(entry, G_CALLBACK(pick));
}

static void browse_clicked(GtkWidget *button, gpointer data)
{
    (void)button;
    cc_browse_folder(data);
}

void choose(GtkWidget *parent, GtkWidget *entry, GtkFileChooserAction mode)
{
    if (mode == GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER) {
        action(parent, "Browse…", "border", G_CALLBACK(browse_clicked), entry);
        return;
    }
    GtkWidget *button = action(parent, "Browse…", "border", G_CALLBACK(pick), entry);
    g_object_set_data(G_OBJECT(button), "mode", GINT_TO_POINTER(mode));
}

static GtkWidget *location(GtkWidget *box, const char *title, const char *initial,
                           GtkFileChooserAction mode)
{
    caption(box, "small", "%s", title);
    GtkWidget *line = row(box, 6);
    GtkWidget *entry = input(line, "Absolute path", initial);
    choose(line, entry, mode);
    return entry;
}

static const char *value(GtkWidget *widget, const char *name)
{
    return gtk_editable_get_text(g_object_get_data(G_OBJECT(widget), name));
}

static void form_error(GtkWidget *button, GtkWidget *field, const char *text)
{
    GtkWidget *status = g_object_get_data(G_OBJECT(button), "status");
    gtk_label_set_text(GTK_LABEL(status), text);
    gtk_widget_grab_focus(field);
}

static void project_checked(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    const char *mode = g_object_get_data(G_OBJECT(button), "mode");
    const char *path = mode ? value(button, "subject") : NULL;
    if (mode && !strcmp(mode, "--archive")) {
        reset_tabs(d);
        g_ptr_array_set_size(d->sources, 0);
        g_hash_table_remove_all(d->stats);
        clear_box(d->tree);
        d->approved = d->unavailable = d->restoring = FALSE;
        d->placements = d->planned = 0;
        replace(&d->project, "");
        replace(&d->name, "Archive");
        replace(&d->target, path);
        gtk_label_set_text(GTK_LABEL(d->project_title), "Archive");
        gtk_widget_set_tooltip_text(d->project_title, path);
        gtk_widget_set_visible(d->home, FALSE);
        gtk_widget_set_visible(d->tree_scroll, FALSE);
        gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "rail"), FALSE);
        gtk_widget_set_visible(d->destination_hint, FALSE);
        show(d, archive, NULL, main_group);
        gtk_widget_set_visible(d->workspace, TRUE);
        message(d, "Standalone archive    /    Close the tab to return Home");
        return;
    }
    const char *file = value(button, "file");
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "name");
    if (g_object_get_data(G_OBJECT(button), "file-tab")) {
        cc_switch_project(d, file, entry ? gtk_editable_get_text(entry) : NULL,
                          g_object_get_data(G_OBJECT(button), "status"));
        return;
    }
    gtk_window_set_focus(GTK_WINDOW(d->window), NULL);
    gtk_widget_set_sensitive(d->home, FALSE);
    if (entry) {
        reset_tabs(d);
        replace(&d->project, file);
        if (mode) {
            g_object_set_data_full(G_OBJECT(d->home), mode, g_strdup(path), g_free);
        }
        request(d, NULL, changed, "init", file, gtk_editable_get_text(entry), mode, path, NULL);
    } else {
        load_project(d, file);
    }
}

static void open_project(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    if (d->busy || d->loading || d->restoring) {
        message(d, "Wait for the current operation to finish.");
        return;
    }
    GObject *obj = G_OBJECT(button);
    const char *mode = g_object_get_data(obj, "mode");
    GtkWidget *subject = g_object_get_data(obj, "subject");
    GtkWidget *file = g_object_get_data(obj, "file");
    GtkWidget *name = g_object_get_data(obj, "name");
    gboolean is_catalog = !g_strcmp0(mode, "--catalog");
    if (subject && !g_path_is_absolute(value(button, "subject"))) {
        form_error(button, subject, is_catalog ? "Choose an absolute catalog file path."
                                               : "Choose an absolute mounted directory path.");
        return;
    }
    if (file && !g_path_is_absolute(value(button, "file"))) {
        form_error(button, file, "Choose an absolute path for the project file.");
        return;
    }
    if (name && !*value(button, "name")) {
        form_error(button, name, "Enter a project name.");
        return;
    }
    const struct cc_path_input fields[] = {
        {subject, is_catalog ? CC_EXISTING_FILE : CC_EXISTING_FOLDER,
         is_catalog ? "Choose an existing catalog file." : "Choose a mounted directory."},
        {name, CC_FORM_TEXT, "Enter a project name."},
        {file, name ? CC_NEW_FILE : CC_EXISTING_FILE,
         name ? "Choose a new file. Use Open project for an existing one."
              : "Choose an existing project file."}};
    cc_check_paths(d, button, g_object_get_data(obj, "status"), fields, G_N_ELEMENTS(fields),
                   project_checked, d);
}

static void next_field(GtkEntry *entry, gpointer data)
{
    (void)entry;
    if (GTK_IS_BUTTON(data)) {
        g_signal_emit_by_name(data, "clicked");
    } else {
        gtk_widget_grab_focus(data);
    }
}

static void cancel_file_form(GtkWidget *button, gpointer data)
{
    (void)button;
    GtkWidget *form = data;
    gtk_widget_grab_focus(g_object_get_data(G_OBJECT(form), "opener"));
    clear_box(form);
    gtk_widget_set_visible(form, FALSE);
}

static void confirm_close(GtkWidget *button, gpointer data)
{
    cc_switch_project(data, "", NULL, g_object_get_data(G_OBJECT(button), "status"));
}

static void show_form(GtkWidget *button, gpointer data)
{
    struct desk *d = data;
    const char *mode = g_object_get_data(G_OBJECT(button), "mode");
    gboolean standalone = mode && !strcmp(mode, "--archive");
    gboolean create = !standalone && (mode || g_object_get_data(G_OBJECT(button), "create"));
    GtkWidget *form = g_object_get_data(G_OBJECT(button), "file-form");
    gboolean in_project = form != NULL;
    if (!in_project)
        form = g_object_get_data(G_OBJECT(d->home), "form");
    clear_box(form);
    if (in_project) {
        g_object_set_data(G_OBJECT(form), "opener", button);
        gtk_widget_set_visible(form, TRUE);
        if (g_object_get_data(G_OBJECT(button), "close-project")) {
            caption(form, "strong", "Save this workspace and return to Home?");
            GtkWidget *controls = row(form, 6);
            GtkWidget *cancel =
                action(controls, "Cancel", "border", G_CALLBACK(cancel_file_form), form);
            GtkWidget *confirm =
                action(controls, "Save and close", "primary", G_CALLBACK(confirm_close), d);
            g_object_set_data(G_OBJECT(confirm), "status", caption(form, "gold", "%s", ""));
            gtk_widget_grab_focus(cancel);
            return;
        }
    }
    GtkWidget *name = NULL, *file = NULL, *subject = NULL;
    const char *title = create ? "New project" : "Open project";
    const char *submit_text = create ? "Create project" : "Open project";
    if (standalone) {
        title = "Open archive";
        submit_text = "Inspect archive";
    } else if (mode && !strcmp(mode, "--catalog")) {
        title = "Open catalog";
        submit_text = "Create project and open catalog";
    } else if (mode) {
        title = "Index a mounted source";
        submit_text = "Create project and review scope";
    }
    if (in_project)
        submit_text = create ? "Save and create project" : "Save and switch";
    caption(form, in_project ? "strong" : "title", "%s", title);
    if (mode) {
        gboolean is_catalog = !strcmp(mode, "--catalog");
        subject = location(form,
                           standalone   ? "ARCHIVE ROOT"
                           : is_catalog ? "CATALOG FILE"
                                        : "MOUNTED ROOT",
                           NULL,
                           is_catalog ? GTK_FILE_CHOOSER_ACTION_OPEN
                                      : GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        caption(form, "sub", "%s",
                standalone   ? "Open independently of any project."
                : is_catalog ? "Link this catalog offline in a new project."
                             : "Choose a catalog location and optionally exclude paths before scanning.");
    }
    if (create) {
        caption(form, "small", "PROJECT NAME");
        name = input(form, "Home archive", NULL);
    }
    if (!standalone) {
        file = location(form, create ? "NEW PROJECT FILE" : "PROJECT FILE", NULL,
                        create ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN);
    }
    GtkWidget *buttons = in_project ? row(form, 6) : form;
    GtkWidget *run = action(buttons, submit_text, "primary", G_CALLBACK(open_project), d);
    GtkWidget *status = caption(form, "gold", "%s", "");
    gtk_label_set_wrap(GTK_LABEL(status), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(status), 50);
    gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_NONE);
    if (in_project) {
        g_object_set_data(G_OBJECT(run), "file-tab", GINT_TO_POINTER(1));
        action(buttons, "Cancel", "border", G_CALLBACK(cancel_file_form), form);
    } else {
        g_object_set_data(G_OBJECT(d->home), "form-status", status);
        g_object_set_data(G_OBJECT(d->home), "home-location", subject);
        g_object_set_data(G_OBJECT(d->home), "home-mode", (gpointer)mode);
    }
    g_object_set_data(G_OBJECT(run), "status", status);
    g_object_set_data(G_OBJECT(run), "file", file);
    g_object_set_data(G_OBJECT(run), "name", name);
    g_object_set_data(G_OBJECT(run), "mode", (gpointer)mode);
    g_object_set_data(G_OBJECT(run), "subject", subject);
    if (subject) {
        g_signal_connect_object(subject, "activate", G_CALLBACK(next_field), name ? name : run, 0);
    }
    if (name) {
        g_signal_connect_object(name, "activate", G_CALLBACK(next_field), file, 0);
    }
    if (file) {
        g_signal_connect_object(file, "activate", G_CALLBACK(next_field), run, 0);
    }
    gtk_widget_grab_focus(subject ? subject : name ? name : file);
}

static void resume(GtkWidget *button, gpointer data)
{
    load_project(data, g_object_get_data(G_OBJECT(button), "recent"));
}

static void save_current(GtkWidget *button, gpointer data)
{
    (void)button;
    struct desk *d = data;
    if (d->busy || d->restoring || d->loading)
        message(d, "Wait for the current operation to finish.");
    else
        save_layout(d);
}

/* A File tab owns its form. Returning via the title strip preserves the
 * current fields, selection and live project, including unsaved notes. */
void cc_file_page(struct page *p)
{
    if (!p || gtk_widget_get_first_child(p->content))
        return;
    struct desk *d = p->desk;
    gtk_widget_set_visible(p->actions, FALSE);
    caption(p->header, "strong", "File");
    caption(p->header, "sub", "Current project");
    GtkWidget *project = column(p->content, 10);
    gtk_widget_add_css_class(project, "card");
    caption(project, "strong", "%s", d->name);
    GtkWidget *location_label = caption(project, "mono", "%s", d->project);
    gtk_label_set_selectable(GTK_LABEL(location_label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(location_label), 48);
    GtkWidget *tools = row(project, 8);
    gtk_box_set_homogeneous(GTK_BOX(tools), TRUE);
    GtkWidget *save = action(tools, "Save workspace", "border", G_CALLBACK(save_current), d);
    cc_button_icon(save, "document-save-symbolic");
    cc_shortcut_hint(d, save, "Save workspace", "Ctrl+Alt+S", CC_HINT_TOOLTIP);
    GtkWidget *source = link_view(tools, d, add_source, NULL, "Add source", "border");
    cc_button_icon(source, "list-add-symbolic");
    cc_control_name(source, "Index a mounted folder or attach a catalog");
    GtkWidget *browse = link_view(tools, d, archive, NULL, "Open archive", "border");
    cc_button_icon(browse, "folder-open-symbolic");
    GtkWidget *projects = column(p->content, 10);
    gtk_widget_add_css_class(projects, "card");
    caption(projects, "strong", "Projects");
    GtkWidget *line = row(projects, 8);
    gtk_box_set_homogeneous(GTK_BOX(line), TRUE);
    GtkWidget *form = column(p->content, 8);
    gtk_widget_add_css_class(form, "card");
    gtk_widget_set_visible(form, FALSE);
    g_object_set_data(G_OBJECT(p->box), "file-form", form);
    GtkWidget *create = action(line, "New project", "border", G_CALLBACK(show_form), d);
    cc_button_icon(create, "document-new-symbolic");
    cc_shortcut_hint(d, create, "New project", "Ctrl+N", CC_HINT_TOOLTIP);
    g_object_set_data(G_OBJECT(create), "create", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(p->box), "file-new", create);
    GtkWidget *open = action(line, "Open project", "border", G_CALLBACK(show_form), d);
    cc_button_icon(open, "document-open-symbolic");
    cc_shortcut_hint(d, open, "Open project", "Ctrl+O", CC_HINT_TOOLTIP);
    g_object_set_data(G_OBJECT(p->box), "file-open", open);
    GtkWidget *close = action(line, "Close project", "border", G_CALLBACK(show_form), d);
    cc_button_icon(close, "window-close-symbolic");
    g_object_set_data(G_OBJECT(close), "close-project", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(create), "file-form", form);
    g_object_set_data(G_OBJECT(open), "file-form", form);
    g_object_set_data(G_OBJECT(close), "file-form", form);
    gtk_scrollable_set_hscroll_policy(
        GTK_SCROLLABLE(gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(p->scroller))),
        GTK_SCROLL_NATURAL);
}

void home_screen(struct desk *d)
{
    g_object_set_data(G_OBJECT(d->home), "form-status", NULL);
    g_object_set_data(G_OBJECT(d->home), "home-location", NULL);
    g_object_set_data(G_OBJECT(d->home), "home-mode", NULL);
    gtk_widget_set_sensitive(d->home, TRUE);
    gtk_widget_set_visible(d->destination_hint, FALSE);
    gtk_label_set_text(GTK_LABEL(d->project_title), "CCURATE");
    gtk_widget_set_tooltip_text(d->project_title, "CCurate Home");
    const char *hint = "Home    /    Start a project or open a catalog or archive";
    gtk_label_set_text(GTK_LABEL(d->status), hint);
    gtk_widget_set_tooltip_text(d->status, hint);
    gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "view-owner"), FALSE);
    gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "attention"), FALSE);
    gtk_widget_set_visible(d->home, TRUE);
    gtk_widget_set_visible(d->workspace, FALSE);
    gtk_widget_set_visible(g_object_get_data(G_OBJECT(d->window), "tools"), FALSE);
    clear_box(d->home);
    GtkWidget *columns = row(NULL, 65);
    gtk_widget_set_halign(columns, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(columns, GTK_ALIGN_CENTER);
    scroll(d->home, columns);
    gtk_widget_add_css_class(columns, "welcome");
    GtkWidget *left = column(columns, 12);
    caption(left, "brand", "CCurate");
    caption(left, "lead", "Organize drives into one verified collection.");
    GtkWidget *new_button = action(left, "New project", "border", G_CALLBACK(show_form), d);
    cc_button_icon(new_button, "document-new-symbolic");
    g_object_set_data(G_OBJECT(new_button), "create", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(d->home), "home-new", new_button);
    cc_shortcut_hint(d, new_button, "New project", "Ctrl+N", CC_HINT_SUFFIX);
    caption(left, "sub", "        Name the collection and choose where to save your work.");
    GtkWidget *open = action(left, "Open project", "border", G_CALLBACK(show_form), d);
    cc_button_icon(open, "document-open-symbolic");
    g_object_set_data(G_OBJECT(d->home), "home-open", open);
    cc_shortcut_hint(d, open, "Open project", "Ctrl+O", CC_HINT_SUFFIX);
    caption(left, "sub", "        Restore its tabs, decisions and pending work.");
    g_autofree char *last = NULL;
    if (*d->project) {
        last = g_strdup(d->project);
    } else {
        g_file_get_contents(d->recent, &last, NULL, NULL);
    }
    if (last && *last) {
        GtkWidget *reopen = action(left, "Reopen project", "border", G_CALLBACK(resume), d);
        cc_button_icon(reopen, "document-open-recent-symbolic");
        GtkWidget *recent = caption(left, "sub", "        %s", last);
        gtk_label_set_max_width_chars(GTK_LABEL(recent), 44);
        g_object_set_data_full(G_OBJECT(reopen), "recent", g_steal_pointer(&last), g_free);
    }
    put(left, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    const char *titles[] = {"Index a mounted source", "Open catalog", "Open archive"};
    const char *icons[] = {"list-add-symbolic", "document-open-symbolic", "folder-open-symbolic"};
    const char *modes[] = {"--source", "--catalog", "--archive"};
    for (guint i = 0; i < G_N_ELEMENTS(titles); ++i) {
        GtkWidget *quick = action(left, titles[i], "border", G_CALLBACK(show_form), d);
        cc_button_icon(quick, icons[i]);
        g_object_set_data(G_OBJECT(quick), "mode", (gpointer)modes[i]);
        g_autofree char *key = g_strdup_printf("home-%u", i + 1);
        g_object_set_data(G_OBJECT(d->home), key, quick);
        const char *shortcuts[] = {"Ctrl+1", "Ctrl+2", "Ctrl+3"};
        cc_shortcut_hint(d, quick, titles[i], shortcuts[i], CC_HINT_SUFFIX);
    }
    caption(left, "sub", "Alt+S    Browse a source    ·    Alt+D    Browse an archive");
    put(columns, gtk_separator_new(GTK_ORIENTATION_VERTICAL), NULL);
    GtkWidget *right = column(columns, 15);
    gtk_widget_set_size_request(right, 420, -1);
    gtk_widget_set_valign(right, GTK_ALIGN_START);
    gtk_widget_add_css_class(right, "card");
    g_object_set_data(G_OBJECT(d->home), "form", right);
    caption(right, "title", "What is a project?");
    caption(right, "sub",
            "Your project keeps the source list, your plan and the\n"
            "arrangement of your views, even with drives unplugged.");
    caption(right, "strong", "01     Index");
    caption(right, "sub", "         One portable catalog per source.");
    caption(right, "strong", "02     Organize");
    caption(right, "sub", "         Compare content and build the result offline.");
    caption(right, "strong", "03     Verify");
    caption(right, "sub", "         Approve the plan before selecting a destination.");
    caption(right, "mint", "Next launch    /    Restore the last project");
}

/* The draft and the rules are independent. Browsing can only fill the draft.
 * Keep raw paths in insertion order so a checkpoint reuses the same scope. */
struct scan_rules {
    GtkWidget *folder, *draft, *summary, *list, *frame, *status, *clear, *start;
    GPtrArray *paths, *effective;
    char *source;
    gboolean damaged;
};

static void free_rules(gpointer data)
{
    struct scan_rules *rules = data;
    g_ptr_array_unref(rules->paths);
    g_ptr_array_unref(rules->effective);
    g_free(rules->source);
    g_free(rules);
}

static void show_rules(struct scan_rules *rules);

static void remove_rule(GtkWidget *button, gpointer data)
{
    struct scan_rules *rules = data;
    guint i = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "position"));
    g_ptr_array_remove_index(rules->paths, i);
    show_rules(rules);
}

static void clear_rules(GtkWidget *button, gpointer data)
{
    (void)button;
    struct scan_rules *rules = data;
    rules->damaged = FALSE;
    g_ptr_array_set_size(rules->paths, 0);
    gtk_editable_set_text(GTK_EDITABLE(rules->draft), "");
    show_rules(rules);
}

static gboolean root_changed(const struct scan_rules *rules)
{
    return rules->paths->len &&
           g_strcmp0(rules->source, gtk_editable_get_text(GTK_EDITABLE(rules->folder)));
}

static void source_edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct scan_rules *rules = data;
    gboolean different = root_changed(rules);
    gtk_label_set_text(GTK_LABEL(rules->status),
                       rules->damaged ? "Saved exclusions are incomplete. Clear and re-enter them."
                       : different ? "These exclusions belong to another root. Restore that root "
                                     "or clear the list."
                                   : "");
    gtk_widget_set_visible(rules->clear, different || rules->damaged);
    gtk_widget_set_sensitive(rules->start, !different && !rules->damaged);
}

/* Covering a narrower rule does not discard it. Removing its parent restores
 * that rule, while the scan receives only the outermost exclusions. */
static gboolean covered_by_folder(GHashTable *paths, const char *path)
{
    g_autofree char *copy = g_strdup(path);
    for (char *slash = strrchr(copy, '/'); slash; slash = strrchr(copy, '/')) {
        *slash = 0;
        if (g_hash_table_contains(paths, copy))
            return TRUE;
    }
    return FALSE;
}

static void make_rule_row(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    GtkWidget *line = row(NULL, 6);
    stretch(caption(line, "mono", "%s", ""));
    caption(line, "sub", "%s", "");
    GtkWidget *remove = action(line, "Remove", "border", G_CALLBACK(remove_rule), data);
    cc_button_icon(remove, "list-remove-symbolic");
    gtk_list_item_set_activatable(item, FALSE);
    gtk_list_item_set_child(item, line);
}

static void bind_rule_row(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    (void)data;
    GObject *record = gtk_list_item_get_item(item);
    const char *path = gtk_string_object_get_string(GTK_STRING_OBJECT(record));
    GtkWidget *line = gtk_list_item_get_child(item);
    GtkWidget *name = gtk_widget_get_first_child(line);
    GtkWidget *state = gtk_widget_get_next_sibling(name);
    GtkWidget *remove = gtk_widget_get_last_child(line);
    gtk_label_set_text(GTK_LABEL(name), path);
    gtk_widget_set_tooltip_text(name, path);
    gtk_label_set_text(GTK_LABEL(state),
                       g_object_get_data(record, "covered") ? "Covered by parent" : "");
    g_autofree char *hint = g_strdup_printf("Remove exclusion    %s", path);
    cc_control_name(remove, hint);
    g_object_set_data(G_OBJECT(remove), "position", g_object_get_data(record, "position"));
}

static void show_rules(struct scan_rules *rules)
{
    g_ptr_array_set_size(rules->effective, 0);
    guint n = rules->paths->len;
    g_autoptr(GHashTable) paths = g_hash_table_new(g_str_hash, g_str_equal);
    for (guint i = 0; i < n; ++i)
        g_hash_table_add(paths, g_ptr_array_index(rules->paths, i));
    /* Newest first for immediate feedback, original order for the scanner. */
    GListStore *rows = g_list_store_new(GTK_TYPE_STRING_OBJECT);
    for (guint i = n; i > 0; --i) {
        char *path = g_ptr_array_index(rules->paths, i - 1);
        gboolean covered = covered_by_folder(paths, path);
        g_autofree char *display = cc_display_path(path);
        g_autoptr(GtkStringObject) entry = gtk_string_object_new(display);
        g_object_set_data(G_OBJECT(entry), "covered", GINT_TO_POINTER(covered));
        g_object_set_data(G_OBJECT(entry), "position", GUINT_TO_POINTER(i - 1));
        g_list_store_append(rows, entry);
    }
    for (guint i = 0; i < n; ++i) {
        char *path = g_ptr_array_index(rules->paths, i);
        if (!covered_by_folder(paths, path))
            g_ptr_array_add(rules->effective, path);
    }
    g_autoptr(GtkNoSelection) model = gtk_no_selection_new(G_LIST_MODEL(rows));
    gtk_list_view_set_model(GTK_LIST_VIEW(rules->list), GTK_SELECTION_MODEL(model));
    gtk_widget_set_visible(rules->frame, n > 0);
    g_autofree char *text =
        n ? g_strdup_printf("Active exclusions    %u    /    A folder excludes all its contents.",
                            rules->effective->len)
          : g_strdup("No exclusions. All accessible folders and files will be scanned.");
    gtk_label_set_text(GTK_LABEL(rules->summary), text);
    gtk_widget_set_tooltip_text(rules->summary, text);
    gtk_widget_set_tooltip_text(rules->start, text);
    gtk_button_set_label(GTK_BUTTON(rules->start), n ? "Scan with exclusions" : "Scan entire source");
    source_edited(NULL, rules);
}

static const char *rule_root(struct scan_rules *rules)
{
    if (rules->damaged || root_changed(rules))
        return NULL;
    const char *folder = gtk_editable_get_text(GTK_EDITABLE(rules->folder));
    if (g_path_is_absolute(folder))
        return folder;
    gtk_label_set_text(GTK_LABEL(rules->status), "Choose a mounted root first.");
    gtk_widget_grab_focus(rules->folder);
    return NULL;
}

static void browse_rule(GtkWidget *button, gpointer data)
{
    (void)button;
    struct scan_rules *rules = data;
    const char *folder = rule_root(rules);
    if (folder)
        cc_show_path_picker(rules->draft, G_CALLBACK(pick), folder);
}

static char *relative_rule(const char *folder, const char *text)
{
    g_autofree char *path = NULL;
    if (g_path_is_absolute(text)) {
        /* Do not silently simplify traversal components across a symlink. */
        g_auto(GStrv) parts = g_strsplit_set(text, "/" G_DIR_SEPARATOR_S, -1);
        if (g_strv_contains((const gchar *const *)parts, ".."))
            return NULL;
        g_autoptr(GFile) parent = g_file_new_for_path(folder);
        g_autoptr(GFile) child = g_file_new_for_path(text);
        path = g_file_get_relative_path(parent, child);
    } else {
        path = g_strdup(text);
    }
#ifdef G_OS_WIN32
    if (path)
        g_strdelimit(path, "\\", '/');
    if (path && strchr(path, ':'))
        return NULL;
#endif
    return cc_valid_path(path) ? g_steal_pointer(&path) : NULL;
}

static void add_rule(GtkWidget *button, gpointer data)
{
    (void)button;
    struct scan_rules *rules = data;
    const char *folder = rule_root(rules);
    if (!folder)
        return;
    GtkEditable *entry = GTK_EDITABLE(rules->draft);
    g_autofree char *path = relative_rule(folder, cc_picked_path(rules->draft));
    if (!path || g_ptr_array_find_with_equal_func(rules->paths, path, g_str_equal, NULL)) {
        gtk_label_set_text(GTK_LABEL(rules->status),
                           path ? "This path is already listed."
                                : "Enter a file or folder inside the mounted root, without '..'.");
        gtk_widget_grab_focus(rules->draft);
        return;
    }
    if (!rules->paths->len)
        replace(&rules->source, folder);
    g_ptr_array_add(rules->paths, g_steal_pointer(&path));
    gtk_editable_set_text(entry, "");
    show_rules(rules);
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(rules->frame)),
                             0);
    gtk_widget_grab_focus(rules->draft);
}

static void restore_rules(struct scan_rules *rules, GKeyFile *record)
{
    rules->source = g_key_file_get_string(record, "attempt", "folder", NULL);
    for (guint i = 0;; ++i) {
        g_autofree char *key = g_strdup_printf("omit-%u", i);
        g_autofree char *encoded = g_key_file_get_string(record, "attempt", key, NULL);
        if (!encoded)
            break;
        gsize n = 0;
        g_autofree guchar *raw = g_base64_decode(encoded, &n);
        g_autofree char *path = n ? g_strndup((char *)raw, n) : NULL;
        if (!cc_valid_path(path) || strlen(path) != n) {
            rules->damaged = TRUE;
            return;
        }
        g_ptr_array_add(rules->paths, g_steal_pointer(&path));
    }
}

static void start_scan(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    struct scan_rules *rules = g_object_get_data(G_OBJECT(button), "rules");
    const char *folder = rule_root(rules);
    if (!folder)
        return;
    if (*gtk_editable_get_text(GTK_EDITABLE(rules->draft))) {
        form_error(button, rules->draft, "Add the pending exclusion or clear it before scanning.");
        return;
    }
    if (!*value(button, "name")) {
        form_error(button, g_object_get_data(G_OBJECT(button), "name"), "Enter a source name.");
        return;
    }
    if (!g_path_is_absolute(value(button, "catalog"))) {
        form_error(button, g_object_get_data(G_OBJECT(button), "catalog"),
                   "Choose an absolute path for the new catalog.");
        return;
    }
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, g_object_get_data(G_OBJECT(button), "resume") ? "scan-resume" : "scan");
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, (gpointer)value(button, "catalog"));
    g_ptr_array_add(args, (gpointer)folder);
    g_ptr_array_add(args, (gpointer)value(button, "name"));
    g_ptr_array_add(args, (gpointer)value(button, "comment"));
    for (guint i = 0; i < rules->effective->len; ++i)
        g_ptr_array_add(args, g_ptr_array_index(rules->effective, i));
    g_ptr_array_add(args, NULL);
    guint before = d->job_token;
    submit(d, NULL, changed, (const char **)args->pdata);
    if (before != d->job_token) {
        g_object_set_data(G_OBJECT(p->box), "attempt", NULL);
        render(p);
    }
}

static void scan_warning(GtkWidget *box, const char *style, const char *text);

void cc_cancel_exclusion(struct page *p)
{
    if (!p || p->type != scan || !p->summary)
        return;
    GtkWidget *review = gtk_widget_get_first_child(p->summary);
    if (!review)
        return;
    struct page *query = g_object_get_data(G_OBJECT(review), "scan-query");
    if (query) {
        stop_directory(query);
        ++query->serial;
    }
    clear_box(p->summary);
}

static void exclusion_edited(GtkEditable *edit, gpointer data)
{
    (void)edit;
    cc_cancel_exclusion(data);
}

static void use_selected_path(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct desk *d = p->desk;
    if (!d->selected || !*d->selected || g_strcmp0(d->selected_id, p->id)) {
        message(d, "Select a file or folder in Files for this source first.");
        return;
    }
    cc_cancel_exclusion(p);
    cc_set_picked_path(p->entry, d->selected);
    gtk_widget_grab_focus(p->apply);
}

static void cancel_exclusion(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    cc_cancel_exclusion(p);
    gtk_widget_grab_focus(p->apply);
}

static gboolean same_publication(struct page *p, const struct cc_exclusion_review *reply)
{
    char **s = lookup(p->desk, p->id);
    return reply && s && g_strv_length(s) > publication_token &&
           !strcmp(reply->uuid, p->id) && !strcmp(reply->token, s[publication_token]) &&
           *reply->snapshot && !strcmp(reply->snapshot, p->desk->snapshot);
}

static void bind_rule(GtkWidget *button, const struct cc_exclusion_review *reply, const char *path)
{
    g_object_set_data_full(G_OBJECT(button), "rule", g_strdup(path), g_free);
    g_object_set_data_full(G_OBJECT(button), "source-id", g_strdup(reply->uuid), g_free);
    g_object_set_data_full(G_OBJECT(button), "snapshot", g_strdup(reply->snapshot), g_free);
}

static gboolean rule_current(GtkWidget *button, struct page *p)
{
    struct desk *d = p->desk;
    if (!gtk_widget_get_root(button) || !gtk_widget_is_sensitive(button) ||
        !gtk_widget_is_ancestor(button, p->content))
        return FALSE;
    if (d->busy || d->loading || d->restoring || d->closing) {
        message(d, "Wait for the project to finish updating before changing exclusions.");
        return FALSE;
    }
    if (!lookup(d, p->id) || g_strcmp0(g_object_get_data(G_OBJECT(button), "source-id"), p->id) ||
        g_strcmp0(g_object_get_data(G_OBJECT(button), "snapshot"), d->snapshot)) {
        gtk_widget_set_sensitive(button, FALSE);
        message(d, "Project or catalog changed. Reopen Scan and review the current scope.");
        return FALSE;
    }
    return TRUE;
}

static void confirm_exclusion(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(button), "rule");
    if (!rule_current(button, p) || g_strcmp0(path, cc_picked_path(p->entry)))
        return;
    request(p->desk, NULL, changed, "exclude", p->desk->project, p->id, path, NULL);
    cc_cancel_exclusion(p);
}

static void exclusion_reviewed(struct desk *d, struct page *query, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    if (!gtk_widget_get_root(query->box))
        return;
    struct page *p = g_object_get_data(G_OBJECT(query->box), "owner");
    const struct cc_exclusion_review *reply =
        g_object_get_data(G_OBJECT(query->box), "exclusion-review");
    GtkWidget *body = query->content;
    clear_box(body);
    if (error || !same_publication(p, reply) || g_strcmp0(reply->path, cc_picked_path(p->entry))) {
        scan_warning(body, "gold", error ? error : "Scope changed. Review the exclusion again.");
        return;
    }
    g_autofree char *path = cc_display_path(reply->path);
    GtkWidget *subject = caption(body, "mono", "Exclude    %s", path);
    gtk_widget_set_tooltip_text(subject, path);
    gtk_label_set_selectable(GTK_LABEL(subject), TRUE);
    g_autofree char *size = g_format_size_full(reply->bytes, G_FORMAT_SIZE_IEC_UNITS);
    caption(body, "strong",
            "%" G_GUINT64_FORMAT " path%s    /    %" G_GUINT64_FORMAT
            " file%s    /    %s    /    %" G_GUINT64_FORMAT " content group%s",
            (guint64)reply->paths, reply->paths == 1 ? "" : "s", (guint64)reply->files,
            reply->files == 1 ? "" : "s", size, (guint64)reply->groups,
            reply->groups == 1 ? "" : "s");
    caption(body, "gold", "%" G_GUINT64_FORMAT " affected placement%s in this project",
            (guint64)reply->placements, reply->placements == 1 ? "" : "s");
    scan_warning(body, "sub",
                 "All projects sharing this catalog lose matching entries. Other projects are "
                 "checked when reopened. Originals and completed copies stay intact.");
    cc_exclusion_links(body, reply);
    bind_rule(query->apply, reply, reply->path);
    gtk_widget_set_sensitive(query->apply, TRUE);
}

static void release_scan_query(gpointer data)
{
    struct page *query = data;
    stop_directory(query);
    g_free(query);
}

/* Neither a verification nor a scope review may supersede loading the
 * saved rules and issue pages. Their owners have independent serials. */
static struct page *scan_query(struct page *p, GtkWidget *widget)
{
    struct page *query = g_object_get_data(G_OBJECT(widget), "scan-query");
    if (!query) {
        query = g_new0(struct page, 1);
        query->desk = p->desk;
        query->type = scan;
        query->box = widget;
        g_object_set_data_full(G_OBJECT(widget), "scan-query", query, release_scan_query);
        g_object_set_data(G_OBJECT(widget), "owner", p);
    }
    return query;
}

/* This request belongs to one review, independently of Scan's issue list
 * and its paging serial. Editing, cancelling or replacing the review drops
 * its owner and interrupts both inventory and linked-project reads. */
static void review_exclusion(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = cc_picked_path(p->entry);
    if (!*path) {
        message(d, "Choose the path to exclude first.");
        return;
    }
    if (cc_catalog_read_blocked(d) || d->loading || d->restoring || !*d->snapshot ||
        !lookup(d, p->id)) {
        message(d, "Wait for the project to finish loading before reviewing exclusions.");
        return;
    }
    cc_cancel_exclusion(p);
    struct page *query = scan_query(p, column(p->summary, 4));
    query->content = column(query->box, 4);
    caption(query->content, "sub", "Checking paths, groups and linked projects…");
    GtkWidget *bar = row(query->box, 6);
    GtkWidget *cancel = action(bar, "Cancel", "border", G_CALLBACK(cancel_exclusion), p);
    query->apply = action(bar, "Confirm exclusion", "border", G_CALLBACK(confirm_exclusion), p);
    gtk_widget_set_sensitive(query->apply, FALSE);
    cc_review_choices(bar, cancel, query->apply);
    request(d, query, exclusion_reviewed, "exclusion-impact", d->project, p->id, path, NULL);
}

static void include_again(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (!rule_current(button, p))
        return;
    if (!g_object_get_data(G_OBJECT(button), "confirm")) {
        g_object_set_data(G_OBJECT(button), "confirm", GINT_TO_POINTER(1));
        gtk_button_set_label(GTK_BUTTON(button), "Confirm removal");
        message(p->desk, "Removing this rule requires a new source scan. Other rules still apply.");
        return;
    }
    const char *path = g_object_get_data(G_OBJECT(button), "rule");
    request(p->desk, NULL, changed, "include", p->desk->project, p->id, path, NULL);
}

static void retry_files(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *one = g_object_get_data(G_OBJECT(button), "path");
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "retry");
    g_ptr_array_add(args, d->project);
    g_ptr_array_add(args, p->id);
    if (one) {
        g_ptr_array_add(args, (gpointer)one);
    } else {
        GHashTable *chosen = g_object_get_data(G_OBJECT(p->table), "retry-paths");
        GHashTableIter iter;
        gpointer path;
        g_hash_table_iter_init(&iter, chosen);
        while (g_hash_table_iter_next(&iter, &path, NULL))
            g_ptr_array_add(args, path);
    }
    if (args->len > 4) {
        g_ptr_array_add(args, NULL);
        submit(d, NULL, changed, (const char **)args->pdata);
    }
}

static void retry_attributes(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    const char *path = g_object_get_data(G_OBJECT(button), "scope");
    if (!g_object_get_data(G_OBJECT(button), "confirm")) {
        g_object_set_data(G_OBJECT(button), "confirm", GINT_TO_POINTER(1));
        gtk_button_set_label(GTK_BUTTON(button), *path ? "Confirm folder refresh"
                                                       : "Confirm source refresh");
        return;
    }
    request(p->desk, NULL, changed, "incremental", p->desk->project, p->id,
            *path ? path : NULL, NULL);
}

static void load_pending(struct page *p, GtkWidget *list, guint64 offset);

/* A row can leave the viewport at any time. The selection belongs to its
 * source tab and uses the exact catalog bytes, never a row number. */
static void select_retry(GtkCheckButton *item, gpointer data)
{
    struct page *p = data;
    GtkWidget *retry = g_object_get_data(G_OBJECT(p->table), "retry-selected");
    GHashTable *chosen = g_object_get_data(G_OBJECT(p->table), "retry-paths");
    const char *path = g_object_get_data(G_OBJECT(item), "path");
    if (gtk_check_button_get_active(item))
        g_hash_table_add(chosen, g_strdup(path));
    else
        g_hash_table_remove(chosen, path);
    guint n = g_hash_table_size(chosen);
    g_autofree char *text = g_strdup_printf("Retry selected (%u)", n);
    gtk_button_set_label(GTK_BUTTON(retry), text);
    gtk_widget_set_sensitive(retry, n > 0);
}

static void pending_loaded(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *list = cc_rows_fetched(p);
    guint64 offset = list ? cc_rows_requested(list) : 0;
    if (!list)
        clear_box(p->table);
    gtk_widget_set_sensitive(p->apply, TRUE);
    if (error) {
        if (list)
            cc_rows_problem(list, error);
        else
            scan_warning(p->table, "gold", error);
        return;
    }
    char **s = lookup(d, p->id);
    if (!s) {
        return;
    }
    gboolean online = *s[root] && !binding_conflict(s) && strcmp(s[field_count], "changed");
    const struct cc_pending_list *reply = g_object_get_data(G_OBJECT(p->box), "pending-list");
    if (!reply || (list && g_strcmp0(reply->token, g_object_get_data(G_OBJECT(list), "token")))) {
        const char *why = "The catalog changed. Reopen Scan.";
        if (list)
            cc_rows_problem(list, why);
        else
            scan_warning(p->table, "gold", why);
        return;
    }
    guint count = reply->count;
    if (!list) {
        GHashTable *paths = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        g_object_set_data_full(G_OBJECT(p->table), "retry-paths", paths,
                               (GDestroyNotify)g_hash_table_unref);
        GtkWidget *toolbar = row(p->table, 5);
        stretch(caption(toolbar, "small", "UNVERIFIED FILES AND INCOMPLETE METADATA"));
        GtkWidget *retry = action(toolbar, "Retry selected (0)", "border",
                                  G_CALLBACK(retry_files), p);
        gtk_widget_set_sensitive(retry, FALSE);
        g_object_set_data(G_OBJECT(p->table), "retry-selected", retry);
        scan_warning(
            p->table, "sub",
            online ? "Last observed causes. Retrying a file requires a fresh, stable read."
                   : "Reconnect the same source and refresh any changed catalog before retrying.");
    }
    GHashTable *chosen = g_object_get_data(G_OBJECT(p->table), "retry-paths");
    GtkWidget *batch = column(NULL, 4);
    for (guint i = 0; i < count; ++i) {
        const struct cc_pending_row *record = &reply->rows[i];
        gboolean file_pending = record->unverified;
        GtkWidget *item = column(batch, 3);
        GtkWidget *line_box = row(item, 4);
        g_autofree char *size = g_format_size_full(record->size, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *path = cc_display_path(record->path);
        GtkWidget *name = stretch(caption(line_box, "mono", "%s", path));
        gtk_widget_set_tooltip_text(name, path);
        caption(line_box, "sub", "%s", size);
        scan_warning(item, file_pending ? "gold" : "mint", record->reason);
        if (*record->attributes)
            scan_warning(item, "sub", record->attributes);
        if (*record->header)
            scan_warning(item, "sub", record->header);
        if (record->file) {
            GtkWidget *retry =
                action(line_box, file_pending ? "Retry file" : "Retry file and metadata",
                       "border", G_CALLBACK(retry_files), p);
            gtk_widget_set_sensitive(retry, online);
            g_object_set_data_full(G_OBJECT(item), "pending-path", g_strdup(record->path), g_free);
            g_object_set_data_full(G_OBJECT(retry), "path", g_strdup(record->path), g_free);
            GtkWidget *select = gtk_check_button_new();
            gtk_box_prepend(GTK_BOX(line_box), select);
            gtk_widget_set_sensitive(select, online);
            cc_control_name(select, "Select for retry");
            gtk_widget_set_tooltip_text(select, "Include this file in Retry selected");
            gtk_check_button_set_active(GTK_CHECK_BUTTON(select),
                                        g_hash_table_contains(chosen, record->path));
            g_object_set_data_full(G_OBJECT(select), "path", g_strdup(record->path), g_free);
            g_object_set_data(G_OBJECT(item), "pending-select", select);
            g_signal_connect(select, "toggled", G_CALLBACK(select_retry), p);
        } else {
            g_autofree char *parent = g_path_get_dirname(record->path);
            const char *scope = strcmp(parent, ".") ? parent : "";
            GtkWidget *retry = action(line_box, *scope ? "Refresh parent folder"
                                                       : "Refresh whole source",
                                      "border", G_CALLBACK(retry_attributes), p);
            gtk_widget_set_sensitive(retry, online);
            g_object_set_data_full(G_OBJECT(retry), "scope", g_strdup(scope), g_free);
            g_autofree char *display = cc_display_path(scope);
            g_autofree char *notice = g_strdup_printf(
                "Incremental rescan in all linked projects    /    %s",
                *display ? display : "Source root");
            gtk_widget_set_tooltip_text(retry, notice);
        }
    }
    /* Bookmarks map dense issue offsets to sparse catalog rows. Each
     * fetch skips already inspected clean paths, including on the way up. */
    GArray *bookmarks;
    if (!list) {
        bookmarks = g_array_new(FALSE, FALSE, sizeof(guint64));
        g_array_append_val(bookmarks, offset);
        g_object_set_data_full(G_OBJECT(batch), "cursors", bookmarks, (GDestroyNotify)g_array_unref);
        g_object_set_data_full(G_OBJECT(batch), "token", g_strdup(reply->token), g_free);
    } else {
        bookmarks = g_object_get_data(G_OBJECT(list), "cursors");
    }
    gboolean more = count && reply->next && offset + count < reply->total;
    if (more && offset / CC_PENDING_BATCH + 1 == bookmarks->len)
        g_array_append_val(bookmarks, reply->next);
    if (list) {
        cc_rows_extend(list, batch, offset, count, more);
    } else {
        cc_rows_stream(p, p->table, batch, count, more, load_pending);
        if (!count)
            caption(p->table, "sub", "No pending issues in this catalog.");
    }
}

static void load_pending(struct page *p, GtkWidget *list, guint64 offset)
{
    guint64 cursor = 0;
    if (list) {
        GArray *bookmarks = g_object_get_data(G_OBJECT(list), "cursors");
        if (offset % CC_PENDING_BATCH || offset / CC_PENDING_BATCH >= bookmarks->len) {
            cc_rows_problem(list, "Reopen Scan to refresh this list.");
            return;
        }
        cursor = g_array_index(bookmarks, guint64, offset / CC_PENDING_BATCH);
    } else {
        cc_file_scroll(p->scroller);
        gtk_widget_set_sensitive(p->apply, FALSE);
        clear_box(p->table);
        caption(p->table, "sub", "Loading unverified files…");
    }
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, cursor);
    request(p->desk, p, pending_loaded, "unverified", p->desk->project, p->id, start,
            "--details", NULL);
}

static void review_details(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_exclusion_review *reply =
        g_object_get_data(G_OBJECT(p->box), "exclusion-review");
    if (error || !same_publication(p, reply) || reply->path) {
        caption(p->content, "gold", "%s", error ? error : "Catalog changed. Reopen Scan.");
        return;
    }
    gtk_widget_set_sensitive(p->apply, TRUE);
    caption(p->content, "small", "SAVED EXCLUSIONS");
    if (!reply->count)
        caption(p->content, "sub", "No exclusions");
    for (size_t i = 0; i < reply->count; ++i) {
        GtkWidget *item = row(p->content, 4);
        g_autofree char *path = cc_display_path(reply->rules[i]);
        GtkWidget *name = stretch(caption(item, "mono", "%s", path));
        gtk_widget_set_tooltip_text(name, path);
        GtkWidget *remove = action(item, "Remove rule", "border", G_CALLBACK(include_again), p);
        bind_rule(remove, reply, reply->rules[i]);
    }
    char **s = lookup(d, p->id);
    if (s && (strcmp(s[pending], "0") || (g_strv_length(s) > partial_metadata &&
                                          strcmp(s[partial_metadata], "0")))) {
        load_pending(p, NULL, 0);
    }
}

static void verified(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)p;
    (void)lines;
    if (!error && d->verified_revision) {
        g_autofree char *notice = g_strdup_printf("Full catalog verified    /    Revision %s",
                                                  d->verified_revision);
        message(d, notice);
    }
}

static void source_cmd(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *cmd = g_object_get_data(G_OBJECT(button), "cmd");
    const char *arg = g_object_get_data(G_OBJECT(button), "entry") ? value(button, "entry") : NULL;
    if (!strcmp(cmd, "refresh") || !strcmp(cmd, "incremental")) {
        char **s = lookup(d, p->id);
        if (!s || !*s[root] || g_strcmp0(s[root], value(p->box, "mounted-folder"))) {
            message(d, "Locate the source and confirm its root before refreshing.");
            return;
        }
    }
    if (!strcmp(cmd, "describe")) {
        request(d, NULL, changed, cmd, d->project, p->id, value(button, "name"),
                value(button, "comment"), NULL);
    } else if (!strcmp(cmd, "verify")) {
        char **s = lookup(d, p->id);
        if (s)
            request(d, scan_query(p, button), verified, "verify", s[catalog], NULL);
    } else if (!strcmp(cmd, "attach"))
        request(d, NULL, changed, cmd, d->project, arg, NULL);
    else
        request(d, NULL, changed, cmd, d->project, p->id, arg, NULL);
}

static GtkWidget *command(GtkWidget *parent, struct page *p, const char *title, const char *verb,
                          GtkWidget *entry)
{
    GtkWidget *b = action(parent, title, "border", G_CALLBACK(source_cmd), p);
    g_object_set_data(G_OBJECT(b), "cmd", (gpointer)verb);
    g_object_set_data(G_OBJECT(b), "entry", entry);
    return b;
}

static void move_edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    GtkWidget *button = data;
    gtk_button_set_label(GTK_BUTTON(button), "Review catalog move");
    g_object_set_data(G_OBJECT(button), "confirm", NULL);
    clear_box(g_object_get_data(G_OBJECT(button), "review"));
    gtk_widget_set_sensitive(button, TRUE);
}

static void review_move(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = value(button, "destination");
    char **s = lookup(d, p->id);
    if (!s || !*d->snapshot)
        return;
    if (g_strcmp0(g_object_get_data(G_OBJECT(button), "confirm"), path)) {
        GtkWidget *box = g_object_get_data(G_OBJECT(button), "review");
        clear_box(box);
        caption(box, "mono", "From    %s", s[catalog]);
        caption(box, "mono", "To    %s", path);
        scan_warning(box, "gold", "Only this project will follow the move. Other linked projects "
                                   "will need Locate catalog. Source files stay untouched.");
        g_object_set_data_full(G_OBJECT(button), "confirm", g_strdup(path), g_free);
        gtk_button_set_label(GTK_BUTTON(button), "Confirm catalog move");
        gtk_widget_set_sensitive(button, FALSE);
        cc_link_review(p, box, button);
        return;
    }
}

static void move_catalog(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = value(button, "destination");
    if (!lookup(d, p->id) || d->busy || d->loading || !*d->snapshot ||
        !gtk_widget_is_sensitive(button)) {
        message(d, "Wait for the project to finish loading.");
        return;
    }
    if (!g_path_is_absolute(path)) {
        message(d, "Choose an unused absolute filename outside source folders.");
        return;
    }
    if (!g_strcmp0(g_object_get_data(G_OBJECT(button), "confirm"), path)) {
        request(d, NULL, changed, "move-catalog", d->project, p->id, path, NULL);
        return;
    }
    const struct cc_path_input field = {g_object_get_data(G_OBJECT(button), "destination"),
                                        CC_NEW_CATALOG,
                                        "Choose an unused absolute filename outside source folders."};
    cc_check_paths(d, button, NULL, &field, 1, review_move, p);
}

static void show_known_projects(GtkExpander *panel, GParamSpec *property, gpointer data)
{
    (void)property;
    if (gtk_expander_get_expanded(panel)) {
        GtkWidget *list = gtk_expander_get_child(panel);
        clear_box(list);
        cc_link_review(data, list, NULL);
    }
}

static void catalog_move_form(struct page *p, GtkWidget *box)
{
    GtkWidget *links = put(box, gtk_expander_new("Review other linked projects"), NULL);
    gtk_expander_set_child(GTK_EXPANDER(links), column(NULL, 4));
    g_signal_connect(links, "notify::expanded", G_CALLBACK(show_known_projects), p);
    GtkWidget *toggle = put(box, gtk_expander_new("Move or rename catalog"), NULL);
    g_object_set_data(G_OBJECT(p->box), "catalog-move", toggle);
    GtkWidget *form = column(NULL, 4);
    gtk_expander_set_child(GTK_EXPANDER(toggle), form);
    GtkWidget *file = location(form, "NEW CATALOG FILE", "", GTK_FILE_CHOOSER_ACTION_SAVE);
    GtkWidget *button = action(form, "Review catalog move", "border", G_CALLBACK(move_catalog), p);
    g_object_set_data(G_OBJECT(button), "destination", file);
    g_object_set_data(G_OBJECT(button), "review", column(form, 4));
    g_signal_connect_object(file, "changed", G_CALLBACK(move_edited), button, 0);
}

static void mount_edited(GtkEditable *entry, gpointer data)
{
    GtkExpander *expander = data;
    (void)entry;
    gtk_expander_set_expanded(expander, FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(expander), FALSE);
    gtk_expander_set_label(expander,
                           "Mount path edited. Bind the root before reviewing a replacement.");
}

static gboolean confirmed_binding(GtkWidget *button)
{
    GtkCheckButton *accept = g_object_get_data(G_OBJECT(button), "accept");
    const char *path = g_object_get_data(G_OBJECT(button), "bound");
    return path && *path && !strcmp(path, value(button, "mount")) &&
           !strcmp(path, value(button, "confirmation")) && gtk_check_button_get_active(accept);
}

static void confirmation_changed(GtkWidget *widget, gpointer data)
{
    GtkWidget *button = data;
    (void)widget;
    gtk_widget_set_sensitive(button, confirmed_binding(button));
}

static void replace_catalog(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    char **s = lookup(d, p->id);
    const char *bound = g_object_get_data(G_OBJECT(button), "bound");
    if (d->busy || d->loading || d->restoring || !d->snapshot[0] || !s || !*review_root(s) ||
        g_strcmp0(review_root(s), bound) || !gtk_widget_is_sensitive(button) ||
        g_strcmp0(g_object_get_data(G_OBJECT(button), "root-snapshot"), d->snapshot) ||
        !confirmed_binding(button)) {
        message(d, "Check the bound source and confirm the expected removals again.");
        return;
    }
    /* The worker rechecks availability and the project snapshot before scanning.
     * Only the recorded binding is eligible, never a path from the form. */
    gtk_check_button_set_active(g_object_get_data(G_OBJECT(button), "accept"), FALSE);
    request(d, NULL, changed, "refresh-confirmed", d->project, p->id, NULL);
}

static void scan_warning(GtkWidget *box, const char *style, const char *text)
{
    GtkWidget *warning = caption(box, style, "%s", text);
    gtk_label_set_ellipsize(GTK_LABEL(warning), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(warning), TRUE);
}

static void run_folder_refresh(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    char **s = lookup(d, p->id);
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "folder");
    const char *path = entry ? gtk_editable_get_text(entry) : p->path;
    if (cc_refresh_blocked(d) || !d->snapshot[0]) {
        message(d, "Wait for the current project operation before refreshing.");
        return;
    }
    if (!s || binding_conflict(s) || !*s[root]) {
        message(d, "Reconnect the correct source and check its binding in Scan.");
        return;
    }
    g_auto(GStrv) parts = g_strsplit(path, "/", -1);
    if (!*path || g_path_is_absolute(path) || g_strv_contains((const gchar *const *)parts, "") ||
        g_strv_contains((const gchar *const *)parts, ".") ||
        g_strv_contains((const gchar *const *)parts, "..")) {
        message(d,
                "Enter an indexed folder relative to the source root, without a trailing slash.");
        if (entry)
            gtk_widget_grab_focus(GTK_WIDGET(entry));
        return;
    }
    const char *verb = g_object_get_data(G_OBJECT(button), "verb");
    if (entry)
        g_object_set_data_full(G_OBJECT(p->box), "refresh-path", g_strdup(path), g_free);
    else {
        gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(button, GTK_TYPE_POPOVER)));
        show(d, scan, p->id, main_group);
    }
    request(d, NULL, changed, verb, d->project, p->id, path, NULL);
}

static void folder_buttons(struct page *p, GtkWidget *line, GtkWidget *entry)
{
    const char *verbs[] = {"incremental", "refresh"};
    const char *titles[] = {"Update folder", "Rehash folder"};
    for (guint i = 0; i < G_N_ELEMENTS(verbs); ++i) {
        GtkWidget *button = action(line, titles[i], "border", G_CALLBACK(run_folder_refresh), p);
        g_object_set_data(G_OBJECT(button), "folder", entry);
        g_object_set_data(G_OBJECT(button), "verb", (gpointer)verbs[i]);
        gtk_widget_set_tooltip_text(
            button, i ? "Read every included file in this folder tree"
                      : "Recheck the folder tree and reuse unchanged hashes where possible");
    }
}

/* A check owns a separate request serial. Loading another page of the file
 * list cannot be superseded by a periodic metadata check or vice versa. */
struct folder_watch {
    struct page query;
    GtkWidget *result, *enabled;
    guint timer;
    gboolean busy;
};

static void free_watch(gpointer data)
{
    struct folder_watch *watch = data;
    if (watch->timer) {
        g_source_remove(watch->timer);
    }
    g_free(watch->query.id);
    g_free(watch->query.path);
    g_free(watch);
}

static void checked_children(struct desk *d, struct page *p, char **lines, const char *error)
{
    struct folder_watch *watch = g_object_get_data(G_OBJECT(p->box), "folder-watch");
    watch->busy = FALSE;
    if (!gtk_widget_get_root(p->box)) {
        return;
    }
    GtkLabel *result = GTK_LABEL(watch->result);
    (void)lines;
    const struct cc_folder_check *reply = g_object_get_data(G_OBJECT(p->box), "folder-check");
    if (error || !reply) {
        gtk_check_button_set_active(GTK_CHECK_BUTTON(watch->enabled), FALSE);
        gtk_label_set_text(result, error ? error : "Could not check this folder.");
        gtk_widget_set_tooltip_text(p->box, gtk_label_get_text(result));
        gtk_widget_add_css_class(p->box, "gold");
        return;
    }
    gboolean changes = !reply->trusted || reply->added || reply->missing || reply->changed ||
                       reply->unresolved;
    g_autoptr(GDateTime) now = g_date_time_new_now_local();
    g_autofree char *when = g_date_time_format(now, "%H:%M:%S");
    g_autofree char *report = g_strdup_printf(
        "%s%" G_GUINT64_FORMAT " added    /    %" G_GUINT64_FORMAT " missing    /    %"
        G_GUINT64_FORMAT " changed\n%" G_GUINT64_FORMAT " matching attributes    /    %"
        G_GUINT64_FORMAT " unresolved\nChecked at %s",
        reply->trusted ? "" : "Source identity uncertain.\n", (guint64)reply->added,
        (guint64)reply->missing, (guint64)reply->changed, (guint64)reply->same,
        (guint64)reply->unresolved, when);
    gtk_label_set_text(result, report);
    gtk_widget_set_tooltip_text(p->box, report);
    if (changes) {
        gtk_widget_add_css_class(p->box, "gold");
    } else {
        gtk_widget_remove_css_class(p->box, "gold");
    }
    if (!watch->timer) {
        message(d, "Direct children checked. See the counts in Refresh folder.");
    }
}

static void check_children(GtkWidget *button, gpointer data)
{
    struct folder_watch *watch = data;
    struct page *p = &watch->query;
    struct desk *d = p->desk;
    GtkLabel *result = GTK_LABEL(watch->result);
    if (watch->busy || cc_catalog_read_blocked(d) || d->loading || d->restoring ||
        !d->snapshot[0]) {
        if (button && !watch->busy) {
            gtk_label_set_text(result, "Wait for the current operation to finish and try again.");
        }
        return;
    }
    char **s = lookup(d, p->id);
    if (!s || !*s[root] || binding_conflict(s)) {
        gtk_label_set_text(result, "Connect the original source to check this folder.");
        return;
    }
    watch->busy = TRUE;
    gtk_label_set_text(result, "Checking names and attributes…");
    request(d, p, checked_children, "check-folder", d->project, p->id, p->path, NULL);
}

static gboolean periodic_check(gpointer data)
{
    struct folder_watch *watch = data;
    if (!watch->query.desk->closing && gtk_widget_get_mapped(watch->query.box)) {
        check_children(NULL, watch);
    }
    return G_SOURCE_CONTINUE;
}

static void toggle_checks(GtkCheckButton *toggle, gpointer data)
{
    struct folder_watch *watch = data;
    if (watch->timer) {
        g_source_remove(watch->timer);
        watch->timer = 0;
    }
    if (gtk_check_button_get_active(toggle)) {
        watch->timer = g_timeout_add_seconds(30, periodic_check, watch);
        check_children(NULL, watch);
    }
}

void refresh_folder_controls(struct page *p, GtkWidget *parent)
{
    GtkWidget *button = put(parent, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(button), "Refresh folder");
    GtkWidget *menu = gtk_popover_new();
    GtkWidget *box = column(NULL, 8);
    gtk_widget_set_size_request(box, 340, -1);
    g_autofree char *path = g_filename_display_name(*p->path ? p->path : "/");
    GtkWidget *subject = caption(box, "mono", "%s", path);
    gtk_label_set_selectable(GTK_LABEL(subject), TRUE);
    scan_warning(box, "sub",
                 "Compare names and attributes at this level only. No file contents "
                 "are read and the catalog stays unchanged.");
    struct folder_watch *watch = g_new0(struct folder_watch, 1);
    watch->query.desk = p->desk;
    watch->query.box = button;
    watch->query.id = g_strdup(p->id);
    watch->query.path = g_strdup(p->path);
    g_object_set_data_full(G_OBJECT(button), "folder-watch", watch, free_watch);
    g_object_set_data(G_OBJECT(button), "folder-query", &watch->query);
    action(box, "Check direct children", "border", G_CALLBACK(check_children), watch);
    watch->enabled =
        put(box, gtk_check_button_new_with_label("Check every 30 seconds while visible"), NULL);
    char **s = lookup(p->desk, p->id);
    gtk_widget_set_sensitive(watch->enabled, s && *s[root] && !binding_conflict(s));
    g_signal_connect(watch->enabled, "toggled", G_CALLBACK(toggle_checks), watch);
    g_object_set_data(G_OBJECT(button), "periodic-check", watch->enabled);
    GtkWidget *result = watch->result = caption(box, "sub", "Existing exclusions apply.");
    gtk_label_set_ellipsize(GTK_LABEL(result), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(result), TRUE);
    g_object_set_data_full(G_OBJECT(p->header), "child-check-label", g_object_ref(result),
                           g_object_unref);
    if (*p->path) {
        put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
        caption(box, "small", "UPDATE THIS FOLDER AND ITS DESCENDANTS");
        scan_warning(box, "gold", "This updates the catalog in every linked project.");
        folder_buttons(p, row(box, 6), NULL);
    }
    cc_menu_content(menu, box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), menu);
}

static void replacement_review(struct page *p, GtkWidget *mount, char **s)
{
    GtkWidget *review =
        put(p->content, gtk_expander_new("Review an exceptional catalog replacement"), NULL);
    GtkWidget *box = column(NULL, 8);
    gtk_widget_add_css_class(box, "card");
    gtk_expander_set_child(GTK_EXPANDER(review), box);
    scan_warning(box, "sub",
                 "Normal refresh stops if it finds no evidence of the original source "
                 "or if at least two missing paths account for half or more of the previously "
                 "indexed file names.");
    if (!*review_root(s) || !g_path_is_absolute(review_root(s)) ||
        !g_utf8_validate(review_root(s), -1, NULL)) {
        scan_warning(box, "gold",
                     "Connect the source and bind its root before confirming a replacement.");
        return;
    }
    scan_warning(
        box, "gold",
        "A confirmed refresh replaces the catalog without history. This cannot be undone.");
    scan_warning(box, "sub",
                 "Missing entries disappear from the catalog. Original files stay untouched.");
    caption(box, "small", "VERIFY THIS BOUND ROOT    /    %s INDEXED FILES", s[n_files]);
    GtkWidget *path = caption(box, "mono", "%s", review_root(s));
    gtk_label_set_selectable(GTK_LABEL(path), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(path), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(path), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(path), PANGO_WRAP_CHAR);
    GtkWidget *confirm = input(box, "Repeat the exact bound path to confirm this source", NULL);
    GtkWidget *accept = put(box,
                            gtk_check_button_new_with_label(
                                "I verified the mounted source and expect these catalog removals."),
                            NULL);
    GtkWidget *button =
        action(box, "Replace catalog and rescan", "border", G_CALLBACK(replace_catalog), p);
    gtk_widget_set_sensitive(button, FALSE);
    g_object_set_data_full(G_OBJECT(button), "bound", g_strdup(review_root(s)), g_free);
    g_object_set_data_full(G_OBJECT(button), "root-snapshot", g_strdup(p->desk->snapshot), g_free);
    g_object_set_data(G_OBJECT(button), "mount", mount);
    g_object_set_data(G_OBJECT(button), "confirmation", confirm);
    g_object_set_data(G_OBJECT(button), "accept", accept);
    g_signal_connect_object(mount, "changed", G_CALLBACK(mount_edited), review, 0);
    g_signal_connect_object(confirm, "changed", G_CALLBACK(confirmation_changed), button, 0);
    g_signal_connect_object(accept, "toggled", G_CALLBACK(confirmation_changed), button, 0);
}

static void detail_value(GtkWidget *box, const char *title, const char *text)
{
    if (!text || !*text) {
        return;
    }
    caption(box, "small", "%s", title);
    GtkWidget *item = caption(box, "mono", "%s", text);
    gtk_label_set_selectable(GTK_LABEL(item), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(item), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_wrap(GTK_LABEL(item), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(item), PANGO_WRAP_WORD_CHAR);
}

static void cancel_removal(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    stop_directory(p);
    ++p->serial;
    gtk_widget_grab_focus(p->apply);
    gtk_widget_set_visible(p->summary, FALSE);
    clear_box(p->summary);
}

static void confirm_removal(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *proof = g_object_get_data(G_OBJECT(button), "snapshot");
    if (d->busy || d->loading || d->restoring) {
        message(d, "Wait for the current project change before removing a source.");
        return;
    }
    if (!gtk_widget_is_sensitive(button) || !gtk_widget_get_root(button) ||
        !lookup(d, p->id) || !proof || strcmp(proof, d->snapshot)) {
        message(d, "The project changed. Review source removal again.");
        return;
    }
    gtk_widget_set_sensitive(p->summary, FALSE);
    request(d, NULL, changed, "detach", d->project, p->id, NULL);
}

static void removal_reviewed(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    if (!p || !gtk_widget_get_root(p->box))
        return;
    const struct cc_removal_impact *effect = g_object_get_data(G_OBJECT(p->box), "removal-impact");
    GtkWidget *panel = p->summary;
    GtkWidget *body = g_object_get_data(G_OBJECT(panel), "impact");
    GtkWidget *confirm = g_object_get_data(G_OBJECT(panel), "confirm");
    clear_box(body);
    if (error || !effect || strcmp(effect->snapshot, d->snapshot)) {
        scan_warning(body, "gold", error ? error : "Project changed. Review source removal again.");
        return;
    }
    if (effect->blocked) {
        caption(body, "gold", "Removal blocked    /    %" G_GUINT64_FORMAT " dependent %s",
                (guint64)effect->blocked, effect->blocked == 1 ? "placement" : "placements");
        scan_warning(body, "sub", "Change the preferred original or remove each dependent "
                                  "placement in Virtual output first.");
        g_autofree char *dest = cc_display_path(effect->first);
        detail_value(body, "FIRST DEPENDENT OUTPUT", dest);
        GtkWidget *open =
            action(body, "Show in Virtual output", "link", G_CALLBACK(cc_show_placement), p);
        g_object_set_data_full(G_OBJECT(open), "output", g_strdup(effect->first), g_free);
        return;
    }
    caption(body, "mono", "Project decisions removed    %" G_GUINT64_FORMAT,
            (guint64)effect->decisions);
    caption(body, "mono", "Plan undo and redo entries cleared    %" G_GUINT64_FORMAT,
            (guint64)effect->history);
    caption(body, "mono", "Placements to review again    %" G_GUINT64_FORMAT,
            (guint64)effect->affected);
    if (effect->affected)
        scan_warning(body, "gold", "This source supplied alternate originals. Review and approve "
                                   "the plan again before copying.");
    scan_warning(body, "sub", "You can attach the catalog again. This will not restore removed "
                              "decisions or undo history.");
    g_object_set_data_full(G_OBJECT(confirm), "snapshot", g_strdup(effect->snapshot), g_free);
    gtk_widget_set_sensitive(confirm, TRUE);
}

void cc_review_removal(struct page *p)
{
    if (!p || p->type != source_details)
        return;
    struct desk *d = p->desk;
    char **s = lookup(d, p->id);
    if (!s || !p->summary || d->busy || d->loading || d->restoring || !*d->snapshot) {
        message(d, "Wait for the project to finish loading or updating, then review removal.");
        return;
    }
    GtkWidget *panel = p->summary;
    clear_box(panel);
    gtk_widget_set_visible(panel, TRUE);
    caption(panel, "strong", "Remove %s from %s?", s[label], d->name);
    detail_value(panel, "SOURCE UUID", p->id);
    g_autofree char *path = cc_display_path(s[catalog]);
    detail_value(panel, "CATALOG FILE", path);
    scan_warning(panel, "sub", "Only this project changes. Original files, the catalog, "
                               "other projects and completed archive records stay intact.");
    GtkWidget *body = column(panel, 4);
    caption(body, "sub", "Checking project decisions and planned outputs…");
    GtkWidget *bar = row(panel, 6);
    GtkWidget *cancel = action(bar, "Cancel", "primary", G_CALLBACK(cancel_removal), p);
    GtkWidget *confirm = action(bar, "Confirm removal", "border", G_CALLBACK(confirm_removal), p);
    gtk_widget_set_sensitive(confirm, FALSE);
    g_object_set_data(G_OBJECT(panel), "impact", body);
    g_object_set_data(G_OBJECT(panel), "confirm", confirm);
    cc_review_choices(bar, cancel, confirm);
    request(d, p, removal_reviewed, "impact-detach", d->project, p->id, NULL);
}

static void review_removal(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    cc_review_removal(p->type == source_details
                          ? p : show(p->desk, source_details, p->id, main_group));
}

/* A stable source identity is independent of the file inspector selection.
 * Use only project status so this tab also works with a missing catalog. */
static void source_information(struct page *p, char **s)
{
    if (!s) {
        caption(p->content, "gold", "Source unavailable. Attach its catalog to continue.");
        return;
    }
    struct desk *d = p->desk;
    gboolean missing = !g_strcmp0(s[field_count], "missing");
    gboolean stale = !g_strcmp0(s[field_count], "changed");
    gboolean conflict = binding_conflict(s);
    caption(p->header, "strong", "  Source details");
    caption(p->content, "title", "%s", s[label]);
    GtkWidget *links = row(p->content, 6);
    link_view(links, d, scan, p->id, missing ? "Locate catalog" : "Scan and manage", "link");
    if (!missing) {
        link_view(links, d, files, p->id, "Browse files", "border");
        link_view(links, d, usage, p->id, "Disk Usage", "border");
    }
    p->apply = action(links, "Remove from project…", "border", G_CALLBACK(review_removal), p);
    p->summary = column(p->content, 6);
    gtk_widget_add_css_class(p->summary, "card");
    gtk_widget_set_visible(p->summary, FALSE);
    GtkWidget *identity = column(p->content, 5);
    gtk_widget_add_css_class(identity, "card");
    caption(identity, missing || stale || conflict ? "gold" : "strong", "%s",
            missing    ? "Catalog missing"
            : conflict ? "Check the mounted volume"
            : stale    ? "Catalog changed"
            : connection_label(s));
    detail_value(identity, "SOURCE UUID", p->id);
    detail_value(identity, "COMMENT", s[note]);
    detail_value(identity, "CATALOG FILE", s[catalog]);
    if (missing) {
        scan_warning(identity, "gold",
                     "Locate the catalog with this UUID to recover the inventory.");
        return;
    }
    guint fields_count = g_strv_length(s);
    if (fields_count > overlapping_root)
        scan_warning(identity, "gold", s[overlapping_root]);
    if (fields_count > original_root) {
        detail_value(identity, "ORIGINAL ROOT", s[original_root]);
    }
    detail_value(identity, "CONNECTED ROOT", s[root]);
    if (fields_count > bound_path) {
        if (g_strcmp0(s[bound_path], s[root])) {
            detail_value(identity, "SAVED BINDING", s[bound_path]);
        }
        detail_value(identity, "SAVED VOLUME", s[expected_volume]);
        if (fields_count > observed_birth) {
            detail_value(identity, "SAVED ROOT CREATION TIME (UNIX NS)",
                         strcmp(s[saved_birth], "0") ? s[saved_birth] : "Unavailable");
            detail_value(identity, "OBSERVED ROOT CREATION TIME (UNIX NS)",
                         strcmp(s[observed_birth], "0") ? s[observed_birth] : "Unavailable");
        }
        if (conflict || g_strcmp0(s[observed_volume], s[expected_volume])) {
            detail_value(identity, "MOUNTED VOLUME", s[observed_volume]);
        }
    }
    GtkWidget *summary = column(p->content, 5);
    gtk_widget_add_css_class(summary, "card");
    caption(summary, "strong", "Catalog inventory");
    if (fields_count > scan_timestamp) {
        gint64 timestamp = g_ascii_strtoll(s[scan_timestamp], NULL, 10);
        g_autoptr(GDateTime) scanned =
            timestamp > 0 ? g_date_time_new_from_unix_local(timestamp) : NULL;
        if (scanned) {
            g_autofree char *when = g_date_time_format(scanned, "%Y-%m-%d %H:%M %Z");
            caption(summary, "sub", "Last full scan    %s", when);
        } else {
            scan_warning(summary, "gold", "Run a full-source scan to cover the current scope.");
        }
    }
    caption(summary, "mono", "%s files    /    %s folders", s[n_files], s[n_dirs]);
    caption(summary, "mono", "%s content groups", s[groups]);
    g_autofree char *all = size_text(s[logical]);
    g_autofree char *unique = size_text(s[distinct]);
    g_autofree char *db = size_text(s[catalog_size]);
    caption(summary, "mono", "Logical size    %s", all);
    caption(summary, "mono", "Verified distinct content    %s", unique);
    caption(summary, "mono", "Catalog size    %s", db);
    gboolean unresolved = strcmp(s[pending], "0") != 0;
    gboolean partial = fields_count > partial_metadata && strcmp(s[partial_metadata], "0");
    if (unresolved)
        caption(summary, "gold", "%s unverified files", s[pending]);
    if (partial)
        caption(summary, "gold", "%s incomplete metadata records", s[partial_metadata]);
    if (unresolved || partial)
        link_view(summary, d, scan, p->id,
                  partial ? "Review scan issues" : "Review unverified paths", "link");
}

static void clear_binding_review(GtkEditable *entry, gpointer data)
{
    (void)entry;
    GtkWidget *button = data;
    gtk_button_set_label(GTK_BUTTON(button), "Locate source");
    g_object_set_data(G_OBJECT(button), "token", NULL);
    g_object_set_data(G_OBJECT(button), "requested", NULL);
    clear_box(g_object_get_data(G_OBJECT(button), "evidence"));
}

static void binding_checked(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    if (!p)
        return;
    GtkWidget *button = g_object_get_data(G_OBJECT(p->box), "locate-source");
    if (!button || g_strcmp0(value(button, "mount"), g_object_get_data(G_OBJECT(button), "requested")))
        return;
    GtkWidget *box = g_object_get_data(G_OBJECT(button), "evidence");
    clear_box(box);
    const struct cc_binding_report *report = d->binding_reply;
    if (error || !report) {
        scan_warning(box, "gold", error ? error : "Check the folder and try again.");
        return;
    }
    const struct cc_root_hint *saved = &report->saved, *live = &report->live;
    caption(box, "mono", "Expected volume    %s", *saved->volume ? saved->volume : "Unknown");
    caption(box, "mono", "Selected volume    %s", *live->volume ? live->volume : "Unknown");
    const char *birth = !saved->birth_ns || !live->birth_ns ? "Unavailable"
                       : saved->birth_ns != live->birth_ns ? "Different"
                       : saved->birth_ns % 1000000000      ? "Matches"
                                                          : "Insufficient precision";
    caption(box, "sub", "Root creation time    %s", birth);
    if (report->evidence == CC_ROOT_CONFLICT)
        scan_warning(box, "gold", "Conflicting evidence. Binding saves this path only. Live reads "
                                  "remain blocked until you reconnect the original or explicitly "
                                  "replace the catalog.");
    else if (report->evidence == CC_ROOT_UNKNOWN)
        scan_warning(box, "gold", "Identity uncertain. Check the physical source before binding. "
                                  "Copying and refresh require separate checks.");
    else
        scan_warning(box, "mint", "Available evidence matches. An exact clone can look identical.");
    g_object_set_data_full(G_OBJECT(button), "token", g_strdup(report->token), g_free);
    gtk_button_set_label(GTK_BUTTON(button), "Confirm binding");
}

static void locate_source(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = value(button, "mount");
    GtkWidget *box = g_object_get_data(G_OBJECT(button), "evidence");
    const char *token = g_object_get_data(G_OBJECT(button), "token");
    if (d->busy || d->loading)
        return;
    if (token) {
        request(d, NULL, changed, "bind", d->project, p->id, path, token, NULL);
        return;
    }
    clear_box(box);
    if (!g_path_is_absolute(path)) {
        scan_warning(box, "gold", "Choose an absolute path to the mounted source folder.");
        return;
    }
    g_object_set_data_full(G_OBJECT(button), "requested", g_strdup(path), g_free);
    scan_warning(box, "sub", "Checking the selected folder…");
    request(d, p, binding_checked, "check-binding", d->project, p->id, path, NULL);
}

void cc_source_mount_changed(struct page *p)
{
    char **s = lookup(p->desk, p->id);
    GtkWidget *button = g_object_get_data(G_OBJECT(p->box), "locate-source");
    if (!button || !s || g_strv_length(s) <= bound_path)
        return;
    clear_binding_review(NULL, button);
    GtkWidget *notice = g_object_get_data(G_OBJECT(button), "connection");
    clear_box(notice);
    caption(notice, "strong", "Source    /    %s", connection_label(s));
    if (binding_conflict(s))
        scan_warning(notice, "gold", "Different volume or root at the saved path. Live reads and "
                                     "automatic updates are paused for this source. Reconnect the "
                                     "original or review an exceptional catalog replacement below.");
    else if (!strcmp(s[binding_state], "uncertain"))
        scan_warning(notice, "gold", "Identity uncertain. Check the mounted folder. Content "
                                     "evidence is required before replacing previous records.");
    else if (!strcmp(s[binding_state], "ambiguous"))
        scan_warning(notice, "gold", "No unique safe match. Locate the intended source explicitly.");
    else if (!strcmp(s[binding_state], "inaccessible"))
        scan_warning(notice, "gold", "Check read and directory access, then locate the source.");
    else if (!strcmp(s[binding_state], "missing"))
        scan_warning(notice, "gold", "The saved path is missing. Mount the disk or choose a root.");
    else if (!strcmp(s[binding_state], "reconnected"))
        scan_warning(notice, "mint", "A unique mounted folder matches both the saved volume UUID "
                                     "and root creation time. Confirm binding to save its new path.");
    caption(notice, "mono", "Saved volume    %s",
            *s[expected_volume] ? s[expected_volume] : "UUID unavailable");
    if (binding_conflict(s) || strcmp(s[expected_volume], s[observed_volume]))
        caption(notice, "sub", "Mounted volume    %s",
                *s[observed_volume] ? s[observed_volume] : "UUID unavailable");
    const char *prior = g_object_get_data(G_OBJECT(button), "initial");
    const char *now = *s[root] ? s[root] : s[bound_path];
    if (!prior || !g_strcmp0(prior, value(button, "mount")))
        gtk_editable_set_text(g_object_get_data(G_OBJECT(button), "mount"), now);
    g_object_set_data_full(G_OBJECT(button), "initial", g_strdup(now), g_free);
}

void edit_source(struct page *p)
{
    cc_panel_scroll(p->scroller);
    g_object_set_data(G_OBJECT(p->box), "mounted-folder", NULL);
    g_object_set_data(G_OBJECT(p->box), "locate-source", NULL);
    if (p->type == source_details) {
        source_information(p, lookup(p->desk, p->id));
        return;
    }
    GtkWidget *box = p->content;
    struct desk *d = p->desk;
    if (p->type == scan) {
        if (!*p->id || *p->id == '~') {
            caption(p->header, "strong", "  Scan    /    New source");
            job_controls(p);
            char **args = cc_running_scan(p);
            const char *failure = g_object_get_data(G_OBJECT(p->box), "scan-failure");
            if (failure) {
                scan_warning(box, "gold", failure);
                GKeyFile *record = g_object_get_data(G_OBJECT(p->box), "scan-setup");
                if (record)
                    cc_review_attempt(d, box, record);
                link_view(box, d, jobs, NULL, "Review this attempt in Activity", "link");
            } else if (args) {
                caption(box, "title", "%s", args[5]);
                caption(box, "mono", "Root    %s", args[4]);
                caption(box, "mono", "Catalog    %s", args[3]);
                caption(box, "sub", "%u excluded paths", g_strv_length(args + 7));
                caption(box, "sub", "Analysis becomes available after catalog verification.");
                caption(box, "sub", "Close this tab to continue in the background. "
                                    "Reopen the scan from Sources or Copy jobs.");
            } else {
                caption(box, "sub", "No new scan running.");
            }
            link_view(box, d, add_source, NULL, "Add another source", "link");
            return;
        }
        char **s = lookup(d, p->id);
        g_autofree char *db = size_text(s[catalog_size]);
        caption(p->header, "strong", "  %s    /    Scan", s[label]);
        job_controls(p);
        caption(box, "title", "%s", s[label]);
        if (s[field_count] && !strcmp(s[field_count], "changed"))
            scan_warning(box, "gold",
                         "Catalog changed. Refresh the entire source before updating a folder. "
                         "Approved names, metadata and source paths remain fixed. "
                         "Review unavailable files in Virtual output.");
        GtkWidget *edit = row(box, 6);
        GtkWidget *new_name = input(edit, "Readable name", s[label]);
        GtkWidget *new_note = input(edit, "Comment", s[note]);
        GtkWidget *apply = command(edit, p, "Update details", "describe", NULL);
        g_object_set_data(G_OBJECT(apply), "name", new_name);
        g_object_set_data(G_OBJECT(apply), "comment", new_note);
        caption(box, "mono", "Source    %s", p->id);
        GtkWidget *catalog_path =
            location(box, "CATALOG FILE", s[catalog], GTK_FILE_CHOOSER_ACTION_OPEN);
        GtkWidget *options = row(box, 6);
        command(options, p, "Locate catalog", "locate", catalog_path);
        action(options, "Remove from project…", "border", G_CALLBACK(review_removal), p);
        if (s[field_count] && !strcmp(s[field_count], "missing")) {
            caption(box, "gold", "Catalog missing. Locate the file for this source UUID.");
            return;
        }
        GtkWidget *verify = command(options, p, "Verify database", "verify", NULL);
        g_object_set_data(G_OBJECT(verify), "palette-verify", GINT_TO_POINTER(1));
        scan_warning(box, "sub", "Refreshing, editing details and changing exclusions update "
                                 "the shared catalog in every linked project.");
        catalog_move_form(p, box);
        GtkWidget *metadata = row(box, 20);
        caption(metadata, "mono", "Catalog    %s", db);
        if (s[field_count] && s[field_count + 1]) {
            gint64 timestamp = g_ascii_strtoll(s[field_count + 1], NULL, 10);
            g_autoptr(GDateTime) scanned =
                timestamp > 0 ? g_date_time_new_from_unix_local(timestamp) : NULL;
            if (scanned) {
                g_autofree char *when = g_date_time_format(scanned, "%Y-%m-%d %H:%M %Z");
                caption(metadata, "sub", "Last full scan    %s", when);
            } else {
                scan_warning(box, "gold",
                             "Scan required. Run Incremental or Refresh for the entire source to "
                             "include paths from removed rules.");
            }
        }
        caption(box, "mint", "%s files    /    %s folders    /    %s distinct files", s[n_files],
                s[n_dirs], s[groups]);
        guint64 unverified = g_ascii_strtoull(s[pending], NULL, 10);
        guint64 regular = g_ascii_strtoull(s[n_files], NULL, 10);
        caption(box, "sub", "Stored traversal    /    %s",
                !strcmp(s[scan_timestamp], "0") ? "Full scan required" : "Complete at publication");
        caption(box, unverified ? "gold" : "mint",
                "File contents    /    %" G_GUINT64_FORMAT " verified    /    %s unverified",
                regular - MIN(regular, unverified), s[pending]);
        if (g_strv_length(s) > partial_metadata) {
            caption(box, strcmp(s[partial_metadata], "0") ? "gold" : "sub",
                    "Metadata coverage    /    %s incomplete records", s[partial_metadata]);
        }
        p->table = column(box, 4);
        GtkWidget *notice = column(box, 4);
        GtkWidget *mount =
            location(box, "MOUNTED ROOT", review_root(s), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        g_object_set_data(G_OBJECT(p->box), "mounted-folder", mount);
        GtkWidget *evidence = column(box, 4);
        GtkWidget *line = row(box, 5);
        GtkWidget *locate = action(line, "Locate source", "border", G_CALLBACK(locate_source), p);
        g_object_set_data(G_OBJECT(locate), "mount", mount);
        g_object_set_data(G_OBJECT(locate), "connection", notice);
        g_object_set_data(G_OBJECT(locate), "evidence", evidence);
        g_object_set_data(G_OBJECT(p->box), "locate-source", locate);
        g_signal_connect_object(mount, "changed", G_CALLBACK(clear_binding_review), locate, 0);
        cc_source_mount_changed(p);
        command(line, p, "Disconnect", "unbind", NULL);
        GtkWidget *full = command(line, p, "Refresh and rehash all", "refresh", NULL);
        GtkWidget *quick = command(line, p, "Incremental scan", "incremental", NULL);
        g_object_set_data(G_OBJECT(full), "palette-fullscan", GINT_TO_POINTER(1));
        g_object_set_data(G_OBJECT(quick), "palette-scan", GINT_TO_POINTER(1));
        link_view(line, d, files, p->id, "Browse files", "link");
        replacement_review(p, mount, s);
        caption(box, "small", "REFRESH ONE FOLDER    /    Updates every linked project");
        line = row(box, 6);
        GtkWidget *folder = input(line, "Indexed folder relative to the root",
                                  g_object_get_data(G_OBJECT(p->box), "refresh-path"));
        folder_buttons(p, line, folder);
        caption(box, "small", "EXCLUDE LATER    /    Removes matching catalog entries only");
        line = row(box, 6);
        p->entry = input(line, "Relative path or subtree", NULL);
        g_object_set_data(G_OBJECT(p->entry), "palette-exclude", GINT_TO_POINTER(1));
        action(line, "Use selected path", "border", G_CALLBACK(use_selected_path), p);
        p->apply = action(line, "Review exclusion", "border", G_CALLBACK(review_exclusion), p);
        gtk_widget_set_sensitive(p->apply, FALSE);
        p->summary = column(box, 4);
        g_signal_connect(p->entry, "changed", G_CALLBACK(exclusion_edited), p);
        request(d, p, review_details, "exclusions", d->project, p->id, NULL);
        return;
    }
    caption(p->header, "strong", "  Sources    /    Add source");
    caption(box, "title", "Index a mounted folder");
    const char *initial = g_object_get_data(G_OBJECT(d->home), "--source");
    GtkWidget *folder =
        location(box, "MOUNTED ROOT", initial, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    g_object_set_data(G_OBJECT(p->box), "mounted-folder", folder);
    g_autofree char *initial_name = initial ? g_path_get_basename(initial) : NULL;
    GtkWidget *name = input(box, "Readable name", initial_name);
    GtkWidget *comment = input(box, "Comment", NULL);
    g_autofree char *id = g_uuid_string_random();
    g_autofree char *filename = g_strconcat(id, ".cci", NULL);
    g_autofree char *dir = g_path_get_dirname(d->project);
    g_autofree char *default_file = g_build_filename(dir, filename, NULL);
    GtkWidget *file = location(box, "CATALOG FILE", default_file, GTK_FILE_CHOOSER_ACTION_SAVE);
    GtkWidget *scope = column(box, 5);
    gtk_widget_add_css_class(scope, "card");
    struct scan_rules *rules = g_new0(struct scan_rules, 1);
    g_object_set_data_full(G_OBJECT(scope), "rules", rules, free_rules);
    rules->folder = folder;
    rules->paths = g_ptr_array_new_with_free_func(g_free);
    rules->effective = g_ptr_array_new();
    caption(scope, "small", "EXCLUSIONS    /    OPTIONAL");
    GtkWidget *line = row(scope, 6);
    rules->draft = input(line, "File or folder inside the source", NULL);
    GtkWidget *browse = action(line, "Browse paths…", "border", G_CALLBACK(browse_rule), rules);
    cc_button_icon(browse, "folder-open-symbolic");
    GtkWidget *add = action(line, "Add", "border", G_CALLBACK(add_rule), rules);
    cc_button_icon(add, "list-add-symbolic");
    cc_control_name(add, "Add exclusion    Enter");
    g_signal_connect_object(rules->draft, "activate", G_CALLBACK(next_field), add, 0);
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(make_rule_row), rules);
    g_signal_connect(factory, "bind", G_CALLBACK(bind_rule_row), NULL);
    rules->list = gtk_list_view_new(NULL, factory);
    gtk_widget_add_css_class(rules->list, "path-list");
    cc_control_name(rules->list, "Excluded paths");
    rules->frame = cc_file_scroll(scroll(scope, rules->list));
    gtk_widget_set_vexpand(rules->frame, FALSE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(rules->frame), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(rules->frame), 190);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(rules->frame), TRUE);
    rules->summary = caption(scope, "sub", "%s", "");
    rules->status = caption(scope, "gold", "%s", "");
    gtk_label_set_wrap(GTK_LABEL(rules->status), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(rules->status), PANGO_ELLIPSIZE_NONE);
    rules->clear = action(scope, "Clear exclusions", "border", G_CALLBACK(clear_rules), rules);
    GtkWidget *controls = row(box, 6);
    GtkWidget *start = rules->start =
        stretch(action(controls, "Scan entire source", "primary", G_CALLBACK(start_scan), p));
    GtkWidget *resume =
        action(controls, "Resume interrupted scan", "border", G_CALLBACK(start_scan), p);
    g_object_set_data(G_OBJECT(resume), "resume", GINT_TO_POINTER(1));
    g_object_bind_property(start, "sensitive", resume, "sensitive", G_BINDING_SYNC_CREATE);
    scan_warning(box, "sub",
                 "Resume checks the same catalog location, source and exclusions, then reuses "
                 "unchanged files. A new scan reads everything and replaces its checkpoint.");
    GtkWidget *buttons[] = {start, resume};
    for (guint i = 0; i < G_N_ELEMENTS(buttons); ++i) {
        g_object_set_data(G_OBJECT(buttons[i]), "root", folder);
        g_object_set_data(G_OBJECT(buttons[i]), "catalog", file);
        g_object_set_data(G_OBJECT(buttons[i]), "name", name);
        g_object_set_data(G_OBJECT(buttons[i]), "comment", comment);
        g_object_set_data(G_OBJECT(buttons[i]), "rules", rules);
        g_object_set_data(G_OBJECT(buttons[i]), "status", rules->status);
        g_object_set_data(G_OBJECT(buttons[i]), "exclusion", rules->draft);
    }
    GKeyFile *record = g_object_get_data(G_OBJECT(p->box), "attempt");
    if (record) {
        GtkWidget *entries[] = {folder, file, name, comment};
        const char *names[] = {"folder", "catalog", "name", "comment"};
        for (guint i = 0; i < G_N_ELEMENTS(names); ++i) {
            g_autofree char *text = g_key_file_get_string(record, "attempt", names[i], NULL);
            if (text)
                gtk_editable_set_text(GTK_EDITABLE(entries[i]), text);
        }
        restore_rules(rules, record);
        scan_warning(box, "gold", "Earlier setup. Check the source, catalog and exclusions. "
                                  "Resume the interrupted scan or open the catalog below if it "
                                  "was already created.");
    }
    g_signal_connect(folder, "changed", G_CALLBACK(source_edited), rules);
    g_signal_connect(rules->draft, "changed", G_CALLBACK(source_edited), rules);
    show_rules(rules);
    put(box, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), NULL);
    GtkWidget *saved =
        location(box, "OR ATTACH AN EXISTING CATALOG", NULL, GTK_FILE_CHOOSER_ACTION_OPEN);
    command(box, p, "Open catalog without scanning", "attach", saved);
}
