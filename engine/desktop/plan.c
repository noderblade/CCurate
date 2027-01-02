#include "ccurate/maintenance_reply.h"
#include "ccurate/queue.h"
#include "ccurate/plan_check.h"
#include <inttypes.h>
#include "row_window.h"
#include "confirmation.h"
#include "order_watch.h"
#include "replacement.h"
#include "issues.h"
#include "exposure.h"
#include "ccurate/review_reply.h"

static void verify_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    caption(box, error ? "gold" : "mint", "%s", error ? error : "Project database verified");
    (void)lines;
    if (!error && d->verified_revision)
        caption(box, "mono", "Full project    /    Revision %s", d->verified_revision);
    caption(box, "mono", "%s", d->project);
    caption(box, "sub",
            "Checks project integrity only. Verify each catalog and the migration separately.");
    if (!error)
        message(d, "Project database verified");
}

static void verify_project(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    if (p->desk->busy) {
        message(p->desk, "Wait for the running operation to finish first.");
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    request(p->desk, p, verify_result, "verify", p->desk->project, NULL);
}


static void preflight(GtkWidget *button, gpointer data);

static void more_queue(struct page *p, GtkWidget *list, guint64 first);

/* A new checkpoint can have the same counts as its predecessor. Use the
 * replayed record digest (or checked ledger generation) across page reads. */
struct queue_stamp {
    char archive[37], revision[37];
    uint8_t publication[32];
    guint64 generation;
    gboolean local, same;
};

static gboolean queue_page_current(struct page *p, GtkWidget *box,
                                   const struct cc_queue_reply *page)
{
    struct queue_stamp *saved = g_object_get_data(G_OBJECT(box), "queue-state");
    if (cc_rows_fetched(p)) {
        if (saved && saved->local == page->local && saved->same == page->same &&
            saved->generation == page->generation && !strcmp(saved->archive, page->archive) &&
            !strcmp(saved->revision, page->revision) &&
            !memcmp(saved->publication, page->publication, sizeof(saved->publication)))
            return TRUE;
        const char *why = "The queue changed. Check its current state again.";
        cc_rows_problem(cc_rows_fetched(p), why);
        caption(box, "gold", "%s", why);
        return FALSE;
    }
    saved = g_new0(struct queue_stamp, 1);
    saved->local = page->local;
    saved->same = page->same;
    saved->generation = page->generation;
    memcpy(saved->archive, page->archive, sizeof(saved->archive));
    memcpy(saved->revision, page->revision, sizeof(saved->revision));
    memcpy(saved->publication, page->publication, sizeof(saved->publication));
    g_object_set_data_full(G_OBJECT(box), "queue-state", saved, g_free);
    return TRUE;
}

static void queue_totals(GtkWidget *box, const struct cc_queue_reply *page)
{
    const char *local[] = {"Recorded finished", "Waiting for a source or child files",
                           "Pending verification", "Uncertain or failed"};
    const char *connected[] = {"Planned", "Recorded", "Pending", "Conflicts", "Outside plan"};
    if (!page->has_states)
        return;
    for (guint i = 0; i < (page->local ? G_N_ELEMENTS(local) : G_N_ELEMENTS(connected)); ++i) {
        const struct cc_queue_total *state = page->states + i;
        g_autofree char *size = g_format_size_full(state->bytes, G_FORMAT_SIZE_IEC_UNITS);
        GtkWidget *item = row(box, 6);
        gboolean attention = i >= (page->local ? 1u : 2u) && state->count;
        stretch(caption(item, attention ? "gold" : "sub", "%s",
                        page->local ? local[i] : connected[i]));
        caption(item, "mono", "%" PRIu64 " items    /    %s", state->count, size);
    }
}

static const struct cc_queue_reply *queue_reply(struct page *p, GtkWidget *box, gboolean local,
                                               const char *error)
{
    if (!cc_rows_fetched(p))
        clear_box(box);
    const struct cc_queue_reply *page = g_object_get_data(G_OBJECT(p->box), "queue-page");
    if (error || !page || (local ? !page->local : !page->connected)) {
        const char *why = error ? error : local ? "No local copy evidence." : "Cannot read the copy queue";
        if (cc_rows_fetched(p))
            cc_rows_problem(cc_rows_fetched(p), why);
        caption(box, "gold", "%s", why);
        return NULL;
    }
    return queue_page_current(p, box, page) ? page : NULL;
}

static void local_evidence(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    const struct cc_queue_reply *page = queue_reply(p, box, TRUE, error);
    if (!page)
        return;
    guint64 planned = page->planned.count;
    guint64 count = page->copied.count + page->reused.count + page->folders;
    if (!cc_rows_fetched(p)) {
        g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(page->checked_at);
        g_autofree char *when = stamp ? g_date_time_format(stamp, "%Y-%m-%d %H:%M:%S %Z") : NULL;
        caption(box, "small", "LAST LOCAL COPY RECORD    /    %s", when ? when : "Unknown date");
        caption(box, "mono", "Archive    %s    /    %s", page->archive, page->phase);
        if (!page->same) {
            caption(box, "gold", "These totals belong to an earlier project revision.");
        }
        guint64 bytes = page->planned.bytes;
        guint64 recorded = page->copied.bytes + page->reused.bytes;
        caption(box, "strong", "%" G_GUINT64_FORMAT " of %" G_GUINT64_FORMAT " placements recorded",
                count, planned);
        caption(box, "sub", "%" PRIu64 " copied    /    %" PRIu64 " reused    /    %" PRIu64 " folders",
                page->copied.count, page->reused.count, page->folders);
        caption(box, "sub", "%" G_GUINT64_FORMAT " unfinished    /    %" G_GUINT64_FORMAT " bytes remaining",
                planned - count, bytes - recorded);
        queue_totals(box, page);
        cc_checkpoint_phase(box, page->phase);
        caption(box, "gold", "Historical evidence only. Reconnect and verify the current migration.");
        if (count == planned || !page->same) {
            return;
        }
        if (d->approved && p->entry)
            cc_waiting_actions(p, box, NULL);
        caption(box, "small", "UNFINISHED AT LAST CHECKPOINT");
        caption(box, "sub", "Sources listed at approval. Check their current eligibility before copying.");
    }
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_queue_row *entry = page->rows + i;
        g_autofree char *size = g_format_size_full(entry->bytes, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *display = cc_display_path(entry->dest);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 10);
        stretch(caption(line, "mono", "%s", display));
        caption(line, "sub", "%s", size);
        caption(record, "gold", "%s", entry->reason);
        if (*entry->supplier) {
            g_autofree char *path = cc_display_path(entry->path);
            char **source = lookup(d, entry->supplier);
            GtkWidget *donor = row(record, 8);
            stretch(caption(donor, "mono", "Supplier    %s    /    %s    /    %s",
                            source ? source[label] : "Unavailable", entry->supplier, path));
            GtkWidget *review = action(donor, "Review originals", "border",
                                       G_CALLBACK(inspect_originals), p);
            g_object_set_data_full(G_OBJECT(review), "dest", g_strdup(entry->dest), g_free);
        }
        if (entry->count) {
            GtkWidget *options = row(record, 8);
            for (guint j = 0; j < entry->count; ++j) {
                char **source = lookup(d, entry->eligible[j]);
                if (!source) {
                    caption(options, "sub", "%s", entry->eligible[j]);
                    continue;
                }
                g_autofree char *name = g_strdup_printf("%s    %s    %.8s",
                    *source[root] ? "Inspect" : "Locate", source[label], entry->eligible[j]);
                GtkWidget *jump = link_view(options, d, scan, entry->eligible[j], name, "link");
                if (*source[note]) {
                    gtk_widget_set_tooltip_text(jump, source[note]);
                }
            }
        }
    }
    cc_file_scroll(p->scroller);
    cc_rows_present(p, box, batch, planned - count, more_queue);
}

