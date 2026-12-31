#include "ui.h"

#if defined(G_OS_WIN32) || defined(CC_READER_GUI_TEST)
#ifdef G_OS_WIN32
#include <windows.h>
#endif

/* Catalog paths are opaque reader arguments. Keep their wire representation
 * intact so non-UTF-8 POSIX names survive a round trip through GTK. */
enum reader_op {
    reader_info, reader_list, reader_show, reader_locations, reader_verify,
    reader_find, reader_repeats, reader_sources, reader_decisions
};

struct catalog_view {
    GtkWidget *body, *entry, *controls, *summary, *table, *properties;
    GtkWidget *status, *spinner, *cancel, *term;
    char *reader, *file, *token, *directory, *item, *pattern;
    guint64 offset;
    enum reader_op op;
    GSubprocess *child;
    gboolean stopped, project;
};

static char *reader_executable(void)
{
#ifdef G_OS_WIN32
    gunichar2 path[32768];
    DWORD length = GetModuleFileNameW(NULL, (WCHAR *)path, G_N_ELEMENTS(path));
    if (!length || length >= G_N_ELEMENTS(path))
        return NULL;
    g_autofree char *exe = g_utf16_to_utf8(path, length, NULL, NULL, NULL);
    if (!exe)
        return NULL;
    g_autofree char *base = g_path_get_dirname(exe);
    return g_build_filename(base, "ccurate-reader.exe", NULL);
#else
    /* Run the same GTK callbacks with the POSIX build of the reader. */
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    g_autofree char *base = g_path_get_dirname(exe);
    return g_build_filename(base, "ccurate-reader", NULL);
#endif
}

static void free_catalog_view(gpointer data)
{
    struct catalog_view *v = data;
    if (v->child)
        g_subprocess_force_exit(v->child);
    g_clear_object(&v->child);
    g_free(v->reader);
    g_free(v->file);
    g_free(v->token);
    g_free(v->directory);
    g_free(v->item);
    g_free(v->pattern);
    g_free(v);
}

static void read_catalog(struct catalog_view *v, enum reader_op op);

static void cancel_reader(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    if (v->child) {
        v->stopped = TRUE;
        gtk_widget_set_sensitive(button, FALSE);
        g_subprocess_force_exit(v->child);
    }
}

static void reset_catalog(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct catalog_view *v = data;
    if (v->child)
        cancel_reader(v->cancel, v);
    g_clear_pointer(&v->token, g_free);
    clear_box(v->summary);
    clear_box(v->table);
    clear_box(v->properties);
    clear_box(v->controls);
    v->term = NULL;
    gtk_widget_set_sensitive(v->controls, FALSE);
    gtk_label_set_text(GTK_LABEL(v->status), "Open a project or source catalog to begin.");
}

static void reader_clicked(GtkWidget *button, gpointer data)
{
    struct catalog_view *v = data;
    if (v->child)
        return;
    enum reader_op op = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "operation"));
    const char *path = g_object_get_data(G_OBJECT(button), "argument");
    if (op == reader_info) {
        const char *name = gtk_editable_get_text(GTK_EDITABLE(v->entry));
        reset_catalog(NULL, v);
        v->project = g_object_get_data(G_OBJECT(button), "project") != NULL;
        if (!g_path_is_absolute(name)) {
            gtk_label_set_text(GTK_LABEL(v->status), "Choose a file with an absolute path.");
            return;
        }
        replace(&v->file, name);
        replace(&v->directory, ".");
        v->offset = 0;
    } else if (op == reader_show)
        replace(&v->item, path);
    else if (op == reader_list || op == reader_locations || op == reader_sources ||
             op == reader_decisions || op == reader_find || op == reader_repeats) {
        if (op == reader_list)
            replace(&v->directory, path);
        guint64 *offset = g_object_get_data(G_OBJECT(button), "offset");
        if (op == reader_find && !offset) {
            const char *term = gtk_editable_get_text(GTK_EDITABLE(v->term));
            if (!*term) {
                gtk_label_set_text(GTK_LABEL(v->status), "Type part of a path to find.");
                return;
            }
            replace(&v->pattern, term);
        }
        v->offset = offset ? *offset : 0;
    }
    read_catalog(v, op);
}

