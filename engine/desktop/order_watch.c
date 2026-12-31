#include "order_watch.h"

/* A summary has a separate request lifetime. It must not supersede a user
 * request, clear a migration report or inherit a preflight confirmation. */
struct watch {
    struct page query;
    GWeakRef owner;
    GVolumeMonitor *mounts;
    guint timer;
};

static void stop(struct watch *w)
{
    if (w->timer) {
        g_source_remove(w->timer);
        w->timer = 0;
    }
    stop_directory(&w->query);
    ++w->query.serial;
    clear_box(w->query.box);
}

static void release(gpointer data)
{
    struct watch *w = data;
    if (w->timer)
        g_source_remove(w->timer);
    stop_directory(&w->query);
    g_weak_ref_clear(&w->owner);
    g_clear_object(&w->mounts);
    g_free(w);
}

static struct watch *panel(struct page *p)
{
    if (!p || p->type != jobs || !p->entry)
        return NULL;
    return g_object_get_data(G_OBJECT(p->entry), "order-watch");
}

static void dismiss(GtkWidget *button, gpointer data)
{
    (void)button;
    struct watch *w = data;
    g_autoptr(GObject) owner = g_weak_ref_get(&w->owner);
    if (owner) {
        g_object_set_data(owner, "follow-order", NULL);
        g_object_set_data(owner, "order-started", NULL);
        g_object_set_data(owner, "order-local", NULL);
    }
    stop(w);
}

static void show_summary(struct watch *w, struct page *p, char **lines)
{
    GtkWidget *box = w->query.box;
    clear_box(box);
    GtkWidget *bar = row(box, 6);
    stretch(caption(bar, "small", "REMAINING SOURCE READS    /    RECORDED PROGRESS"));
    action(bar, "Stop following", "link", G_CALLBACK(dismiss), w);
    gboolean uncertain = g_object_get_data(G_OBJECT(p->box), "order-incomplete") != NULL;
    gboolean staged = FALSE;
    for (char **s = lines; s && *s; ++s) {
        g_auto(GStrv) f = fields(*s, 3);
        if (!f)
            continue;
        if (!strcmp(f[0], "remaining")) {
            g_autofree char *size = size_text(f[2]);
            caption(box, "strong", "%s pending reads    /    %s", f[1], size);
        } else if (!strcmp(f[0], "available")) {
            g_autofree char *size = size_text(f[2]);
            caption(box, "sub", "%s files available now    /    %s", f[1], size);
        } else if (!strcmp(f[0], "ready")) {
            staged = strcmp(f[1], "0") != 0;
        } else if (!strcmp(f[0], "unavailable") && strcmp(f[1], "0")) {
            caption(box, "gold", "%s files need a new supplier decision.", f[1]);
            uncertain = TRUE;
        } else if (!strcmp(f[0], "donor") && g_strv_length(f) >= 12) {
            char **src = lookup(p->desk, f[1]);
            GtkWidget *line = row(box, 6);
            stretch(caption(line, "mono", "%s", src ? src[label] : f[1]));
            guint64 files_left = g_ascii_strtoull(f[3], NULL, 10) +
                                 g_ascii_strtoull(f[5], NULL, 10);
            if (strcmp(f[7], "0")) {
                g_autofree char *added = size_text(f[9]);
                caption(line, atoi(f[2]) ? "mint" : "gold", "Round %s    /    %s    /    +%s",
                        f[10], atoi(f[2]) ? "Connected" : "Connect", added);
                if (src && !atoi(f[2]))
                    link_view(line, p->desk, scan, src[uuid], "Locate", "link");
            } else if (files_left) {
                caption(line, "sub", "Optional    /    Other sources cover these reads");
            } else if (uncertain || staged) {
                caption(line, "sub", "No requested reads    /    Verification pending");
            } else {
                caption(line, "mint", "Finished reading this source");
            }
        }
    }
    caption(box, "sub", "Keep originals. Wait for all jobs to stop and use the system eject action.");
}