static void read_local(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (p->desk->busy || p->desk->loading) {
        message(p->desk, "Wait for the current operation to finish first.");
        return;
    }
    (void)button;
    p->offset = 0;
    g_object_set_data(G_OBJECT(p->box), "queue-root", NULL);
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    request(p->desk, p, local_evidence, "job-progress", p->desk->project, start, "100",
            "--states", NULL);
}

static void defer_queue(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    if (p->desk->busy || p->desk->loading) {
        message(p->desk, "Use Pause copy, Cancel copy or Stop check for the running operation.");
        return;
    }
    g_autofree char *source = g_strdup(g_object_get_data(G_OBJECT(button), "supplier"));
    cc_order_pause(p);
    stop_directory(p);
    ++p->serial;
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    caption(box, "sub", "Paused. Reconnect a source and check the target to continue.");
    cc_source_reads(box, p, source, "Retry");
}

void cc_waiting_actions(struct page *p, GtkWidget *box, const char *source)
{
    caption(box, "sub", "Retry refreshes source needs. Work on available files checks the target "
                        "for the whole plan. Copying needs a separate confirmation.");
    GtkWidget *line = row(box, 6);
    cc_source_reads(line, p, source, "Retry");
    action(line, "Work on available files", "border", G_CALLBACK(preflight), p);
    GtkWidget *pause = action(line, "Pause", "border", G_CALLBACK(defer_queue), p);
    if (source && *source)
        g_object_set_data_full(G_OBJECT(pause), "supplier", g_strdup(source), g_free);
}

static void queue_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    (void)lines;
    const struct cc_queue_reply *page = queue_reply(p, box, FALSE, error);
    if (!page)
        return;
    guint64 total = page->states[2].count + page->states[3].count;
    if (!cc_rows_fetched(p)) {
        caption(box, "small", "COPY QUEUE    /    RECORDED OPERATIONS ONLY");
        caption(box, "sub", "No payload reads. Use Verify migration to confirm physical files.");
        queue_totals(box, page);
        if (page->sources)
            caption(box, "small", "POTENTIAL SUPPLIERS    /    COUNTS MAY OVERLAP");
        char **next_source = NULL;
        guint64 most = 0;
        for (size_t i = 0; i < page->sources; ++i) {
            const struct cc_queue_supplier *supplier = page->suppliers + i;
            char **s = lookup(d, supplier->uuid);
            g_autofree char *size = g_format_size_full(supplier->total.bytes, G_FORMAT_SIZE_IEC_UNITS);
            GtkWidget *line = row(box, 10);
            if (s)
                stretch(link_view(line, d, scan, s[uuid], s[label], "link"));
            else
                stretch(caption(line, "mono", "%s", supplier->uuid));
            const char *state = binding_conflict(s) ? "Mount conflict"
                                : s && *s[root]     ? "Bound"
                                                    : "Offline";
            caption(line, "sub", "%s    /    %" PRIu64 " items    /    %s", state, supplier->total.count, size);
            cc_source_reads(line, p, supplier->uuid, "Affected outputs");
            if (s && (!*s[root] || binding_conflict(s))) {
                link_view(line, d, scan, s[uuid], "Locate", "link");
                if (*s[note]) {
                    caption(box, "sub", "%s", s[note]);
                }
                guint64 available = supplier->total.bytes;
                if (!next_source || available > most) {
                    next_source = s;
                    most = available;
                }
            }
        }
        if (next_source) {
            caption(box, "strong", "Most pending bytes on an offline source    /    %s", next_source[label]);
        }
        if (!total)
            return;
        cc_waiting_actions(p, box, NULL);
        caption(box, "small", "UNFINISHED");
    }
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_queue_row *entry = page->rows + i;
        g_autofree char *size = g_format_size_full(entry->bytes, G_FORMAT_SIZE_IEC_UNITS);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 10);
        g_autofree char *display = cc_display_path(entry->dest);
        stretch(caption(line, "mono", "%s", display));
        caption(line, "sub", "%s", size);
        caption(line, "gold", "%s", entry->reason);
        if (entry->count) {
            g_autoptr(GString) names = g_string_new("Eligible    /    ");
            for (size_t j = 0; j < entry->count; ++j) {
                char **s = lookup(d, entry->eligible[j]);
                g_string_append_printf(names, "%s%s", j ? ", " : "", s ? s[label] : entry->eligible[j]);
            }
            caption(record, "sub", "%s", names->str);
        }
    }
    cc_file_scroll(p->scroller);
    cc_rows_present(p, box, batch, total, more_queue);
}

static void check_queue(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!g_path_is_absolute(path) || !d->approved || d->busy || d->loading) {
        message(d, "Wait for pending changes, approve the plan and select the archive root first.");
        return;
    }
    (void)button;
    p->offset = 0;
    g_object_set_data_full(G_OBJECT(p->box), "queue-root", g_strdup(path), g_free);
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    caption(box, "sub", "Reading the saved plan and archive ledger…");
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, p->offset);
    request(d, p, queue_result, "job-status", d->project, path, start, "100", NULL);
}

static void more_queue(struct page *p, GtkWidget *list, guint64 first)
{
    struct desk *d = p->desk;
    const char *path = g_object_get_data(G_OBJECT(p->box), "queue-root");
    if (d->busy || d->loading ||
        (path && strcmp(path, gtk_editable_get_text(GTK_EDITABLE(p->entry))))) {
        cc_rows_problem(list, "Check the queue again after the change.");
        return;
    }
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    if (path)
        request(d, p, queue_result, "job-status", d->project, path, start, "100", NULL);
    else
        request(d, p, local_evidence, "job-progress", d->project, start, "100", "--states", NULL);
}

static void clear_restore_selection(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    GObject *obj = G_OBJECT(p->box);
    GtkEditable *entry = g_object_get_data(obj, "subtree");
    if (entry) {
        g_object_set_data(G_OBJECT(entry), "raw-path", NULL);
        gtk_editable_set_editable(entry, TRUE);
        gtk_editable_set_text(entry, "");
        gtk_editable_set_text(g_object_get_data(obj, "source"), "");
        gtk_widget_set_visible(g_object_get_data(obj, "raw-notice"), FALSE);
        clear_box(g_object_get_data(obj, "report"));
    }
}

static const char *restore_path(struct page *p)
{
    GtkEditable *entry = g_object_get_data(G_OBJECT(p->box), "subtree");
    const char *raw = g_object_get_data(G_OBJECT(entry), "raw-path");
    return raw ? raw : gtk_editable_get_text(entry);
}

static void root_edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct page *p = data;
    ++p->serial;
    stop_directory(p);
    if (p->type == archive) {
        clear_restore_selection(NULL, p);
    }
    g_object_set_data(G_OBJECT(p->box), "inventory", NULL);
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
}

#ifndef G_OS_WIN32
static void target_names_toggled(GtkCheckButton *control, gpointer data)
{
    struct page *p = data;
    /* The old review may own focus inside a just-closed move popover. */
    gtk_widget_grab_focus(GTK_WIDGET(control));
    p->portable_names = gtk_check_button_get_active(control);
    root_edited(NULL, p);
}
#endif