static GtkWidget *reader_button(struct catalog_view *v, GtkWidget *box, const char *name,
                                enum reader_op op, const char *arg)
{
    GtkWidget *b =
        action(box, name, op == reader_info ? "primary" : "link", G_CALLBACK(reader_clicked), v);
    g_object_set_data(G_OBJECT(b), "operation", GINT_TO_POINTER(op));
    g_object_set_data_full(G_OBJECT(b), "argument", g_strdup(arg), g_free);
    return b;
}

static void page_button(struct catalog_view *v, GtkWidget *box, const char *title, guint64 start)
{
    GtkWidget *b = reader_button(v, box, title, v->op, v->directory);
    guint64 *offset = g_new(guint64, 1);
    *offset = start;
    g_object_set_data_full(G_OBJECT(b), "offset", offset, g_free);
}

static void property(GtkWidget *box, const char *key, const char *value)
{
    GtkWidget *line = row(box, 12);
    caption(line, "small", "%s", key);
    g_autofree char *display = cc_display_path(value);
    GtkWidget *text = stretch(caption(line, "mono", "%s", display));
    gtk_label_set_max_width_chars(GTK_LABEL(text), 46);
    gtk_label_set_selectable(GTK_LABEL(text), TRUE);
}

static void show_summary(struct catalog_view *v, char **lines)
{
    GtkWidget *box = v->summary;
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 2);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "publication"))
            replace(&v->token, entry[1]);
        if (!strcmp(entry[0], "label")) {
            g_autofree char *display = cc_display_path(entry[1]);
            caption(box, "title", "%s", display);
        } else if (!strcmp(entry[0], "logical_bytes") || !strcmp(entry[0], "distinct_bytes") ||
                   !strcmp(entry[0], "planned_bytes")) {
            g_autofree char *size = size_text(entry[1]);
            property(box, v->project ? "PLANNED" :
                     !strcmp(entry[0], "logical_bytes") ? "LOGICAL" : "DISTINCT", size);
        } else
            property(box, entry[0], entry[1]);
    }
}

static void show_file(struct catalog_view *v, char **lines)
{
    GtkWidget *box = v->properties;
    clear_box(box);
    if (v->project) {
        caption(box, "strong", "Planned placement");
        for (guint i = 0; lines[i]; ++i) {
            g_auto(GStrv) part = fields(lines[i], 2);
            if (!part)
                continue;
            property(box, part[0], part[1]);
            if (!strcmp(part[0], "recorded_origins") && strcmp(part[1], "0"))
                reader_button(v, box, "Recorded originals", reader_locations, NULL);
        }
        caption(box, "sub", "Saved project data only. Current source and archive contents are unknown.");
        return;
    }
    g_auto(GStrv) f = lines[0] ? fields(lines[0], 9) : NULL;
    if (!f)
        return;
    caption(box, "strong", "Recorded details");
    property(box, "Path", f[1]);
    property(box, "Reader path", v->item);
    property(box, "Kind", f[0]);
    property(box, "Bytes", f[2]);
    property(box, "Mode", f[5]);
    property(box, "UID", f[6]);
    property(box, "GID", f[7]);
    property(box, "Modified (ns)", f[8]);
    if (atoi(f[3])) {
        property(box, "SHA-512", f[4]);
        reader_button(v, box, "Known locations", reader_locations, NULL);
    } else if (!strcmp(f[0], "file"))
        caption(box, "gold", "Content unverified");
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 2);
        if (!entry)
            continue;
        if (!strcmp(entry[0], "metadata_hex")) {
            caption(box, "sub", "%zu bytes of recorded attributes", strlen(entry[1]) / 2);
            continue;
        }
        property(box, entry[0],
                 !strcmp(entry[0], "btime_ns") && !strcmp(entry[1], "0") ? "Unknown" : entry[1]);
    }
}

