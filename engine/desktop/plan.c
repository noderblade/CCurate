#include "ccurate/plan_check.h"
#include <inttypes.h>
#include "row_window.h"
#include "confirmation.h"
#include "order_watch.h"
#include "replacement.h"
#include "issues.h"
#include "exposure.h"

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

static void checkpoint_totals(GtkWidget *box, const char *line)
{
    g_auto(GStrv) summary = line ? fields(line, 9) : NULL;
    if (!summary || strcmp(summary[0], "states"))
        return;
    const char *categories[] = {"Recorded finished", "Waiting for a source or child files",
                                "Pending verification", "Uncertain or failed"};
    for (guint i = 0; i < G_N_ELEMENTS(categories); ++i) {
        const char *count = summary[2 * i + 1];
        g_autofree char *size = size_text(summary[2 * i + 2]);
        GtkWidget *item = row(box, 6);
        stretch(caption(item, "sub", "%s", categories[i]));
        caption(item, i && strcmp(count, "0") ? "gold" : "mono", "%s items    /    %s", count, size);
    }
}

static void local_evidence(struct desk *d, struct page *p, char **lines, const char *error)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    if (!cc_rows_fetched(p))
        clear_box(box);
    g_auto(GStrv) result = !error && lines[0] ? fields(lines[0], 12) : NULL;
    if (!result || strcmp(result[0], "history")) {
        caption(box, "gold", "%s", error ? error : "No local copy evidence.");
        return;
    }
    guint64 planned = g_ascii_strtoull(result[5], NULL, 10);
    guint64 count = g_ascii_strtoull(result[7], NULL, 10) + g_ascii_strtoull(result[9], NULL, 10) +
                    g_ascii_strtoull(result[11], NULL, 10);
    if (!cc_rows_fetched(p)) {
        g_object_set_data_full(G_OBJECT(box), "queue-state", g_strdup(lines[0]), g_free);
        g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(g_ascii_strtoll(result[2], NULL, 10));
        g_autofree char *when = stamp ? g_date_time_format(stamp, "%Y-%m-%d %H:%M:%S %Z") : NULL;
        caption(box, "small", "LAST LOCAL COPY RECORD    /    %s", when ? when : "Unknown date");
        caption(box, "mono", "Archive    %s    /    %s", result[1], result[4]);
        if (strcmp(result[3], "same-revision")) {
            caption(box, "gold", "These totals belong to an earlier project revision.");
        }
        guint64 bytes = g_ascii_strtoull(result[6], NULL, 10);
        guint64 recorded = g_ascii_strtoull(result[8], NULL, 10) + g_ascii_strtoull(result[10], NULL, 10);
        caption(box, "strong", "%" G_GUINT64_FORMAT " of %" G_GUINT64_FORMAT " placements recorded",
                count, planned);
        caption(box, "sub", "%s copied    /    %s reused    /    %s folders", result[7], result[9], result[11]);
        caption(box, "sub", "%" G_GUINT64_FORMAT " unfinished    /    %" G_GUINT64_FORMAT " bytes remaining",
                planned - count, bytes - recorded);
        checkpoint_totals(box, lines[1]);
        cc_checkpoint_phase(box, result[4]);
        caption(box, "gold", "Historical evidence only. Reconnect and verify the current migration.");
        if (count == planned || strcmp(result[3], "same-revision")) {
            return;
        }
        if (d->approved && p->entry)
            cc_waiting_actions(p, box, NULL);
        caption(box, "small", "UNFINISHED AT LAST CHECKPOINT");
        caption(box, "sub", "Sources listed at approval. Check their current eligibility before copying.");
    } else if (g_strcmp0(lines[0], g_object_get_data(G_OBJECT(box), "queue-state"))) {
        cc_rows_problem(cc_rows_fetched(p), "The queue changed. Check its current state again.");
        caption(box, "gold", "The queue changed. Check its current state again.");
        return;
    }
    GtkWidget *batch = column(NULL, 10);
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 7);
        if (!entry || strcmp(entry[0], "unfinished")) {
            continue;
        }
        g_autofree char *size = size_text(entry[2]);
        g_autofree char *display = cc_display_path(entry[1]);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 10);
        stretch(caption(line, "mono", "%s", display));
        caption(line, "sub", "%s", size);
        caption(record, "gold", "%s", entry[3]);
        if (*entry[5]) {
            g_autofree char *path = cc_display_path(entry[6]);
            char **source = lookup(d, entry[5]);
            GtkWidget *donor = row(record, 8);
            stretch(caption(donor, "mono", "Supplier    %s    /    %s    /    %s",
                            source ? source[label] : "Unavailable", entry[5], path));
            GtkWidget *review = action(donor, "Review originals", "border",
                                       G_CALLBACK(inspect_originals), p);
            g_object_set_data_full(G_OBJECT(review), "dest", g_strdup(entry[1]), g_free);
        }
        if (*entry[4]) {
            g_auto(GStrv) ids = g_strsplit(entry[4], ",", -1);
            GtkWidget *options = row(record, 8);
            for (guint j = 0; ids[j]; ++j) {
                char **source = lookup(d, ids[j]);
                if (!source) {
                    caption(options, "sub", "%s", ids[j]);
                    continue;
                }
                g_autofree char *name = g_strdup_printf("%s    %s    %.8s",
                    *source[root] ? "Inspect" : "Locate", source[label], ids[j]);
                GtkWidget *jump = link_view(options, d, scan, ids[j], name, "link");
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
    if (!cc_rows_fetched(p))
        clear_box(box);
    g_auto(GStrv) result = !error && lines[0] ? fields(lines[0], 11) : NULL;
    if (!result || strcmp(result[0], "job")) {
        caption(box, "gold", "%s", error ? error : "Cannot read the copy queue");
        return;
    }
    guint64 total = g_ascii_strtoull(result[5], NULL, 10) + g_ascii_strtoull(result[7], NULL, 10);
    if (!cc_rows_fetched(p)) {
        g_object_set_data_full(G_OBJECT(box), "queue-state", g_strdup(lines[0]), g_free);
        caption(box, "small", "COPY QUEUE    /    RECORDED OPERATIONS ONLY");
        caption(box, "sub", "No payload reads. Use Verify migration to confirm physical files.");
        const char *labels[] = {"Planned", "Recorded", "Pending", "Conflicts", "Outside plan"};
        for (guint i = 0; i < G_N_ELEMENTS(labels); ++i) {
            const char *count = result[i * 2 + 1];
            g_autofree char *bytes = size_text(result[i * 2 + 2]);
            GtkWidget *line = row(box, 12);
            stretch(caption(line, i >= 2 && strcmp(count, "0") ? "gold" : "sub", "%s", labels[i]));
            caption(line, "mono", "%s items    /    %s", count, bytes);
        }
        gboolean suppliers = FALSE;
        char **next_source = NULL;
        guint64 most = 0;
        for (guint i = 1; lines[i]; ++i) {
            g_auto(GStrv) entry = fields(lines[i], 4);
            if (!entry || strcmp(entry[0], "supplier"))
                continue;
            if (!suppliers) {
                caption(box, "small", "POTENTIAL SUPPLIERS    /    COUNTS MAY OVERLAP");
                suppliers = TRUE;
            }
            char **s = lookup(d, entry[1]);
            g_autofree char *size = size_text(entry[3]);
            GtkWidget *line = row(box, 10);
            if (s)
                stretch(link_view(line, d, scan, s[uuid], s[label], "link"));
            else
                stretch(caption(line, "mono", "%s", entry[1]));
            const char *state = binding_conflict(s) ? "Mount conflict"
                                : s && *s[root]     ? "Bound"
                                                    : "Offline";
            caption(line, "sub", "%s    /    %s items    /    %s", state, entry[2], size);
            cc_source_reads(line, p, entry[1], "Affected outputs");
            if (s && (!*s[root] || binding_conflict(s))) {
                link_view(line, d, scan, s[uuid], "Locate", "link");
                if (*s[note]) {
                    caption(box, "sub", "%s", s[note]);
                }
                guint64 available = g_ascii_strtoull(entry[3], NULL, 10);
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
    } else if (g_strcmp0(lines[0], g_object_get_data(G_OBJECT(box), "queue-state"))) {
        cc_rows_problem(cc_rows_fetched(p), "The queue changed. Check its current state again.");
        caption(box, "gold", "The queue changed. Check its current state again.");
        return;
    }
    GtkWidget *batch = column(NULL, 10);
    for (guint i = 1; lines[i]; ++i) {
        g_auto(GStrv) entry = fields(lines[i], 5);
        if (!entry || strcmp(entry[0], "pending"))
            continue;
        g_autofree char *size = size_text(entry[2]);
        GtkWidget *record = column(batch, 5);
        GtkWidget *line = row(record, 10);
        g_autofree char *display = cc_display_path(entry[1]);
        const char *status = !strcmp(entry[3], "new")      ? "Pending"
                             : !strcmp(entry[3], "intent") ? "Started, awaiting verification"
                             : !strcmp(entry[3], "ready")  ? "Staged, verify publication"
                                                           : "Approval conflict";
        stretch(caption(line, "mono", "%s", display));
        caption(line, "sub", "%s", size);
        caption(line, "gold", "%s", status);
        if (*entry[4]) {
            g_auto(GStrv) ids = g_strsplit(entry[4], ",", -1);
            g_autoptr(GString) names = g_string_new("Eligible    /    ");
            for (guint j = 0; ids[j]; ++j) {
                char **s = lookup(d, ids[j]);
                g_string_append_printf(names, "%s%s", j ? ", " : "", s ? s[label] : ids[j]);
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

static void report(struct desk *d, struct page *p, char **lines, const char *error)
{
    (void)d;
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    clear_box(box);
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    const char *checked_scope = g_object_get_data(G_OBJECT(p->box), "audit-description");
    caption(box, "mint", "%s", checked_scope ? checked_scope : "Completed");
    if (checked_scope)
        caption(box, "sub", "Use Verify migration to check the approved plan for missing outputs.");
    for (int i = 0; lines[i] && i < 1004; i++) {
        g_auto(GStrv) entry = fields(lines[i], 1);
        if (!entry)
            continue;
        size_t n = g_strv_length(entry);
        if (n == 2 && !strcmp(entry[0], "reuse")) {
            g_autofree char *display = cc_display_path(entry[1]);
            caption(box, "mint", "Existing match    /%s", display);
        } else if (n == 6 && !strcmp(entry[0], "example")) {
            char **s = lookup(d, entry[4]);
            g_autofree char *bytes = size_text(entry[3]);
            g_autofree char *name = g_utf8_make_valid(entry[5], -1);
            caption(box, "mono", "%s    %s    %s    /    %s", entry[1], bytes,
                    s ? s[label] : entry[4], name);
        } else if (n == 3 && !strcmp(entry[0], "unverified")) {
            caption(box, "gold",
                    "Unverified files    %s on removed sources    /    %s on remaining sources",
                    entry[1], entry[2]);
        } else if (n == 4 && !strcmp(entry[0], "archive")) {
            g_autoptr(GDateTime) stamp = g_date_time_new_from_unix_local(
                g_ascii_strtoll(entry[2], NULL, 10));
            g_autofree char *when = stamp ? g_date_time_format(stamp, "%F %T %Z") : NULL;
            caption(box, "mint", "Archive %s · checked %s · %s pending records excluded",
                    entry[1], when ? when : "Unknown", entry[3]);
        } else if (n == 2 && !strcmp(entry[0], "archive")) {
            caption(box, "sub",
                    "Archive coverage unknown. Planned files still require verification.");
        } else if (n == 3 && strcmp(entry[0], "review")) {
            g_autofree char *bytes = size_text(entry[2]);
            const char *name = entry[0];
            if (!strcmp(name, "lost"))
                name = "No remaining source";
            if (!strcmp(name, "lost-after-plan"))
                name = "Still at risk after a successful copy";
            if (!strcmp(name, "verified-lost")) {
                name = "No remaining source, bytes verified in archive";
            }
            if (!strcmp(name, "lost-after-verified")) {
                name = "No remaining source or verified archive copy";
            }
            if (!strcmp(name, "planned-lost"))
                name = "At risk and already planned";
            if (!strcmp(name, "reduced"))
                name = "Fewer sources remaining";
            caption(box, "strong", "%s    /    %s files    /    %s", name, entry[1], bytes);
        } else {
            g_autofree char *line = g_strjoinv("    /    ", entry);
            g_autofree char *safe = g_utf8_make_valid(line, -1);
            caption(box, "mono", "%s", safe);
        }
    }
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
    if (strcmp(subtree, restore_path(p)) ||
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
static void restore_edited(GtkEditable *entry, gpointer data)
{
    (void)entry;
    struct page *p = data;
    GObject *obj = G_OBJECT(p->box);
    GtkWidget *report = g_object_get_data(obj, "report");
    GtkWidget *first = gtk_widget_get_first_child(report);
    if (!first)
        return;
    if (g_object_get_data(G_OBJECT(first), "check-progress")) {
        ++p->serial;
        stop_directory(p);
    } else if (!g_object_get_data(G_OBJECT(first), "restore-review")) {
        return;
    }
    g_object_set_data(obj, "checked-target", NULL);
    clear_box(report);
    caption(report, "sub", "Restore selection changed. Check the original paths again.");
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
    guint64 paths = 0;
    gboolean complete = FALSE;
    for (char **s = lines; s && *s; ++s) {
        g_auto(GStrv) f = fields(*s, 1);
        if (!f)
            continue;
        if (!strcmp(f[0], "restore-summary") && g_strv_length(f) == 10) {
            g_autofree char *size = size_text(f[4]);
            caption(box, "strong", "Restore preview    /    Files %s    /    Empty %s    /    Folders %s",
                    f[1], f[3], f[2]);
            caption(box, "mono", "Payload to write    %s    /    %s bytes", size, f[4]);
            caption(box, error ? "gold" : "sub",
                    "%s unavailable    /    %s path conflicts    /    %s unsupported metadata",
                    f[5], f[6], f[7]);
            if (strcmp(f[8], "0"))
                caption(box, "gold", "%s paths keep recorded-only attributes or use local ownership.",
                        f[8]);
            if (strcmp(f[9], "0"))
                caption(box, "small", "ISSUES    /    %s EXAMPLES    /    ORIGINAL → ARCHIVE", f[9]);
            paths = g_ascii_strtoull(f[1], NULL, 10) + g_ascii_strtoull(f[2], NULL, 10);
            complete = paths > 0;
        } else if (!strcmp(f[0], "restore-retention") && g_strv_length(f) == 7) {
            caption(box, "strong", "%s    /    %s files    /    %s folders    /    %s bytes",
                    !strcmp(f[1], "all") ? "All original names" : "Retained tree", f[2], f[3], f[4]);
            if (strcmp(f[5], "0")) {
                caption(box, "gold", "%s rejected names omitted    /    %s bytes", f[5], f[6]);
                paths += g_ascii_strtoull(f[5], NULL, 10);
                complete = TRUE;
            }
        } else if (!strcmp(f[0], "restore-policy") && g_strv_length(f) == 4) {
            caption(box, "gold", "%s paths eligible    /    %s skipped    /    Owner: %s",
                    f[1], f[2], f[3]);
        } else if (g_str_has_prefix(f[0], "Available bytes    ")) {
            caption(box, "sub", "%s. Allow extra space for metadata and rounding.", f[0]);
        }
    }
    for (char **s = lines; s && *s; ++s) {
        g_auto(GStrv) f = fields(*s, 4);
        if (!f || strcmp(f[0], "restore-issue"))
            continue;
        g_autofree char *path = cc_display_path(f[2]);
        g_autofree char *recorded = cc_display_path(f[3]);
        caption(box, "gold", "%s    /    %s → %s", f[1], path, recorded);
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
    g_object_set_data(G_OBJECT(p->box), "audit-description", NULL);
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

static void loss_result(struct desk *d, struct page *p, char **lines, const char *error)
{
    report(d, p, lines, error);
    if (error) {
        return;
    }
    GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
    char **ids = g_object_get_data(G_OBJECT(p->box), "loss-scope");
    g_autoptr(GString) names = g_string_new("Simulated loss    /    ");
    for (guint i = 0; ids && ids[i]; ++i) {
        char **s = lookup(d, ids[i]);
        g_string_append_printf(names, "%s%s", i ? ", " : "", s ? s[label] : ids[i]);
    }
    caption(box, "strong", "Population    /    %s",
            (char *)g_object_get_data(G_OBJECT(p->box), "loss-population"));
    caption(box, "strong", "%s", names->str);
    cc_loss_groups(p, box, lines);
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
            g_autofree char *summary =
                !strcmp(cmd, "audit")
                    ? g_strdup_printf("Recorded outputs verified    /    %s    /    %s", path,
                                      *scope ? scope : "All recorded outputs")
                    : g_strdup_printf("Archive database verified    /    %s", path);
            g_object_set_data_full(G_OBJECT(p->box), "audit-description", g_steal_pointer(&summary),
                                   g_free);
            clear_box(g_object_get_data(G_OBJECT(p->box), "report"));
            request(d, p, report, cmd, path, !strcmp(cmd, "audit") && *scope ? scope : NULL, NULL);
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
    GtkWidget *box = p->content;
    if (error) {
        caption(box, "gold", "%s", error);
        return;
    }
    if (!d->approved)
        gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(p->box), "validate"), TRUE);
    GtkWidget *batch = column(NULL, 10);
    for (char **item = lines; *item; item++) {
        g_auto(GStrv) entry = fields(*item, 6);
        if (!entry || strcmp(entry[0], "item"))
            continue;
        char **s = lookup(d, entry[3]);
        g_autofree char *bytes = size_text(entry[2]);
        GtkWidget *group = column(batch, 5);
        gtk_widget_add_css_class(group, "card");
        GtkWidget *facts = row(group, 10);
        caption(facts, "small", "%s    ·    %s original paths", bytes, entry[5]);
        if (entry[6] && !strcmp(entry[6], "new-folder")) {
            caption(group, "sub", "New output folder    /    Local owner    ·    Mode 0700");
        } else if (g_strv_length(entry) >= 11) {
            const char *state = entry[6];
            if (!strcmp(state, "alternate"))
                caption(facts, "mint", "Alternate available    /    %s", entry[10]);
            else if (!strcmp(state, "selected"))
                caption(facts, "mint", "Source available    /    %s", entry[10]);
            else if (!strcmp(state, "offline"))
                caption(facts, "gold", "Offline    /    Connect %s", entry[10]);
            else if (!strcmp(state, "review")) {
                caption(facts, "gold", "No approved source matches. Review this item.");
                replacement_menu(group, p, entry[1]);
            } else if (!strcmp(state, "missing"))
                caption(facts, "gold", "Locate missing catalog");
            else
                caption(facts, "sub", "Approved folder");
            caption(group, "sub", "Approved    /    %s    /    %s    ·    Mode %s", entry[7],
                    entry[4], entry[8]);
        } else {
            caption(group, "sub", "%s    /    %s", s ? s[label] : entry[3], entry[4]);
        }
        GtkWidget *line = row(group, 6);
        g_autofree char *display = g_utf8_make_valid(entry[1], -1);
        stretch(caption(line, "mono", "%s", display));
        output_actions(line, p, entry[1], NULL);
    }
    cc_rows_present(p, box, batch, d->placements, more_placements);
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
    report(d, p, lines, error);
    if (error) {
        GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
        cc_issue_list(p, box);
        caption(box, "sub", "No target changes made. Choose an empty root or resolve the issues "
                            "and recheck this target.");
        GtkWidget *choices = row(box, 6);
        caption(choices, "sub", "Another destination");
        choose(choices, p->entry, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        action(choices, "Recheck target", "border", G_CALLBACK(preflight), p);
        for (char **line = lines; line && *line; ++line) {
            g_auto(GStrv) entry = fields(*line, 2);
            if (entry && !strcmp(entry[0], "conflicts")) {
                caption(box, "strong", "%s conflicts", entry[1]);
                link_view(box, d, output, NULL, "Review planned paths", "link");
                link_view(box, d, archive, NULL, "Inspect existing archive", "link");
            }
        }
        return;
    }
    if (!error) {
        GtkWidget *box = g_object_get_data(G_OBJECT(p->box), "report");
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