static void updated(struct desk *d, struct page *query, char **lines, const char *error)
{
    (void)d;
    struct watch *w = g_object_get_data(G_OBJECT(query->box), "order-observer");
    g_autoptr(GObject) owner = g_weak_ref_get(&w->owner);
    struct page *p = owner ? g_object_get_data(owner, "page") : NULL;
    if (!p || panel(p) != w || !g_object_get_data(owner, "follow-order"))
        return;
    if (g_object_get_data(owner, "order-local")) {
        dismiss(NULL, w);
        GtkWidget *box = query->box;
        caption(box, "gold", "Source usage unconfirmed. Recheck the destination before resuming.");
        g_auto(GStrv) h = !error && lines && *lines ? fields(*lines, 12) : NULL;
        if (h && !strcmp(h[0], "history") && !strcmp(h[3], "same-revision")) {
            guint64 done = g_ascii_strtoull(h[7], NULL, 10) + g_ascii_strtoull(h[9], NULL, 10) +
                           g_ascii_strtoull(h[11], NULL, 10);
            caption(box, "sub", "Last local checkpoint    /    %" G_GUINT64_FORMAT
                    " of %s placements recorded. Open Offline progress for affected paths.",
                    done, h[5]);
        }
        return;
    }
    if (error || !lines || !*lines) {
        dismiss(NULL, w);
        caption(query->box, "gold", "Source order unavailable. Recheck the archive. %s",
                error ? error : "");
        return;
    }
    show_summary(w, p, lines);
}

static gboolean refresh(gpointer data)
{
    struct watch *w = data;
    g_autoptr(GObject) owner = g_weak_ref_get(&w->owner);
    struct page *p = owner ? g_object_get_data(owner, "page") : NULL;
    const char *target = owner ? g_object_get_data(owner, "follow-order") : NULL;
    if (!target || !p || panel(p) != w || p->desk->closing || !p->desk->approved ||
        !gtk_widget_get_root(p->box) ||
        strcmp(target, gtk_editable_get_text(GTK_EDITABLE(p->entry)))) {
        w->timer = 0;
        return G_SOURCE_REMOVE;
    }
    if (p->desk->busy || p->desk->loading || p->desk->restoring)
        return G_SOURCE_CONTINUE;
    w->timer = 0;
    if (g_object_get_data(owner, "order-local")) {
        request(p->desk, &w->query, updated, "job-progress", p->desk->project, NULL);
        return G_SOURCE_REMOVE;
    }
    GtkSpinButton *slots = g_object_get_data(owner, "order-slots");
    g_autofree char *number = g_strdup_printf("%d", gtk_spin_button_get_value_as_int(slots));
    request(p->desk, &w->query, updated, "source-order", p->desk->project, number, target,
            "0", "0", NULL);
    return G_SOURCE_REMOVE;
}

static void queue_update(struct watch *w)
{
    stop(w);
    GtkWidget *bar = row(w->query.box, 6);
    caption(bar, "sub", "Updating remaining source reads…");
    action(bar, "Stop following", "link", G_CALLBACK(dismiss), w);
    w->timer = g_timeout_add(350, refresh, w);
}

static void changed_slots(GtkSpinButton *spin, gpointer data)
{
    (void)spin;
    struct watch *w = g_object_get_data(G_OBJECT(data), "order-observer");
    g_autoptr(GObject) owner = g_weak_ref_get(&w->owner);
    if (owner && g_object_get_data(owner, "follow-order"))
        queue_update(w);
}

static void edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    dismiss(NULL, g_object_get_data(G_OBJECT(data), "order-observer"));
}

static gboolean on_mount(const char *path, const char *mount)
{
    gsize n = strlen(mount);
    return path && *path && n && !strncmp(path, mount, n) &&
           (!path[n] || path[n] == G_DIR_SEPARATOR || mount[n - 1] == G_DIR_SEPARATOR);
}

static void mount_event(GVolumeMonitor *monitor, GMount *mount, gpointer data)
{
    (void)monitor;
    struct watch *w = g_object_get_data(G_OBJECT(data), "order-observer");
    g_autoptr(GObject) owner = g_weak_ref_get(&w->owner);
    struct page *p = owner ? g_object_get_data(owner, "page") : NULL;
    if (!p || panel(p) != w)
        return;
    g_autoptr(GFile) location = g_mount_get_root(mount);
    g_autofree char *path = g_file_get_path(location);
    if (path)
        cc_order_mount_changed(p, path);
}

