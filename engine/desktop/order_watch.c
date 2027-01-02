#include "ccurate/queue.h"
#include "order_watch.h"
#include <inttypes.h>

/* A summary has a separate request lifetime. It must not supersede a user
 * request, clear a migration report or inherit a preflight confirmation. */
struct watch {
    struct page query;
    GWeakRef owner;
    GVolumeMonitor *mounts;
    guint timer;
    gboolean opening;
};

static void stop(struct watch *w)
{
    w->opening = FALSE;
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

void cc_order_pause(struct page *p)
{
    struct watch *w = panel(p);
    if (w)
        dismiss(NULL, w);
}

static void show_summary(struct watch *w, struct page *p, const struct cc_order_reply *reply)
{
    GtkWidget *box = w->query.box;
    clear_box(box);
    GtkWidget *bar = row(box, 6);
    stretch(caption(bar, "small", "REMAINING SOURCE READS    /    RECORDED PROGRESS"));
    action(bar, "Stop following", "link", G_CALLBACK(dismiss), w);
    gboolean uncertain = g_object_get_data(G_OBJECT(p->box), "order-incomplete") != NULL;
    g_autofree char *remaining = g_format_size_full(reply->remaining.bytes, G_FORMAT_SIZE_IEC_UNITS);
    caption(box, "strong", "%" PRIu64 " pending reads    /    %s", reply->remaining.count,
            remaining);
    g_autofree char *available = g_format_size_full(reply->available.bytes, G_FORMAT_SIZE_IEC_UNITS);
    caption(box, "sub", "%" PRIu64 " files available now    /    %s", reply->available.count,
            available);
    if (reply->unavailable.count) {
        caption(box, "gold", "%" PRIu64 " files need a new supplier decision.",
                reply->unavailable.count);
        uncertain = TRUE;
    }
    for (size_t i = 0; i < reply->donor_count; ++i) {
        const struct cc_order_donor *donor = reply->donors + i;
        char **src = lookup(p->desk, donor->uuid);
        GtkWidget *line = row(box, 6);
        gboolean needed = donor->sole.count || donor->replaceable.count;
        gboolean connected = donor->online && !binding_conflict(src);
        const char *name = src ? src[label] : donor->uuid;
        if (needed) {
            stretch(cc_source_reads(line, p, donor->uuid, name));
        } else {
            stretch(caption(line, "mono", "%s", name));
        }
        if (donor->rank) {
            g_autofree char *added = g_format_size_full(donor->marginal.bytes,
                                                      G_FORMAT_SIZE_IEC_UNITS);
            caption(line, connected ? "mint" : "gold",
                    "Round %" PRIu64 "    /    Slot %" PRIu64 "    /    %s    /    +%s",
                    donor->round, donor->slot, connected ? "Connected" : "Connect", added);
        } else if (needed) {
            caption(line, "sub", "Optional    /    Other sources cover these reads");
        } else if (uncertain || reply->ready.count) {
            caption(line, "sub", "No requested reads    /    Verification pending");
        } else {
            caption(line, "mint", "Finished reading this source");
        }
        if (needed && src && !connected) {
            link_view(line, p->desk, scan, src[uuid], "Locate", "link");
            if (*src[note]) {
                caption(box, "sub", "%s", src[note]);
            }
        }
    }
    caption(box, "sub", "Keep originals. Wait for all jobs to stop and use the system eject action.");
}

void cc_checkpoint_phase(GtkWidget *box, const char *phase)
{
    const char *description = NULL;
    if (!strcmp(phase, "copying"))
        description = "Copy in progress. Counts can change while files are verified.";
    else if (!strcmp(phase, "incomplete"))
        description = "No final checkpoint. These rows may lag behind the archive.";
    else if (!strcmp(phase, "paused"))
        description = "Copy paused. Check the target to resume.";
    else if (!strcmp(phase, "cancelled"))
        description = "Run cancelled. Verified outputs and records were kept.";
    else if (!strcmp(phase, "waiting"))
        description = "Waiting for a verified source. Check the queue before resuming.";
    else if (!strcmp(phase, "attention"))
        description = "Copy needs attention. Inspect unfinished paths and check the archive.";
    else if (!strcmp(phase, "recorded"))
        description = "Copy completed. Verify migration to check the current files.";
    if (description)
        caption(box, "sub", "%s", description);
}

static void local_summary(struct watch *w, char **lines, const char *error)
{
    gboolean first = w->opening;
    dismiss(NULL, w);
    GtkWidget *box = w->query.box;
    if (!first)
        caption(box, "gold", "Source usage unconfirmed. Recheck the destination before resuming.");
    (void)lines;
    const struct cc_queue_reply *page = g_object_get_data(G_OBJECT(box), "queue-page");
    if (error || !page || !page->local) {
        if (error)
            caption(box, "gold", "%s", error);
        return;
    }
    if (!page->same) {
        caption(box, "sub", "Only an older revision has a local checkpoint. Check the archive.");
        return;
    }
    if (!page->has_states)
        return;
    g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(page->checked_at);
    g_autofree char *when = stamp ? g_date_time_format(stamp, "%Y-%m-%d %H:%M:%S %Z") : NULL;
    GtkWidget *bar = row(box, 6);
    stretch(caption(bar, "strong", "Last local checkpoint    /    %s    /    %s",
                    when ? when : "Unknown date", page->phase));
    action(bar, "Dismiss", "link", G_CALLBACK(dismiss), w);
    cc_checkpoint_phase(box, page->phase);
    caption(box, "sub", "%" PRIu64 " copied    /    %" PRIu64 " reused    /    %" PRIu64 " folders",
            page->copied.count, page->reused.count, page->folders);
    caption(box, "sub", "%" PRIu64 " finished    /    %" PRIu64 " waiting    /    %" PRIu64
                        " pending verification    /    %" PRIu64 " uncertain or failed",
            page->states[0].count, page->states[1].count, page->states[2].count, page->states[3].count);
    caption(box, "gold", "Historical counts may lag. Use Offline progress for affected paths.");
}

static void updated(struct desk *d, struct page *query, char **lines, const char *error)
{
    (void)d;
    struct watch *w = g_object_get_data(G_OBJECT(query->box), "order-observer");
    g_autoptr(GObject) owner = g_weak_ref_get(&w->owner);
    struct page *p = owner ? g_object_get_data(owner, "page") : NULL;
    if (!p || panel(p) != w || (!w->opening && !g_object_get_data(owner, "follow-order")))
        return;
    if (w->opening || g_object_get_data(owner, "order-local")) {
        local_summary(w, lines, error);
        return;
    }
    const struct cc_order_reply *reply = g_object_get_data(G_OBJECT(query->box), "source-order");
    if (error || !reply || !*reply->archive) {
        dismiss(NULL, w);
        caption(query->box, "gold", "Source order unavailable. Recheck the archive. %s",
                error ? error : "");
        return;
    }
    show_summary(w, p, reply);
}

static gboolean refresh(gpointer data)
{
    struct watch *w = data;
    g_autoptr(GObject) owner = g_weak_ref_get(&w->owner);
    struct page *p = owner ? g_object_get_data(owner, "page") : NULL;
    const char *target = owner ? g_object_get_data(owner, "follow-order") : NULL;
    if (!p || panel(p) != w || p->desk->closing || !p->desk->approved ||
        !gtk_widget_get_root(p->box) ||
        (!w->opening && (!target || strcmp(target, gtk_editable_get_text(GTK_EDITABLE(p->entry)))))) {
        w->timer = 0;
        return G_SOURCE_REMOVE;
    }
    if (p->desk->busy || p->desk->loading || p->desk->restoring)
        return G_SOURCE_CONTINUE;
    w->timer = 0;
    if (w->opening || g_object_get_data(owner, "order-local")) {
        if (w->opening) {
            GtkWidget *bar = row(w->query.box, 6);
            caption(bar, "sub", "Reading the local copy record…");
            action(bar, "Cancel local check", "link", G_CALLBACK(dismiss), w);
        }
        request(p->desk, &w->query, updated, "job-progress", p->desk->project,
                "--states", "--if-present", NULL);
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
    if (target && !strcmp(target, gtk_editable_get_text(GTK_EDITABLE(p->entry)))) {
        queue_update(w);
    } else if (!target && !g_object_get_data(G_OBJECT(p->box), "order-started")) {
        /* Opening a tab reads the project and local checkpoint only. A
         * saved target or source path never authorizes a live query. */
        w->opening = TRUE;
        w->timer = g_timeout_add(350, refresh, w);
    }
}

void cc_order_observed(struct page *p, const struct cc_order_reply *reply)
{
    struct watch *w = panel(p);
    if (!w)
        return;
    stop(w);
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    g_object_set_data(G_OBJECT(p->box), "order-local", NULL);
    g_object_set_data_full(G_OBJECT(p->box), "follow-order", g_strdup(path), g_free);
    show_summary(w, p, reply);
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