static void migration_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    const char *target = g_object_get_data(G_OBJECT(p->box), "migration-root");
    const struct cc_plan_check *check = g_object_get_data(G_OBJECT(p->box), "plan-check");
    if (check && strcmp(check->snapshot, d->snapshot)) {
        caption(box, "gold", "The project changed. Verify the current plan again.");
        return;
    }
    caption(box, "small", "MIGRATION CHECK    /    SAVED PLAN %.16s    /    %s", d->snapshot,
            target);
    if (error)
        caption(box, "gold", "%s", error);
    cc_issue_list(p, box);
    if (check && check->migration) {
        const struct cc_migration *m = &check->totals;
        const struct {
            const char *label;
            uint64_t count, bytes;
        } items[] = {
            {"Planned", m->expected, m->expected_bytes},
            {"Verified", m->verified, m->verified_bytes},
            {"Missing", m->missing, m->missing_bytes},
            {"Pending", m->pending, m->pending_bytes},
            {"Unexpected", m->unexpected, m->unexpected_bytes},
            {"Mismatch", m->mismatch, m->mismatch_bytes},
        };
        for (guint i = 0; i < G_N_ELEMENTS(items); ++i) {
            g_autofree char *size = g_format_size_full(items[i].bytes, G_FORMAT_SIZE_IEC_UNITS);
            gboolean warning = i >= 2 && items[i].count;
            GtkWidget *line = row(box, 12);
            stretch(caption(line, i == 1 ? "mint" : warning ? "gold" : "sub", "%s", items[i].label));
            caption(line, "mono", "%" PRIu64 " items    /    %s", items[i].count, size);
            g_autofree char *summary = g_strdup_printf(
                "Migration    /    %s    %" PRIu64 " items    %" PRIu64 " bytes",
                items[i].label, items[i].count, items[i].bytes);
            diagnostic(d, warning ? "WARN" : "INFO", summary);
        }
    }
    if (error || !check || !check->migration) {
        caption(box, "gold", "Migration incomplete or unconfirmed. Keep all original sources.");
        diagnostic(d, "WARN", "Migration incomplete or unconfirmed. Keep all original sources.");
    } else {
        caption(box, "mint", "All approved placements verified against the archive and files.");
        caption(box, "sub",
                "Unplanned originals are outside this check. Test a restore separately.");
        message(d, "All approved placements verified");
    }
}

static void verify_migration(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!g_path_is_absolute(path) || !d->approved || d->busy || d->loading) {
        message(d, "Wait for pending changes, approve the plan and select the archive root first.");
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    caption(box, "sub", "Checking approved placements, ledger and actual files…");
    g_object_set_data_full(G_OBJECT(p->box), "migration-root", g_strdup(path), g_free);
    request(d, p, migration_result, "verify-migration", d->project, path, NULL);
}

static void target_report(GtkWidget *box, const struct cc_preflight_review *v)
{
    caption(box, "mint", "Target capabilities    /    Read-only inspection completed");
    caption(box, "sub", "Archive lock    /    Acquired during inspection");
    if (v->link_limit > 1)
        caption(box, "sub", "Hard links    /    Reported limit %ld per file", v->link_limit);
    else
        caption(box, "sub", "Hard links    /    Limit unknown");
    caption(box, "sub", "Extended attributes    /    %s",
            v->no_attrs ? "Unsupported" : v->readable_attrs ? "Read interface available" : "Unknown");
    caption(box, "sub", "Link creation, attribute writes and synchronization are checked during copying.");
    if (v->folders)
        caption(box, "sub", "%zu new plan folders use local ownership and mode 0700.", v->folders);
    if (v->local_owners)
        caption(box, "sub", "Local ownership for %zu outputs. Original IDs stay in provenance.",
                v->local_owners);
    if (v->log_only)
        caption(box, "sub", "Platform attributes kept only in provenance for %zu outputs.", v->log_only);
    caption(box, "strong", "New files    %zu    /    Existing file matches    %zu    /    Staged    %zu",
            v->files, v->reuse, v->staged);
    caption(box, "mono", "Explicit directories    %zu    /    Already complete    %zu", v->dirs,
            v->completed);
    caption(box, "mono", "Selected attribute bytes    %" PRIu64, v->attrs);
    caption(box, "mono", "Allocation unit    %" PRIu64 " bytes    /    Rounded payload    %" PRIu64,
            v->block, v->rounded);
    caption(box, "mono", "Current ledger    %" PRIu64 " bytes", v->ledger);
    caption(box, "mono", "Estimated ledger growth    %" PRIu64 " bytes", v->growth);
    caption(box, "mono", "Payload bytes to write    %" PRIu64, v->payload);
    caption(box, "strong", "Estimated rounded payload and records    %" PRIu64 " bytes",
            v->rounded + v->growth);
    if (v->space_known)
        caption(box, "mono", "Available bytes    %" PRIu64, v->available);
    caption(box, "sub", "Allow extra space for metadata. Directory and filesystem costs vary.");
    for (size_t i = 0; i < v->examples; ++i) {
        g_autofree char *display = cc_display_path(v->matches[i]);
        caption(box, "mint", "Existing match    /%s", display);
    }
    if (v->examples < v->reuse)
        caption(box, "sub", "Showing %zu of %zu existing matches", v->examples, v->reuse);
}

static void approve_reviewed(GtkWidget *button, gpointer data)
{
    if (!gtk_widget_get_root(button))
        return;
    struct page *p = data;
    struct desk *d = p->desk;
    if (d->busy || d->loading ||
        g_strcmp0(g_object_get_data(G_OBJECT(button), "snapshot"), d->snapshot)) {
        message(d, "The project changed. Validate the current plan again.");
        return;
    }
    gtk_widget_set_sensitive(button, FALSE);
    GtkCheckButton *owner = g_object_get_data(G_OBJECT(button), "owner");
    request(d, NULL, changed, "approve", d->project,
            gtk_check_button_get_active(owner) ? "--local-owner" : NULL, NULL);
}

static void dependency_rows(struct page *p, GtkWidget *list, guint64 offset)
{
    GBytes *rows = g_object_get_data(G_OBJECT(list), "dependencies");
    gsize length;
    const struct cc_plan_source *items = g_bytes_get_data(rows, &length);
    guint64 total = length / sizeof(*items);
    if (offset >= total)
        return;
    guint count = MIN(CC_VISIBLE_ROWS, total - offset);
    GtkWidget *batch = gtk_widget_get_parent(list) ? column(NULL, 4) : list;
    for (guint i = 0; i < count; ++i) {
        const struct cc_plan_source *source = items + offset + i;
        char **s = lookup(p->desk, source->uuid);
        const char *name = s ? s[label] : source->uuid;
        if (source->missing) {
            GtkWidget *line = row(batch, 6);
            caption(line, "gold", "Missing catalog    /    %s", name);
            if (s)
                link_view(line, p->desk, scan, source->uuid, "Locate catalog", "link");
        } else {
            caption(batch, "mono",
                    "%s    /    %s    /    %" PRIu64 " selected    /    %" PRIu64 " eligible payloads",
                    name, source->online ? "bound" : "offline", source->chosen, source->available);
        }
    }
    if (batch != list)
        cc_rows_update(list, batch, offset, count);
}

static void show_validation(struct page *p, GtkWidget *box, struct cc_plan_check *v)
{
    if (v->validation) {
        caption(box, "strong", "%" PRIu64 " valid    /    %" PRIu64 " issues    /    %" PRIu64
                " original paths", v->ok, v->bad, v->paths);
        caption(box, "sub", "%" PRIu64 " folders including %" PRIu64 " new    /    %" PRIu64
                " empty files", v->folders, v->created, v->empty);
        caption(box, "sub", "%" PRIu64 " recorded attribute bytes    /    %" PRIu64
                " incomplete aliases", v->attrs, v->partial);
        caption(box, "sub", "%" PRIu64 " files with alternate sources    /    %" PRIu64
                " without a bound reader", v->alternatives, v->offline);
    }
    if (v->count) {
        GtkWidget *list = column(NULL, 4);
        GBytes *rows = g_bytes_new_take(g_steal_pointer(&v->sources), v->count * sizeof(*v->sources));
        g_object_set_data_full(G_OBJECT(list), "dependencies", rows, (GDestroyNotify)g_bytes_unref);
        dependency_rows(p, list, 0);
        cc_rows_aux(p, box, list, v->count, 0, MIN(v->count, CC_VISIBLE_ROWS), dependency_rows);
    }
}