void cc_order_mount_changed(struct page *p, const char *path)
{
    struct watch *w = panel(p);
    if (!w)
        return;
    GObject *owner = G_OBJECT(p->box);
    /* Never reopen an archive after the system reports a mount change at
     * the reviewed location. Require explicit selection and identity checks. */
    if (on_mount(gtk_editable_get_text(GTK_EDITABLE(p->entry)), path)) {
        dismiss(NULL, w);
        g_object_set_data(owner, "checked-target", NULL);
        stop_directory(p);
        ++p->serial;
        clear_box(g_object_get_data(owner, "report"));
        caption(w->query.box, "gold", "Destination mount changed. Recheck it before resuming.");
        return;
    }
    if (!g_object_get_data(owner, "follow-order"))
        return;
    for (guint i = 0; i < p->desk->sources->len; ++i) {
        char **src = g_ptr_array_index(p->desk->sources, i);
        gboolean saved = g_strv_length(src) > bound_path && on_mount(src[bound_path], path);
        if (!binding_conflict(src) && (on_mount(src[root], path) || saved)) {
            GtkWidget *report = g_object_get_data(owner, "report");
            GtkWidget *first = gtk_widget_get_first_child(report);
            if (first && g_object_get_data(G_OBJECT(first), "order-details")) {
                clear_box(report);
                caption(report, "sub", "Connection changed. Open remaining reads for current paths.");
            }
            queue_update(w);
            break;
        }
    }
}

void cc_order_panel(struct page *p, GtkWidget *box, GtkWidget *slots)
{
    struct watch *w = g_new0(struct watch, 1);
    w->query = (struct page){.desk = p->desk, .type = jobs, .box = column(box, 4)};
    g_weak_ref_init(&w->owner, G_OBJECT(p->box));
    g_object_set_data_full(G_OBJECT(w->query.box), "order-observer", w, release);
    g_object_set_data(G_OBJECT(w->query.box), "order-query", &w->query);
    g_object_set_data(G_OBJECT(p->entry), "order-watch", w);
    g_signal_connect_object(p->entry, "changed", G_CALLBACK(edited), w->query.box, 0);
    g_signal_connect_object(slots, "value-changed", G_CALLBACK(changed_slots), w->query.box, 0);
    w->mounts = g_volume_monitor_get();
    g_signal_connect_object(w->mounts, "mount-added", G_CALLBACK(mount_event), w->query.box, 0);
    g_signal_connect_object(w->mounts, "mount-removed", G_CALLBACK(mount_event), w->query.box, 0);
    const char *target = g_object_get_data(G_OBJECT(p->box), "follow-order");
    if (target && !strcmp(target, gtk_editable_get_text(GTK_EDITABLE(p->entry))))
        queue_update(w);
}

void cc_order_observed(struct page *p, char **lines)
{
    struct watch *w = panel(p);
    if (!w)
        return;
    stop(w);
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    g_object_set_data(G_OBJECT(p->box), "order-local", NULL);
    g_object_set_data_full(G_OBJECT(p->box), "follow-order", g_strdup(path), g_free);
    show_summary(w, p, lines);
}

void cc_order_event(struct desk *d, const char *verb, const char *target, gboolean starting,
                    int result)
{
    if (strcmp(verb, "execute") && strcmp(verb, "verify-migration"))
        return;
    for (int i = 0; i < d->n_groups; ++i) {
        GtkNotebook *book = GTK_NOTEBOOK(d->books[i]);
        for (int j = 0; j < gtk_notebook_get_n_pages(book); ++j) {
            GtkWidget *tab = gtk_notebook_get_nth_page(book, j);
            struct page *p = g_object_get_data(G_OBJECT(tab), "page");
            struct watch *w = panel(p);
            if (!w || g_strcmp0(target, gtk_editable_get_text(GTK_EDITABLE(p->entry))))
                continue;
            if (starting) {
                stop(w);
                g_object_set_data(G_OBJECT(tab), "order-started", GINT_TO_POINTER(1));
                caption(w->query.box, "gold", "Sources in use. Wait for the copy or check to finish.");
                continue;
            }
            if (!g_object_steal_data(G_OBJECT(tab), "order-started"))
                continue;
            gboolean local = result && result != 2;
            gboolean failed_check = result && !strcmp(verb, "verify-migration");
            g_object_set_data(G_OBJECT(tab), "order-local", GINT_TO_POINTER(local));
            g_object_set_data(G_OBJECT(tab), "order-incomplete",
                              GINT_TO_POINTER(local || failed_check));
            g_object_set_data_full(G_OBJECT(tab), "follow-order", g_strdup(target), g_free);
            queue_update(w);
        }
    }
}
