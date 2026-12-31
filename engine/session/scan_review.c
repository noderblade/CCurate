#include "ccurate/embedded.h"
#include "ccurate/links.h"
#include "ccurate/binding.h"
#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* Stable categories can be opened on an OS whose errno values differ.
 * The observation describes the last publication, not a live check. */
const char *cc_read_problem(const struct cc_entry *e)
{
    switch (e->read_issue) {
    case CC_READ_DENIED: return "Access denied. Check read permission.";
    case CC_READ_MISSING: return "Missing at open. Refresh the containing folder.";
    case CC_READ_OPEN: return "Open failed. Check the source and retry.";
    case CC_READ_BUSY: return "Locked by another process. Close the writer and retry.";
    case CC_READ_LOCK: return "Shared lock failed. Check file system locking.";
    case CC_READ_CHANGED: return "Changed during reading. Wait for writes to finish.";
    case CC_READ_DATA: return "Read or hashing failed. Check the source and retry.";
    case CC_READ_LENGTH: return "Read length differs from the observed size.";
    case CC_READ_STAT: return "Could not recheck file attributes. Check the mount.";
    default: return e->kind == CC_DIR ? "Folder" : e->verified ? "Verified" : "Unverified";
    }
}

const char *cc_attribute_problem(const struct cc_entry *e)
{
    if (e->meta_flags & CC_META_NO_XATTR) {
        return "Extended attributes are unsupported on this source.";
    }
    switch (e->attribute_issue) {
    case CC_ATTR_UNOBSERVED: return "Extended attributes could not be inspected.";
    case CC_ATTR_DENIED: return "Permission denied reading extended attributes.";
    case CC_ATTR_LIST: return "Could not list extended attributes.";
    case CC_ATTR_VALUE: return "Could not read an extended attribute.";
    case CC_ATTR_LIMIT: return "An extended attribute exceeds the catalog frame limit.";
    case CC_ATTR_MEMORY: return "Insufficient memory while reading extended attributes.";
    case CC_ATTR_CHANGED: return "Stable extended attributes could not be confirmed.";
    default: return e->meta_flags & CC_META_PARTIAL ? "Incomplete extended attributes." : "";
    }
}

/* The catalog itself is the durable retry list. A scan, correction or
 * exclusion replaces that list and its evidence in the same publication.
 * Row offsets bound work for sparse pending items on large disks. */
int cc_pending_rows(const struct cc_source *s, uint64_t start, bool details,
                    struct cc_error *err)
{
    if (start > s->info->rows) {
        return cc_fail(err, "The inventory changed. Reopen Scan");
    }
    uint64_t total = details ? s->info->issues : s->info->unverified;
    if (!total) {
        return 0;
    }
    uint64_t i = start;
    unsigned count = 0;
    while (i < s->info->rows && i - start < 65536 && count < 64) {
        if (cc_cancelled) {
            return cc_fail(err, "Unverified file lookup cancelled");
        }
        struct cc_entry e = {0};
        if (cc_row_meta(s->catalog, i++, &e, err)) {
            return -1;
        }
        bool pending = e.kind == CC_FILE && !e.verified;
        if (pending || (details && (e.meta_flags & CC_META_INCOMPLETE))) {
            fprintf(cc_output(), "%s\t%" PRIu64 "\t", pending ? "pending" : "metadata", e.key.size);
            escaped(e.path);
            if (details) {
                const char *attrs = cc_attribute_problem(&e), *tags = cc_header_problem(&e);
                fprintf(cc_output(), "\t%s\t%s%s%s", cc_read_problem(&e), attrs,
                        *attrs && *tags ? " " : "", tags);
            }
            fputc('\n', cc_output());
            ++count;
        }
        cc_entry_clear(&e);
    }
    if (i < s->info->rows && count < total) {
        fprintf(cc_output(), "next\t%" PRIu64 "\n", i);
    }
    return 0;
}