static void validated(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "validation");
    clear_box(box);
    struct cc_plan_check *v = g_object_get_data(G_OBJECT(p->box), "plan-check");
    if (v && strcmp(v->snapshot, d->snapshot)) {
        caption(box, "gold", "The project changed. Validate the current plan again.");
        return;
    }
    if (error || !v || !v->validation || v->bad || v->ok != d->placements) {
        caption(box, "gold", "%s", error ? error : "Incomplete review. Validate the plan again.");
        cc_issue_list(p, box);
        if (v)
            show_validation(p, box, v);
        return;
    }
    show_validation(p, box, v);
    caption(box, "sub", "Catalog review only. Payload verification occurs during copying.");
    caption(box, "sub", "Check target space, permissions and existing paths before writing.");
    g_autofree char *size = g_format_size_full(d->planned, G_FORMAT_SIZE_IEC_UNITS);
    caption(box, "mint", "Validated    /    %" G_GUINT64_FORMAT " placements    /    %s",
            d->placements, size);
    caption(box, "small", "REVISION    %.16s    /    NO FILES WRITTEN", d->snapshot);
    caption(box, "sub", "Freeze these names, metadata and eligible sources?");
    GtkWidget *owner = gtk_check_button_new_with_label(
        "Use my local account and destination group for newly approved outputs");
    gtk_box_append(GTK_BOX(box), owner);
    caption(box, "sub", "Original UID/GID stay in the archive. Frozen decisions keep their policy.");
    GtkWidget *approve =
        action(box, "Approve this plan", "primary", G_CALLBACK(approve_reviewed), p);
    g_object_set_data(G_OBJECT(approve), "owner", owner);
    g_object_set_data_full(G_OBJECT(approve), "snapshot", g_strdup(d->snapshot), g_free);
}

#ifdef G_OS_UNIX
static void export_clicked(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    GtkEditable *entry = g_object_get_data(G_OBJECT(button), "file");
    const char *format = g_object_get_data(G_OBJECT(button), "format");
    export_report(p->desk, gtk_editable_get_text(entry),
                  gtk_editable_get_text(GTK_EDITABLE(p->entry)), format);
}
#endif

static void restore_now(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *from = g_object_get_data(G_OBJECT(button), "archive");
    const char *id = g_object_get_data(G_OBJECT(button), "source");
    const char *to = g_object_get_data(G_OBJECT(button), "to");
    const char *subtree = g_object_get_data(G_OBJECT(button), "subtree");
    if (!g_object_get_data(G_OBJECT(p->box), "checked-target") ||
        strcmp(subtree, restore_path(p)) ||
        strcmp(from, gtk_editable_get_text(GTK_EDITABLE(p->entry))) ||
        strcmp(id, gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "source"))) ||
        strcmp(to, gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "to")))) {
        message(d, "Paths changed. Check the restore location again.");
        return;
    }
    if (d->busy || d->loading) {
        message(d, "Wait for the current operation before restoring.");
        return;
    }
    gtk_widget_set_sensitive(gtk_widget_get_parent(button), FALSE);
    request(d, p, changed, "restore", from, id, to, *subtree ? subtree : NULL, NULL);
}

static void release_restore(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
}

/* Only invalidate a restore check. The same panel can also contain
 * unrelated audit results, and those stay valid when editing these fields. */
void cc_release_restore(struct page *p, const char *reason)
{
    GObject *obj = G_OBJECT(p->box);
    GtkWidget *report = g_object_get_data(obj, "report");
    GtkWidget *first = report ? gtk_widget_get_first_child(report) : NULL;
    g_object_set_data(obj, "checked-target", NULL);
    if (first && g_object_get_data(G_OBJECT(first), "check-progress")) {
        ++p->serial;
        stop_directory(p);
    } else if (!first || !g_object_get_data(G_OBJECT(first), "restore-review")) {
        return;
    }
    clear_box(report);
    if (reason)
        caption(report, "sub", "%s", reason);
}

static void restore_edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    cc_release_restore(data, "Restore selection changed. Check the original paths again.");
}

static void restore_ready(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *report = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(report);
    GtkWidget *box = column(report, 6);
    g_object_set_data(G_OBJECT(box), "restore-review", GINT_TO_POINTER(1));
    if (error && !strcmp(error, "Use a separate destination outside every project source.")) {
        GtkWidget *folder = g_object_get_data(G_OBJECT(p->box), "to");
        cc_field_problem(folder, error);
        gtk_widget_grab_focus(folder);
    }
    (void)lines;
    const struct cc_maintenance_reply *reply =
        g_object_get_data(G_OBJECT(p->box), "maintenance-reply");
    guint64 paths = 0;
    gboolean complete = FALSE;
    if (reply && reply->kind == CC_MAINT_RESTORE) {
        const struct cc_restore_reply *r = &reply->restore;
        g_autofree char *size = g_format_size_full(r->bytes, G_FORMAT_SIZE_IEC_UNITS);
        caption(box, "strong", "Restore preview    /    Files %" PRIu64
                "    /    Empty %" PRIu64 "    /    Folders %" PRIu64,
                r->files, r->empty, r->directories);
        caption(box, "mono", "Payload to write    %s    /    %" PRIu64 " bytes", size, r->bytes);
        caption(box, error ? "gold" : "sub",
                "%" PRIu64 " unavailable    /    %" PRIu64 " path conflicts    /    %" PRIu64
                " unsupported metadata", r->missing, r->conflicts, r->unsupported);
        if (r->recorded_only)
            caption(box, "gold", "%" PRIu64 " paths keep recorded-only attributes or use local ownership.",
                    r->recorded_only);
        caption(box, "strong", "%s    /    %" PRIu64 " files    /    %" PRIu64
                " folders    /    %" PRIu64 " bytes", r->all ? "All original names" : "Retained tree",
                r->files - r->skipped_files, r->directories - (r->skipped - r->skipped_files),
                r->bytes);
        if (r->omitted)
            caption(box, "gold", "%" PRIu64 " rejected names omitted    /    %" PRIu64 " bytes",
                    r->omitted, r->omitted_bytes);
        if (r->available_only || r->local_owner)
            caption(box, "gold", "%" PRIu64 " paths eligible    /    %" PRIu64
                    " skipped    /    Owner: %s", r->files + r->directories - r->skipped,
                    r->skipped, r->local_owner ? "local" : "recorded");
        if (r->space_known)
            caption(box, "sub", "Available bytes    %" PRIu64
                    ". Allow extra space for metadata and rounding.", r->available_bytes);
        if (r->samples)
            caption(box, "small", "ISSUES    /    %zu EXAMPLES    /    ORIGINAL → ARCHIVE", r->samples);
        for (size_t i = 0; i < r->samples; ++i) {
            const struct cc_restore_example *e = r->examples + i;
            g_autofree char *path = cc_display_path(e->path);
            g_autofree char *recorded = cc_display_path(e->destination);
            caption(box, "gold", "%s    /    %s → %s", e->reason, path, recorded);
        }
        paths = r->files + r->directories + r->omitted;
        complete = paths && reply->has_links && reply->links == paths;
    }
#ifdef G_OS_UNIX
    if (complete && !cc_restore_mappings(p, box, paths)) {
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
        if (!error)
            error = "Restore path details are incomplete. Check the destination again.";
    }
    g_object_set_data(G_OBJECT(p->box), "restore-paths", NULL);
#endif
    if (error || !complete || !g_object_get_data(G_OBJECT(p->box), "checked-target")) {
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
        caption(box, "gold", "%s", error ? error : "Check the restore destination again.");
        return;
    }
    const char *from = g_object_get_data(G_OBJECT(p->box), "archive-checked");
    const char *id = g_object_get_data(G_OBJECT(p->box), "source-checked");
    const char *to = g_object_get_data(G_OBJECT(p->box), "to-checked");
    const char *subtree = g_object_get_data(G_OBJECT(p->box), "subtree-checked");
    g_autofree char *display = g_uri_escape_string(subtree, "/", TRUE);
    caption(box, "gold", "Restore %s / %s to %s?", id, *subtree ? display : "all recorded paths",
            to);
    GtkWidget *bar = row(box, 6);
    GtkWidget *cancel = action(bar, "Cancel restore", "border", G_CALLBACK(release_restore), p);
    GtkWidget *button = action(bar, "Write original paths", "primary", G_CALLBACK(restore_now), p);
    g_object_set_data_full(G_OBJECT(button), "subtree", g_strdup(subtree), g_free);
    g_object_set_data_full(G_OBJECT(button), "archive", g_strdup(from), g_free);
    g_object_set_data_full(G_OBJECT(button), "source", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(button), "to", g_strdup(to), g_free);
    cc_review_choices(bar, cancel, button);
}