static void show_project_rows(struct catalog_view *v, char **lines)
{
    GtkWidget *box = v->table;
    if (v->op == reader_sources) {
        clear_box(v->properties);
        caption(v->properties, "strong", "Reading these totals");
        caption(v->properties, "sub", "Selected counts preferred placements in the saved plan.");
        caption(v->properties, "sub", "Represented counts each payload once per source with "
                "recorded origins. Sole counts bytes recorded on only one source.");
        caption(v->properties, "gold", "These totals cannot establish current availability "
                "or eligibility to supply a copy.");
    } else if (v->op == reader_decisions) {
        clear_box(v->properties);
        caption(v->properties, "sub", "Path decisions belong to one source. Content labels "
                "refer to a SHA-512 and byte count.");
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 5);
        if (!f)
            continue;
        GtkWidget *item = column(box, 4);
        gtk_widget_add_css_class(item, "pad");
        if (v->op == reader_sources && g_strv_length(f) >= 10) {
            property(item, "Source", *f[2] ? f[2] : f[1]);
            property(item, "ID", f[1]);
            property(item, "Catalog", f[4]);
            property(item, "Publication", f[3]);
            property(item, "Selected", f[5]);
            g_autofree char *chosen = size_text(f[6]);
            g_autofree char *represented = size_text(f[8]);
            g_autofree char *sole = size_text(f[9]);
            property(item, "Planned", chosen);
            property(item, "Original paths", f[7]);
            property(item, "Represented", represented);
            property(item, "Sole", sole);
        } else if (v->op == reader_decisions) {
            property(item, "Decision", f[0]);
            if (*f[3])
                property(item, "Label", f[3]);
            if (!strcmp(f[1], "content")) {
                property(item, "SHA-512", f[2]);
                property(item, "Bytes", f[4]);
            } else {
                property(item, "Source", f[1]);
                property(item, "Path", f[2]);
            }
        } else if (v->op == reader_locations && g_strv_length(f) >= 9) {
            property(item, "Role", f[0]);
            property(item, "Source", f[2]);
            property(item, "ID", f[1]);
            property(item, "Original", f[3]);
            property(item, "Publication", f[4]);
            property(item, "Mode", f[5]);
            property(item, "UID", f[6]);
            property(item, "GID", f[7]);
            property(item, "Modified (ns)", f[8]);
        }
    }
}

static void show_page(struct catalog_view *v, char **lines)
{
    GtkWidget *box = v->table;
    clear_box(box);
    g_auto(GStrv) h = lines[0] ? fields(lines[0], 3) : NULL;
    if (!h || strcmp(h[0], "page"))
        return;
    guint64 count = g_ascii_strtoull(h[1], NULL, 10);
    gboolean locations = v->op == reader_locations;
    gboolean filtered = v->op == reader_find || v->op == reader_repeats;
    if (filtered) {
        clear_box(v->properties);
        caption(box, "strong", "%s", v->op == reader_find ? v->pattern : "Repeated files");
        caption(v->properties, "sub", v->project
                ? "Select an output to inspect its origins at approval."
                : "Select a file, then choose Known locations to inspect matching names.");
    } else if (v->op == reader_sources)
        caption(box, "strong", "Source contributions");
    else if (v->op == reader_decisions)
        caption(box, "strong", "Saved decisions");
    else if (locations)
        caption(box, "strong", "Recorded locations    /    %s", v->item);
    else {
        g_auto(GStrv) folder = fields(v->directory, 1);
        g_autofree char *name = cc_display_path(folder[0]);
        caption(box, "strong", "%s", !strcmp(v->directory, ".")
                ? (v->project ? "Virtual output" : "Catalog root") : name);
        clear_box(v->properties);
        caption(v->properties, "sub", "Select an entry to inspect its recorded details.");
    }
    GtkWidget *nav = row(box, 8);
    if (v->op != reader_list)
        reader_button(v, nav, "Back to folder", reader_list, v->directory);
    else if (strcmp(v->directory, ".")) {
        g_autofree char *parent = g_strdup(v->directory);
        char *slash = strrchr(parent, '/');
        if (slash)
            *slash = 0;
        reader_button(v, nav, "Up", reader_list, slash ? parent : ".");
    }
    stretch(caption(nav, "sub", "%s entries    /    Page %" G_GUINT64_FORMAT, h[1],
                    v->offset / 100 + 1));
    if (v->offset)
        page_button(v, nav, "Previous", v->offset - MIN(v->offset, 100));
    if (v->offset < count && count - v->offset > 100)
        page_button(v, nav, "Next", v->offset + 100);
    if (v->project && v->op != reader_list && !filtered) {
        show_project_rows(v, lines);
        return;
    }
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], v->project ? 5 : 9);
        if (!entry)
            continue;
        g_auto(GStrv) raw = g_strsplit(lines[i], "\t", 3);
        gboolean directory = !strcmp(entry[0], "dir");
        const char *leaf = strrchr(entry[1], '/');
        const char *name = !locations && !filtered && leaf ? leaf + 1 : entry[1];
        if (!g_utf8_validate(name, -1, NULL) || strpbrk(name, "\r\n\t"))
            name = raw[1];
        GtkWidget *line = row(box, 6);
        if (directory)
            reader_button(v, line, "Open folder", reader_list, raw[1]);
        gboolean implicit = v->project && !strcmp(entry[4], "implicit");
        stretch(reader_button(v, line, name, implicit ? reader_list : reader_show, raw[1]));
        caption(line, "sub", "%s", entry[0]);
        if (v->project) {
            g_autofree char *bytes = size_text(entry[2]);
            caption(line, "sub", "%s    /    %s %s", bytes, entry[3],
                    filtered ? "recorded origins" : "planned");
            if (filtered && entry[5] && strcmp(entry[5], entry[1]))
                property(box, "Original", entry[5]);
        } else if (!strcmp(entry[0], "file")) {
            g_autofree char *bytes = size_text(entry[2]);
            if (v->op == reader_repeats && entry[9])
                caption(line, "sub", "%s    /    %s occurrences", bytes, entry[9]);
            else
                caption(line, atoi(entry[3]) ? "mint" : "gold", "%s    /    %s", bytes,
                        atoi(entry[3]) ? "Hashed" : "Unverified");
        }
    }
}