int cc_retry_pending(const struct cc_source *s, const char *const *paths, size_t count,
                     struct cc_error *err)
{
    if (!s->online || s->volume_conflict || strcmp(s->token, s->info->token)) {
        return cc_fail(err, "Reconnect the same source and refresh any changed catalog first");
    }
    if (!count || count > 64) {
        return cc_fail(err, "Choose between 1 and 64 unresolved files");
    }
    for (size_t i = 0; i < count; ++i) {
        if (cc_cancelled || !cc_valid_path(paths[i])) {
            return cc_fail(err, "Retry cancelled or invalid path");
        }
        struct cc_entry e = {0};
        int found = cc_lookup(s->catalog, paths[i], &e, err);
        bool pending = !found && e.kind == CC_FILE &&
                       (!e.verified || (e.meta_flags & CC_META_INCOMPLETE));
        cc_entry_clear(&e);
        if (!pending) {
            return found < 0 ? -1 : cc_fail(err, "Choose only files with unresolved content or metadata");
        }
        for (size_t j = 0; j < i; ++j) {
            if (!strcmp(paths[i], paths[j])) {
                return cc_fail(err, "The same path was selected twice");
            }
        }
    }
    cc_progress("Retrying %zu unresolved files\n", count);
    struct cc_root_hint expected = {.birth_ns = s->root_birth_ns};
    memcpy(expected.volume, s->volume, sizeof(expected.volume));
    return cc_retry_open(s->file, s->catalog, s->binding, paths, count, &expected, err);
}

static bool affected(const struct cc_project *p, const struct cc_selection *item, size_t id,
                     const char *path)
{
    if (item->source == id && (!path || cc_under(path, item->path))) {
        return true;
    }
    for (uint32_t i = 0; i < item->n_facts; ++i) {
        const struct cc_fact *fact = item->facts + i;
        if (p->stamps[fact->stamp].source == id &&
            (!path || cc_under(path, i ? fact->alias : item->path))) {
            return true;
        }
    }
    return false;
}

int cc_link_effect(const char *project, const char *uuid, const char *catalog, const char *scope,
                   struct cc_link_effect *effect, struct cc_error *err)
{
    struct cc_project p = {0};
    *effect = (struct cc_link_effect){0};
    int rc = cc_project_read(project, &p, err);
    if (!rc) {
        int id = cc_source_id(&p, uuid);
        if (id < 0 || strcmp(p.sources[id].file, catalog))
            rc = 1;
        else if (!(effect->project = strdup(p.name)))
            rc = cc_fail(err, "Cannot load linked project name");
        else
            for (size_t i = 0; i < p.n; ++i)
                effect->placements += affected(&p, p.items + i, (size_t)id, scope);
    }
    cc_project_close(&p);
    return rc;
}

/* Count affected groups once per local content key. */
int cc_exclusion_impact(const struct cc_project *p, size_t id, const char *path,
                        struct cc_error *err)
{
    if (!cc_valid_path(path)) {
        return cc_fail(err, "Choose a source-relative path or folder");
    }
    const struct cc_source *s = p->sources + id;
    uint8_t *seen = calloc(1 + s->info->groups / 8, 1);
    if (!seen) {
        return cc_fail(err, "Cannot allocate exclusion group counters");
    }
    uint64_t paths = 0, files = 0, bytes = 0, groups = 0, placements = 0;
    int rc = 0;
    for (uint64_t i = 0; i < s->info->rows && !rc; ++i) {
        if (cc_cancelled) {
            rc = cc_fail(err, "Exclusion review cancelled");
            break;
        }
        struct cc_entry e = {0};
        if (cc_row_meta(s->catalog, i, &e, err)) {
            rc = -1;
            break;
        }
        if (cc_under(path, e.path)) {
            ++paths;
            if (e.kind == CC_FILE) {
                ++files;
                bytes += e.key.size;
                if (e.verified && e.key.size) {
                    uint32_t group;
                    rc = cc_group_ref(s->catalog, i, &group, err);
                    if (!rc && !(seen[group / 8] & (1u << (group % 8)))) {
                        seen[group / 8] |= 1u << (group % 8);
                        ++groups;
                    }
                }
            }
        }
        cc_entry_clear(&e);
    }
    free(seen);
    if (rc) {
        return -1;
    }
    for (size_t i = 0; i < p->n; ++i) {
        if (cc_cancelled) {
            return cc_fail(err, "Plan dependency check cancelled");
        }
        placements += affected(p, p->items + i, id, path);
    }
    fprintf(cc_output(),
            "impact\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t", paths,
            files, bytes, groups, placements);
    escaped(path);
    fputc('\n', cc_output());
    return 0;
}