static void restore_check(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    const char *from = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    const char *id = gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "source"));
    const char *to = gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "to"));
    GtkWidget *source = g_object_get_data(G_OBJECT(p->box), "source");
    GtkWidget *folder = g_object_get_data(G_OBJECT(p->box), "to");
    GtkWidget *branch = g_object_get_data(G_OBJECT(p->box), "subtree");
    const char *subtree = restore_path(p);
    g_auto(GStrv) parts = g_strsplit(subtree, "/", -1);
    gboolean invalid = FALSE;
    for (guint i = 0; parts[i]; i++)
        invalid |= !*parts[i] || !strcmp(parts[i], ".") || !strcmp(parts[i], "..");
    cc_field_problem(p->entry, g_path_is_absolute(from) ? NULL : "Choose an absolute archive path.");
    cc_field_problem(source, g_uuid_string_is_valid(id) ? NULL :
                             "Select an original above or enter its full source UUID.");
    cc_field_problem(branch, invalid ? "Use a relative path without empty, . or .. components." : NULL);
    cc_field_problem(folder, g_path_is_absolute(to) ? NULL : "Choose an absolute restore path.");
    GtkWidget *first = !g_path_is_absolute(from) ? p->entry : !g_uuid_string_is_valid(id) ?
                        source : invalid ? branch : !g_path_is_absolute(to) ? folder : NULL;
    if (first) {
        gtk_widget_grab_focus(first);
        return;
    }
    g_object_set_data_full(G_OBJECT(p->box), "archive-checked", g_strdup(from), g_free);
    g_object_set_data_full(G_OBJECT(p->box), "source-checked", g_strdup(id), g_free);
    g_object_set_data_full(G_OBJECT(p->box), "to-checked", g_strdup(to), g_free);
    g_object_set_data_full(G_OBJECT(p->box), "subtree-checked", g_strdup(subtree), g_free);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    request(p->desk, p, restore_ready, "restore-check", from, id, to, *subtree ? subtree : NULL,
            NULL);
}

static void loss_total(GtkWidget *box, const char *name, struct cc_read_total total)
{
    g_autofree char *bytes = g_format_size_full(total.bytes, G_FORMAT_SIZE_IEC_UNITS);
    caption(box, "strong", "%s    /    %" PRIu64 " groups    /    %s", name, total.count, bytes);
}

static void loss_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    if (error || !reply || reply->kind != CC_REVIEW_LOSS || strcmp(reply->snapshot, d->snapshot) ||
        !g_object_get_data(G_OBJECT(p->box), "exposure")) {
        g_object_set_data(G_OBJECT(p->box), "exposure", NULL);
        caption(box, "gold", "%s", error ? error : "Repeat the simulation for this project.");
        return;
    }
    const struct cc_loss_review *loss = &reply->loss;
    char **ids = g_object_get_data(G_OBJECT(p->box), "loss-scope");
    g_autoptr(GString) names = g_string_new("Simulated loss    /    ");
    for (guint i = 0; ids && ids[i]; ++i) {
        char **s = lookup(d, ids[i]);
        g_string_append_printf(names, "%s%s", i ? ", " : "", s ? s[label] : ids[i]);
    }
    caption(box, "strong", "Population    /    %s",
            (char *)g_object_get_data(G_OBJECT(p->box), "loss-population"));
    caption(box, "strong", "%s", names->str);
    loss_total(box, "Distinct nonempty content", loss->total);
    loss_total(box, "No remaining source", loss->lost);
    loss_total(box, "Fewer sources remaining", loss->reduced);
    loss_total(box, "Unaffected", loss->unaffected);
    loss_total(box, "At risk and already planned", loss->planned);
    loss_total(box, "Still at risk after a successful copy", loss->outside);
    caption(box, "gold",
            "Unverified files    %" PRIu64 " on removed sources    /    %" PRIu64
            " on remaining sources", loss->removed_pending, loss->remaining_pending);
    if (*loss->archive) {
        g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(loss->checked);
        g_autofree char *when = stamp ? g_date_time_format(stamp, "%F %T %Z") : NULL;
        caption(box, "mint", "Archive %s · checked %s · %" PRIu64 " pending records excluded",
                loss->archive, when ? when : "Unknown", loss->pending_ops);
        loss_total(box, "No remaining source, bytes verified in archive", loss->verified);
        loss_total(box, "No remaining source or verified archive copy", loss->exposed);
    } else {
        caption(box, "sub", "Archive coverage unknown. Planned files still require verification.");
    }
    cc_loss_groups(p, box, loss);
}

static void simulate(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    if (d->busy || d->loading) {
        message(d, "Wait for pending operations before simulating loss.");
        return;
    }
    GtkWidget *checks = g_object_get_data(G_OBJECT(button), "checks");
    g_autoptr(GPtrArray) args = g_ptr_array_new();
    g_ptr_array_add(args, d->cli);
    g_ptr_array_add(args, "exposure");
    g_ptr_array_add(args, d->project);
    GtkEditable *target = g_object_get_data(G_OBJECT(button), "archive-root");
    if (target) {
        const char *path = gtk_editable_get_text(target);
        if (!g_path_is_absolute(path)) {
            message(d, "Enter the bound archive root.");
            return;
        }
        g_ptr_array_add(args, "--verify");
        g_ptr_array_add(args, (gpointer)path);
    }
    guint start = args->len;
    if (checks) {
        for (GtkWidget *w = gtk_widget_get_first_child(checks); w;
             w = gtk_widget_get_next_sibling(w))
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(w)))
                g_ptr_array_add(args, g_object_get_data(G_OBJECT(w), "uuid"));
        if (args->len == start) {
            message(d, "Select the sources to simulate losing.");
            return;
        }
    }
    guint end = args->len;
    if (!cc_loss_population(p, args))
        return;
    g_ptr_array_add(args, NULL);
    GStrv ids = g_new0(char *, end - start + 1);
    for (guint i = start; i < end; ++i)
        ids[i - start] = g_strdup(g_ptr_array_index(args, i));
    g_object_set_data_full(G_OBJECT(p->box), "loss-scope", ids, (GDestroyNotify)g_strfreev);
    g_object_set_data_full(G_OBJECT(p->box), "loss-root",
                           target ? g_strdup(gtk_editable_get_text(target)) : NULL, g_free);
    submit(d, p, loss_result, (const char **)args->pdata);
}