static void reader_complete(GObject *source, GAsyncResult *result, gpointer data)
{
    GWeakRef *ref = data;
    g_autoptr(GObject) home = g_weak_ref_get(ref);
    g_weak_ref_clear(ref);
    g_free(ref);
    g_autoptr(GError) error = NULL;
    g_autofree char *response = NULL, *diagnostic_text = NULL;
    GSubprocess *child = G_SUBPROCESS(source);
    gboolean ok =
        g_subprocess_communicate_utf8_finish(child, result, &response, &diagnostic_text, &error);
    struct catalog_view *v = home ? g_object_get_data(home, "catalog-view") : NULL;
    if (!v || child != v->child)
        return;
    g_clear_object(&v->child);
    gtk_spinner_stop(GTK_SPINNER(v->spinner));
    gtk_widget_set_sensitive(v->body, TRUE);
    gtk_widget_set_sensitive(v->cancel, FALSE);
    if (!ok || v->stopped || !g_subprocess_get_successful(child)) {
        const char *failure = v->stopped                            ? "Cancelled"
                              : error                               ? error->message
                              : diagnostic_text && *diagnostic_text ? diagnostic_text
                                                                    : "Reader failed";
        gtk_label_set_text(GTK_LABEL(v->status), failure);
        return;
    }
    g_auto(GStrv) lines = g_strsplit(response, "\n", -1);
    for (guint i = 0; lines[i]; ++i) {
        size_t n = strlen(lines[i]);
        if (n && lines[i][n - 1] == '\r')
            lines[i][n - 1] = 0;
    }
    if (v->op == reader_info) {
        show_summary(v, lines);
        if (!v->token || !*v->token) {
            gtk_label_set_text(GTK_LABEL(v->status), "This file did not supply a publication.");
            return;
        }
        GtkWidget *nav = row(v->controls, 6);
        reader_button(v, nav, v->project ? "Virtual output" : "Root", reader_list, ".");
        reader_button(v, nav, v->project ? "Verify project" : "Verify catalog",
                      reader_verify, NULL);
        if (v->project) {
            reader_button(v, nav, "Source contributions", reader_sources, NULL);
            reader_button(v, nav, "Decisions", reader_decisions, NULL);
        }
        GtkWidget *filter = row(v->controls, 8);
        v->term = input(filter, "Part of a path, case sensitive", "");
        GtkWidget *find = reader_button(v, filter, "Find paths", reader_find, NULL);
        reader_button(v, filter, "Repeated files", reader_repeats, NULL);
        g_signal_connect_swapped(v->term, "activate", G_CALLBACK(gtk_widget_activate), find);
        gtk_widget_set_sensitive(v->controls, TRUE);
        read_catalog(v, reader_list);
        return;
    }
    if (v->op == reader_show)
        show_file(v, lines);
    else if (v->op != reader_verify)
        show_page(v, lines);
    const char *status = v->project ? "Offline project    /    Read only"
                                    : "Offline catalog    /    Read only";
    if (v->op == reader_verify)
        status = v->project ? "Project verified. External catalogs and files were not checked."
                            : "Catalog verified. Original files were not checked.";
    gtk_label_set_text(GTK_LABEL(v->status), status);
}