static void archive_checked(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    (void)lines;
    GObject *obj = G_OBJECT(p->box);
    GtkWidget *box = g_object_get_data(obj, "report");
    clear_box(box);
    const struct cc_maintenance_reply *reply = g_object_get_data(obj, "maintenance-reply");
    if (error || !reply || (reply->kind != CC_MAINT_VERIFY && reply->kind != CC_MAINT_AUDIT) ||
        strcmp(reply->target, gtk_editable_get_text(GTK_EDITABLE(p->entry))) ||
        (reply->kind == CC_MAINT_AUDIT &&
         strcmp(reply->scope, gtk_editable_get_text(g_object_get_data(obj, "audit-scope"))))) {
        caption(box, "gold", "%s", error ? error : "Check the selected archive and scope again.");
        return;
    }
    g_autofree char *target_path = cc_display_path(reply->target);
    if (reply->kind == CC_MAINT_AUDIT) {
        g_autofree char *scope = cc_display_path(reply->scope);
        caption(box, "mint", "Recorded outputs verified    /    %s    /    %s", target_path,
                *scope ? scope : "All recorded outputs");
    } else
        caption(box, "mint", "Archive database verified    /    %s", target_path);
    caption(box, "mono", "Archive %s    /    %" PRIu64 " records checked", reply->uuid,
            reply->placements);
    caption(box, "sub", "Use Verify migration to check the approved plan for missing outputs.");
}

static void run(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *cmd = g_object_get_data(G_OBJECT(button), "command");
    if (d->busy) {
        message(d, "Wait until the current operation finishes");
        return;
    }
    if (p->type == archive) {
        const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
        const char *scope =
            gtk_editable_get_text(g_object_get_data(G_OBJECT(p->box), "audit-scope"));
        if (*path) {
            cc_release_restore(p, NULL);
            clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
            request(d, p, archive_checked, cmd, path,
                    !strcmp(cmd, "audit") && *scope ? scope : NULL, NULL);
        } else
            message(d, "Choose an archive root first.");
    } else if (p->type == output) {
        if (!strcmp(cmd, "validate")) {
            if (d->loading) {
                message(d, "Wait for the project to refresh before validation.");
                return;
            }
            GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "validation");
            clear_box(box);
            caption(box, "sub", "Validating the current plan…");
            request(d, p, validated, "validate", d->project, NULL);
        } else if (!strcmp(cmd, "undo") || !strcmp(cmd, "redo")) {
            request(d, NULL, changed, cmd, d->project, NULL);
        }
    }
}

static GtkWidget *command(GtkWidget *box, struct page *p, const char *name, const char *cmd)
{
    GtkWidget *button = action(box, name, "border", G_CALLBACK(run), p);
    g_object_set_data(G_OBJECT(button), "command", (gpointer)cmd);
    return button;
}

static void more_placements(struct page *p, GtkWidget *list, guint64 first);

static void plan_rows(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    GtkWidget *box = p->content;
    GtkWidget *list = cc_rows_fetched(p);
    const struct cc_review_reply *reply = g_object_get_data(G_OBJECT(p->box), "review-reply");
    if (error || !reply || reply->kind != CC_REVIEW_PLACEMENTS ||
        reply->placements.offset != (list ? cc_rows_requested(list) : 0) ||
        reply->placements.total != d->placements || reply->placements.approved != d->approved ||
        strcmp(reply->snapshot, d->snapshot)) {
        const char *why = error ? error : "The plan changed. Refresh placements.";
        if (list)
            cc_rows_problem(list, why);
        else
            caption(box, "gold", "%s", why);
        return;
    }
    const struct cc_placement_page *page = &reply->placements;
    if (!d->approved)
        gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(p->box), "validate"), TRUE);
    GtkWidget *batch = column(NULL, 10);
    for (size_t i = 0; i < page->length; ++i) {
        const struct cc_placement_row *entry = page->rows + i;
        g_autofree char *bytes = g_format_size_full(entry->bytes, G_FORMAT_SIZE_IEC_UNITS);
        g_autofree char *original = cc_display_path(entry->path);
        g_autofree char *display = cc_display_path(entry->dest);
        GtkWidget *group = column(batch, 5);
        gtk_widget_add_css_class(group, "card");
        GtkWidget *facts = row(group, 10);
        caption(facts, "small", "%s    ·    %" PRIu64 " original paths", bytes, entry->paths);
        if (entry->state == CC_PLACEMENT_NEW_FOLDER) {
            caption(group, "sub", "New output folder    /    Local owner    ·    Mode 0700");
        } else if (entry->state == CC_PLACEMENT_DRAFT) {
            char **s = lookup(d, entry->uuid);
            caption(group, "sub", "%s    /    %s", s ? s[label] : entry->uuid, original);
        } else {
            g_autofree char *owner = cc_display_path(entry->original_label);
            g_autofree char *supplier = entry->supplier_label ?
                cc_display_path(entry->supplier_label) : NULL;
            if (entry->state == CC_PLACEMENT_ALTERNATE)
                caption(facts, "mint", "Alternate available    /    %s", supplier);
            else if (entry->state == CC_PLACEMENT_SELECTED)
                caption(facts, "mint", "Source available    /    %s", supplier);
            else if (entry->state == CC_PLACEMENT_OFFLINE)
                caption(facts, "gold", "Offline    /    Connect %s", supplier);
            else if (entry->state == CC_PLACEMENT_REVIEW) {
                caption(facts, "gold", "No approved source matches. Review this item.");
                replacement_menu(group, p, entry->dest);
            } else if (entry->state == CC_PLACEMENT_MISSING)
                caption(facts, "gold", "Locate missing catalog");
            else
                caption(facts, "sub", "Approved folder");
            caption(group, "sub", "Approved    /    %s    /    %s    ·    Mode %04o", owner,
                    original, entry->mode);
        }
        GtkWidget *line = row(group, 6);
        stretch(caption(line, "mono", "%s", display));
        output_actions(line, p, entry->dest, NULL);
    }
    cc_rows_present(p, box, batch, page->total, more_placements);
}

static void more_placements(struct page *p, GtkWidget *list, guint64 first)
{
    (void)list;
    g_autofree char *start = g_strdup_printf("%" G_GUINT64_FORMAT, first);
    request(p->desk, p, plan_rows, "plan-details", p->desk->project, start, "100", NULL);
}

static void pin_path(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    g_auto(GStrv) parts = g_strsplit(path, "/", -1);
    if (g_path_is_absolute(path) || g_strv_contains((const gchar *const *)parts, "..") ||
        g_strv_contains((const gchar *const *)parts, ".") ||
        (*path && g_strv_contains((const gchar *const *)parts, "")) ||
        (parts[0] && !strcmp(parts[0], ".ccurate"))) {
        message(p->desk, "Use a relative folder inside the virtual output");
        return;
    }
    replace(&p->desk->dest, path);
    cc_update_destination(p->desk);
    message(p->desk, "Folder pinned for subsequent selections");
}

static void switch_output(GtkWidget *button, gpointer data)
{
    (void)button;
    struct page *p = data;
    p->output_details = !p->output_details;
    p->offset = 0;
    render(p);
}

static void execute(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (d->busy) {
        message(d, "Wait for the current job before copying.");
        return;
    }
    const char *reviewed = g_object_get_data(G_OBJECT(button), "checked-path");
    if (!reviewed || strcmp(path, reviewed)) {
        message(d, "Check the selected target again before starting");
        return;
    }
    gtk_widget_set_sensitive(gtk_widget_get_parent(button), FALSE);
    replace(&d->target, path);
    request(d, p, changed, "execute", d->project, path, NULL);
}

static void cancel_review(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    (void)button;
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    message(p->desk, "Destination released. Check the target again before copying.");
}

static void propose_location(GtkWidget *box, struct page *p, const char *path, const char *proposal)
{
    g_autofree char *display = cc_display_path(proposal);
    caption(box, "strong", "Verified bytes and metadata at /%s", display);
    caption(box, "sub", "Change the planned location, approve again and check this root again. "
                        "The existing file stays in place.");
    GtkWidget *line = row(box, 6);
    output_actions(line, p, path, "1");
    GtkMenuButton *menu = g_object_get_data(G_OBJECT(line), "output-edit");
    gtk_menu_button_set_label(menu, "Review planned move");
    GtkPopover *popover = gtk_menu_button_get_popover(menu);
    g_object_set_data_full(G_OBJECT(popover), "proposed-path", g_strdup(proposal), g_free);
}

/* The private stream carries the exact destination, source UUID, original
 * bytes, payload kind and optional verified location. Never reconstruct any
 * of them from the reason text or the filtered position. */
void cc_issue_actions(struct page *p, GtkWidget *box, const struct cc_issue_row *item)
{
    const char *path = item->path, *id = item->source, *original = item->original;
    gboolean file = item->action == CC_ISSUE_FILE;
    GtkWidget *line = row(box, 6);
    GtkWidget *find = action(line, "Find in plan", "border", G_CALLBACK(cc_show_placement), p);
    g_object_set_data_full(G_OBJECT(find), "output", g_strdup(path), g_free);
    if (*id) {
        char **s = lookup(p->desk, id);
        g_autofree char *name = cc_display_path(original);
        if (s) {
            GtkWidget *open = action(line, "Preview original", "border", G_CALLBACK(cc_preview_original), p);
            g_object_set_data_full(G_OBJECT(open), "source-id", g_strdup(id), g_free);
            g_object_set_data_full(G_OBJECT(open), "source-path", g_strdup(original), g_free);
        }
        caption(line, s ? "mono" : "gold", "%s    /    %s", s ? s[label] : id, name);
    }
    if (item->action == CC_ISSUE_RECORDED) {
        caption(box, "sub", "Recorded archive output. Inspect the archive before retrying. "
                            "This review cannot change its location.");
        return;
    }
    if (item->action == CC_ISSUE_RENAME) {
        g_autofree char *display = cc_display_path(item->proposal);
        GtkWidget *suggestion = caption(box, "mono", "Suggested output    /%s", display);
        gtk_label_set_selectable(GTK_LABEL(suggestion), TRUE);
        caption(box, "sub", "Edit the proposed path, review the impact and approve again. "
                            "Check this target again before copying.");
        GtkWidget *actions = row(box, 6);
        output_actions(actions, p, path, NULL);
        GtkMenuButton *menu = g_object_get_data(G_OBJECT(actions), "output-edit");
        gtk_menu_button_set_label(menu, "Resolve name");
        GtkPopover *popover = gtk_menu_button_get_popover(menu);
        g_object_set_data_full(G_OBJECT(popover), "proposed-path", g_strdup(item->proposal), g_free);
        return;
    }
    if (*item->proposal) {
        propose_location(box, p, path, item->proposal);
        return;
    }
    GtkWidget *actions = row(box, 6);
    output_actions(actions, p, path, NULL);
    if (file) {
        if (item->scope == CC_VALIDATION)
            replacement_menu(actions, p, path);
        GtkWidget *b = action(actions, "Review originals", "border", G_CALLBACK(inspect_originals), p);
        g_object_set_data_full(G_OBJECT(b), "dest", g_strdup(path), g_free);
    }
}

static void checked(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)lines;
    const struct cc_review_reply *r = g_object_get_data(G_OBJECT(p->box), "review-reply");
    const struct cc_preflight_review *v = r && r->kind == CC_REVIEW_PREFLIGHT ? &r->preflight : NULL;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    if (error || !v || !g_object_get_data(G_OBJECT(p->box), "checked-target")) {
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
        caption(box, "gold", "%s", error ? error : "The destination check is no longer available.");
        cc_issue_list(p, box);
        caption(box, "sub", "No target changes made. Choose an empty root or resolve the issues "
                            "and recheck this target.");
        GtkWidget *choices = row(box, 6);
        caption(choices, "sub", "Another destination");
        choose(choices, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        action(choices, "Recheck target", "border", G_CALLBACK(preflight), p);
        if (v && v->conflicts) {
            caption(box, "strong", "%zu conflicts", v->conflicts);
            link_view(box, d, output, NULL, "Review planned paths", "link");
            link_view(box, d, archive, NULL, "Inspect existing archive", "link");
        }
        return;
    }
    target_report(box, v);
    {
        /* Another tab can select a different default while this review runs.
         * Editing this page's entry invalidates its serial and checked handle. */
        const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
        caption(box, "strong", "Write the approved plan to %s?", path);
        caption(box, "sub", "The checked folder stays open. Release it before unmounting.");
        GtkWidget *buttons = row(box, 6);
        GtkWidget *release =
            action(buttons, "Release target", "border", G_CALLBACK(cancel_review), p);
        GtkWidget *start =
            action(buttons, "Start or resume copy", "primary", G_CALLBACK(execute), p);
        g_object_set_data_full(G_OBJECT(start), "checked-path", g_strdup(path), g_free);
        cc_review_choices(buttons, release, start);
    }
}

static void preflight(GtkWidget *button, gpointer data)
{
    struct page *p = data;
    struct desk *d = p->desk;
    (void)button;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(p->entry));
    if (!g_path_is_absolute(path)) {
        message(d, "Select an absolute path for the target");
        return;
    }
    if (d->busy || d->loading || !d->approved) {
        message(d, "Wait for pending changes and approve the plan before checking a destination.");
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
    clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
    replace(&d->target, path);
    request(d, p, checked, "preflight", d->project, d->target, NULL);
}

static void refresh(GtkWidget *button, gpointer data)
{
    (void)button;
    update_project(data);
}