static void read_catalog(struct catalog_view *v, enum reader_op op)
{
    static const char *verbs[] = {"info", "list", "show", "locations", "verify",
                                  "find", "repeats"};
    static const char *project_verbs[] = {"project-info", "project-plan", "project-show",
                                          "project-origins", "project-verify",
                                          "project-find", "project-repeats",
                                          "project-sources", "project-decisions"};
    const char *args[10] = {v->reader};
    guint i = 1;
    if (op != reader_info) {
        args[i++] = "--publication";
        args[i++] = v->token;
    }
    args[i++] = v->project ? project_verbs[op] : verbs[op];
    args[i++] = v->file;
    g_autofree char *offset = g_strdup_printf("%" G_GUINT64_FORMAT, v->offset);
    if (op == reader_list || op == reader_locations || op == reader_show)
        args[i++] = op == reader_list ? v->directory : v->item;
    if (op == reader_find)
        args[i++] = v->pattern;
    gboolean paged = op != reader_info && op != reader_show && op != reader_verify;
    if (paged) {
        args[i++] = offset;
        args[i++] = "100";
    }
    v->op = op;
    v->stopped = FALSE;
    if (paged)
        clear_box(v->table);
    if (op == reader_list || op == reader_show)
        clear_box(v->properties);
    g_autoptr(GError) error = NULL;
    if (v->reader)
        v->child = g_subprocess_newv(
            args, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &error);
    if (!v->child) {
        gtk_label_set_text(GTK_LABEL(v->status),
                           error ? error->message : "Cannot locate the offline reader.");
        return;
    }
    gtk_widget_set_sensitive(v->cancel, TRUE);
    gtk_widget_grab_focus(v->cancel);
    gtk_widget_set_sensitive(v->body, FALSE);
    gtk_spinner_start(GTK_SPINNER(v->spinner));
    gtk_label_set_text(GTK_LABEL(v->status),
                       op == reader_verify ? "Checking the file…" : "Reading…");
    GWeakRef *ref = g_new(GWeakRef, 1);
    g_weak_ref_init(ref, G_OBJECT(gtk_widget_get_parent(v->body)));
    g_subprocess_communicate_utf8_async(v->child, NULL, NULL, reader_complete, ref);
}

void win_catalog_home(struct desk *d)
{
    struct catalog_view *v = g_new0(struct catalog_view, 1);
    v->reader = reader_executable();
    g_object_set_data_full(G_OBJECT(d->home), "catalog-view", v, free_catalog_view);
    v->body = column(d->home, 12);
    gtk_widget_set_vexpand(v->body, TRUE);
    gtk_widget_add_css_class(v->body, "pad");
    caption(v->body, "title", "CCurate    /    Offline workspace");
    caption(v->body, "sub",
            "Browse a saved project or source catalog. Scanning, project edits and copying are "
            "unavailable in this Windows build.");
    GtkWidget *line = row(v->body, 8);
    v->entry = input(line, "Project (.ccp) or source catalog (.cci)", "");
    choose(line, v->entry, GTK_FILE_CHOOSER_ACTION_OPEN);
    GtkWidget *open = reader_button(v, line, "Open catalog", reader_info, NULL);
    GtkWidget *open_project = reader_button(v, line, "Open project", reader_info, NULL);
    g_object_set_data(G_OBJECT(open_project), "project", GINT_TO_POINTER(1));
    v->controls = row(v->body, 6);
    GtkWidget *columns = row(v->body, 12);
    gtk_widget_set_vexpand(columns, TRUE);
    v->summary = column(NULL, 8);
    v->table = column(NULL, 5);
    v->properties = column(NULL, 8);
    scroll(columns, v->summary);
    scroll(columns, v->table);
    scroll(columns, v->properties);
    GtkWidget *bar = row(d->home, 10);
    gtk_widget_add_css_class(bar, "status");
    v->spinner = put(bar, gtk_spinner_new(), NULL);
    v->status = stretch(caption(bar, "sub", "Open a project or source catalog to begin."));
    v->cancel = action(bar, "Cancel", "border", G_CALLBACK(cancel_reader), v);
    gtk_widget_set_sensitive(v->cancel, FALSE);
    gtk_widget_set_sensitive(v->controls, FALSE);
    g_signal_connect(v->entry, "changed", G_CALLBACK(reset_catalog), v);
    if (d->project && *d->project && strcmp(d->project, "--smoke")) {
        gtk_editable_set_text(GTK_EDITABLE(v->entry), d->project);
        const char *ext = strrchr(d->project, '.');
        GtkWidget *launch = ext && !g_ascii_strcasecmp(ext, ".ccp") ? open_project : open;
        g_signal_emit_by_name(launch, "clicked");
    }
}
#endif