void transfer(struct page *p)
{
    struct desk *d = p->desk;
    GtkWidget *box = p->content;
    g_autofree char *bytes = g_format_size_full(d->planned, G_FORMAT_SIZE_IEC_UNITS);
    if (p->type == analysis) {
        caption(p->header, "strong", "Analysis    /    Manual only");
        cc_manual_review(p, box);
        job_controls(p);
        caption(box, "small", "SIMULATE SOURCE LOSS    /    READ ONLY");
        cc_loss_picker(p, box);
        GtkWidget *checks = column(box, 4);
        for (guint i = 0; i < d->sources->len; ++i) {
            char **s = g_ptr_array_index(d->sources, i);
            GtkWidget *w = put(checks, gtk_check_button_new_with_label(s[label]), NULL);
            g_object_set_data_full(G_OBJECT(w), "uuid", g_strdup(s[uuid]), g_free);
        }
        GtkWidget *choices = row(box, 6);
        GtkWidget *simulate_btn =
            action(choices, "Simulate loss of selected sources", "border", G_CALLBACK(simulate), p);
        g_object_set_data(G_OBJECT(simulate_btn), "checks", checks);
        GtkWidget *bound = input(box, "Bound archive root", d->target);
        GtkWidget *measure = action(box, "Read archived files and simulate loss", "border",
                                    G_CALLBACK(simulate), p);
        gtk_widget_set_tooltip_text(measure, "Recheck the recorded bytes of every completed "
                                             "nonempty file in the bound archive.");
        g_object_set_data(G_OBJECT(measure), "checks", checks);
        g_object_set_data(G_OBJECT(measure), "archive-root", bound);
        source_order_controls(p, box);
    } else if (p->type == output) {
        stretch(caption(p->header, "gold", "VIRTUAL OUTPUT"));
        action(p->header, p->output_details ? "Folder tree" : "Placements", "border",
               G_CALLBACK(switch_output), p);
        link_view(p->header, d, jobs, NULL, "Copy jobs", "link");
        caption(box, "title", "%s", d->name);
        caption(box, "sub", "%" G_GUINT64_FORMAT " planned    /    %s    /    %s", d->placements,
                bytes, d->approved ? "Approved" : "Draft");
        GtkWidget *line = row(box, 6);
        p->entry = input(line, "Relative folder for F5", d->dest);
        action(line, "Pin folder", "border", G_CALLBACK(pin_path), p);
        output_folder_menu(row(box, 6), p);
        command(line, p, "Undo", "undo");
        command(line, p, "Redo", "redo");
        if (!d->placements)
            caption(box, "sub", "Choose source files and use F5 to add them.");
        else {
            if (d->unavailable)
                caption(box, "gold", "Locate missing catalogs before approval.");
            if (!d->approved) {
                GtkWidget *validate = command(box, p, "Validate plan", "validate");
                gtk_widget_set_sensitive(validate, FALSE);
                g_object_set_data(G_OBJECT(p->box), "validate", validate);
                g_object_set_data(G_OBJECT(p->box), "validation", column(box, 6));
            }
            if (p->output_details) {
                p->offset = 0;
                request(d, p, plan_rows, "plan-details", d->project, "0", "100", NULL);
            } else
                output_tree(p);
        }
        return;
    } else if (p->type == archive) {
        caption(p->header, "strong", "Archive");
        job_controls(p);
        caption(box, "title", "Inspect a physical destination");
        GtkWidget *line = row(box, 6);
        p->entry = input(line, "Archive root", d->target);
        choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        cc_field_hint(box, p->entry);
        inventory_button(box, p);
        cc_index_controls(box, p);
        if (d->project && *d->project) {
            archive_comparison(box, p);
            cc_archive_management(box, p);
            if (d->approved) {
                action(box, "Verify migration", "primary", G_CALLBACK(verify_migration), p);
            } else {
                caption(box, "gold", "Approve a plan to check migration completeness.");
            }
        }
        GtkWidget *verify = command(box, p, "Verify archive database", "archive-verify");
        g_object_set_data(G_OBJECT(verify), "palette-verifyarchive", GINT_TO_POINTER(1));
        GtkWidget *limit = input(box, "Optional archive-relative path for payload audit", NULL);
        g_object_set_data(G_OBJECT(p->box), "audit-scope", limit);
        GtkWidget *audit = command(box, p, "Audit recorded outputs", "audit");
        g_object_set_data(G_OBJECT(p->box), "audit-action", audit);
        action(box, "Schedule verification", "border", G_CALLBACK(open_schedule), p);
        caption(box, "sub", "Audit covers only recorded operations within the selected scope.");
        g_object_set_data(G_OBJECT(p->box), "report", column(box, 6));
        g_signal_connect(p->entry, "changed", G_CALLBACK(root_edited), p);
#ifdef G_OS_UNIX
        caption(box, "small", "EXPORT PROVENANCE    /    NEW FILE ONLY");
        line = row(box, 6);
        GtkWidget *file = input(line, "Report outside the archive", NULL);
        choose(line, file, GTK_FILE_CHOOSER_ACTION_SAVE);
        const char *formats[] = {"csv", "html", "jsonl"};
        for (guint i = 0; i < G_N_ELEMENTS(formats); i++) {
            g_autofree char *title = g_strdup_printf("Export %s", formats[i]);
            GtkWidget *btn = action(line, title, "border", G_CALLBACK(export_clicked), p);
            g_object_set_data(G_OBJECT(btn), "file", file);
            g_object_set_data(G_OBJECT(btn), "format", (gpointer)formats[i]);
        }
#endif
        caption(box, "small", "RESTORE ONE SOURCE    /    SEPARATE WORKING FOLDER");
        GtkWidget *source = input(box, "Source UUID or select an original above", NULL);
        cc_field_hint(box, source);
        GtkWidget *raw = row(box, 6);
        caption(raw, "gold", "Escaped name. Original bytes will be restored.");
        action(raw, "Clear selection", "link", G_CALLBACK(clear_restore_selection), p);
        gtk_widget_set_visible(raw, FALSE);
        g_object_set_data(G_OBJECT(p->box), "raw-notice", raw);
        GtkWidget *subtree = input(box, "Optional original path or subtree to restore", NULL);
        cc_field_hint(box, subtree);
        g_object_set_data(G_OBJECT(p->box), "subtree", subtree);
        line = row(box, 6);
        GtkWidget *to = input(line, "Restore folder", NULL);
        choose(line, to, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        cc_field_hint(box, to);
        g_object_set_data(G_OBJECT(p->box), "source", source);
        g_object_set_data(G_OBJECT(p->box), "to", to);
        caption(box, "sub", "Restore the retained tree. Explicitly rejected names are omitted.");
        GtkWidget *all = gtk_check_button_new_with_label("Restore all original names");
        gtk_box_append(GTK_BOX(box), all);
        g_object_set_data(G_OBJECT(p->box), "all-originals", all);
        g_signal_connect(all, "toggled", G_CALLBACK(restore_edited), p);
        GtkWidget *available = gtk_check_button_new_with_label(
            "Restore only eligible paths and skip blocked subtrees");
        GtkWidget *owner = gtk_check_button_new_with_label(
            "Use my local account and destination group instead of recorded UID/GID");
        gtk_box_append(GTK_BOX(box), available);
        gtk_box_append(GTK_BOX(box), owner);
        g_object_set_data(G_OBJECT(p->box), "available-only", available);
        g_object_set_data(G_OBJECT(p->box), "local-owner", owner);
        g_signal_connect(available, "toggled", G_CALLBACK(restore_edited), p);
        g_signal_connect(owner, "toggled", G_CALLBACK(restore_edited), p);
        g_signal_connect(source, "changed", G_CALLBACK(restore_edited), p);
        g_signal_connect(subtree, "changed", G_CALLBACK(restore_edited), p);
        g_signal_connect(to, "changed", G_CALLBACK(restore_edited), p);
        action(line, "Check restore", "border", G_CALLBACK(restore_check), p);
        return;
    } else {
        g_object_set_data(G_OBJECT(p->box), "checked-target", NULL);
        stretch(caption(p->header, "strong", "Copy jobs    /    %s",
                        d->approved ? "Approved" : "Draft"));
        action(p->header, "Refresh sources", "link", G_CALLBACK(refresh), d);
        job_controls(p);
        caption(box, "title", "%s planned", bytes);
        action(box, "Offline progress    /    Pending paths and last copy record", "border",
               G_CALLBACK(read_local), p);
        if (d->approved) {
            GtkWidget *line = row(box, 6);
            p->entry = input(line, "Physical destination root", d->target);
            choose(line, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
            action(line, "Check target", "primary", G_CALLBACK(preflight), p);
#ifndef G_OS_WIN32
            GtkWidget *names = gtk_check_button_new_with_label(
                "Check portable names for Windows and case-insensitive volumes");
            gtk_check_button_set_active(GTK_CHECK_BUTTON(names), p->portable_names);
            gtk_widget_set_tooltip_text(names, "Check for case and Unicode conflicts, reserved "
                                               "names and invalid bytes. Originals stay intact.");
            put(box, names, NULL);
            g_signal_connect(names, "toggled", G_CALLBACK(target_names_toggled), p);
#endif
            action(box, "Inspect queue    /    Remaining files and eligible sources", "border",
                   G_CALLBACK(check_queue), p);
            source_order_controls(p, box);
            action(box, "Verify migration    /    Plan, archive and physical files", "border",
                   G_CALLBACK(verify_migration), p);
        } else {
            link_view(box, d, output, NULL, "Review and approve the virtual output", "link");
        }
        caption(box, "sub",
                "If a source is missing, reconnect it, refresh sources and check again.");
        GtkWidget *verify = action(box, "Verify project database", "border",
                                   G_CALLBACK(verify_project), p);
        g_object_set_data(G_OBJECT(verify), "palette-verifyproject", GINT_TO_POINTER(1));
        g_object_set_data(G_OBJECT(p->box), "report", column(box, 6));
        if (p->entry)
            g_signal_connect(p->entry, "changed", G_CALLBACK(root_edited), p);
        cc_activity_controls(p, box);
        cc_job_attention(p);
        return;
    }
    g_object_set_data(G_OBJECT(p->box), "report", column(box, 6));
}
