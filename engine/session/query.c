#include "ccurate/statistics_page.h"
#include "../project/portable.h"
#include "ccurate/inspection.h"
#include "ccurate/review_reply.h"
#include "ccurate/manual.h"
#include "directory.h"
#include "internal.h"
#include "search.h"
#include "selection.h"
#include "usage_groups.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

void cc_inspection_clear(struct cc_inspection *reply)
{
    if (!reply)
        return;
    for (size_t i = 0; i < reply->length; ++i) {
        free(reply->items[i].path);
        reply->items[i] = (struct cc_location){0};
    }
    cc_entry_clear(&reply->file);
    free(reply->destination);
    free(reply->original);
    free(reply->supplier);
    free(reply->live_path);
    *reply = (struct cc_inspection){.items = reply->items, .capacity = reply->capacity};
}

static struct cc_inspection *inspection(void)
{
    if (cc_active_job && cc_active_job->statistics && cc_active_job->statistics->inspection.items)
        return &cc_active_job->statistics->inspection;
    return cc_active_job ? cc_active_job->inspection : NULL;
}

/* Resolve only visible placements. Availability here is advisory. The
 * transfer still opens, hashes and verifies the actual supplier. */
static int plan_details(struct cc_project *p, const struct cc_selection *a,
                        struct cc_placement_row *row, struct cc_error *err)
{
    struct cc_inspection *reply = row ? NULL : inspection();
    if (reply) {
        reply->approved = p->approved;
        if (a->source == CC_NO_SOURCE)
            return 0;
        memcpy(reply->owner, p->sources[a->source].uuid, sizeof(reply->owner));
        reply->destination = strdup(a->dest);
        reply->original = strdup(a->path);
        if (!reply->destination || !reply->original)
            return cc_fail(err, "Cannot retain the planned placement");
        if (!a->n_facts)
            return 0;
    }
    if (a->source == CC_NO_SOURCE) {
        if (row)
            row->state = CC_PLACEMENT_NEW_FOLDER;
        else
            fputs("\tnew-folder", cc_output());
        return 0;
    }
    if (!a->n_facts) {
        if (row)
            row->state = CC_PLACEMENT_DRAFT;
        else
            fputs("\tdraft", cc_output());
        return 0;
    }
    const struct cc_stamp *original = &p->stamps[a->facts[0].stamp];
    enum cc_placement_state state = a->kind == CC_DIR ? CC_PLACEMENT_DIRECTORY : CC_PLACEMENT_REVIEW;
    const struct cc_source *supplier = NULL;
    for (uint32_t j = 0; a->kind != CC_DIR && j < a->n_facts; ++j) {
        const struct cc_stamp *stamp = &p->stamps[a->facts[j].stamp];
        const struct cc_source *s = &p->sources[stamp->source];
        if (!s->info) {
            if (!supplier)
                state = CC_PLACEMENT_MISSING;
            continue;
        }
        int eligible = cc_approved_donor(p, a, j, err);
        if (eligible < 0)
            return -1;
        if (!eligible)
            continue;
        if (!supplier) {
            supplier = s;
            state = CC_PLACEMENT_OFFLINE;
        }
        if (s->online) {
            supplier = s;
            state = j ? CC_PLACEMENT_ALTERNATE : CC_PLACEMENT_SELECTED;
            break;
        }
    }
    if (row) {
        row->state = state;
        row->mode = a->facts[0].mode & 07777;
        row->modified = a->facts[0].mtime_ns;
        row->original_label = strdup(original->label);
        if (!row->original_label || (supplier && !(row->supplier_label = strdup(supplier->info->label))))
            return cc_fail(err, "Cannot retain placement information");
        return 0;
    }
    static const char *const names[] = {
        [CC_PLACEMENT_DIRECTORY] = "directory", [CC_PLACEMENT_REVIEW] = "review",
        [CC_PLACEMENT_MISSING] = "missing",     [CC_PLACEMENT_OFFLINE] = "offline",
        [CC_PLACEMENT_ALTERNATE] = "alternate", [CC_PLACEMENT_SELECTED] = "selected"
    };
    if (reply) {
        reply->supply = names[state];
        if (supplier && !(reply->supplier = strdup(supplier->info->label)))
            return cc_fail(err, "Cannot retain supplier information");
        return 0;
    }
    fprintf(cc_output(), "\t%s\t", names[state]);
    escaped(original->label);
    fprintf(cc_output(), "\t%04o\t%" PRId64 "\t", a->facts[0].mode & 07777, a->facts[0].mtime_ns);
    if (supplier)
        escaped(supplier->info->label);
    return 0;
}

void cc_listing_clear(struct cc_listing *list)
{
    if (!list)
        return;
    for (size_t i = 0; i < list->length; ++i) {
        free(list->items[i].path);
        free(list->items[i].original_path);
        list->items[i] = (struct cc_listing_item){0};
    }
    *list = (struct cc_listing){.items = list->items, .capacity = list->capacity};
}

int cc_listing_add(struct cc_listing *list, struct cc_project *p, size_t id,
                   const struct cc_entry *entry, uint64_t paths, uint64_t sources, bool decisions,
                   struct cc_error *err)
{
    if (!list->items || list->length >= list->capacity)
        return cc_fail(err, "The requested result exceeds the supplied page");
    char *path = strdup(entry->path);
    if (!path)
        return cc_fail(err, "Cannot retain the displayed path");
    struct cc_listing_item *item = list->items + list->length++;
    *item = (struct cc_listing_item){.path = path,
                                     .key = entry->key,
                                     .paths = paths,
                                     .sources = sources,
                                     .modified = entry->mtime_ns,
                                     .created = entry->btime_ns,
                                     .mode = entry->mode,
                                     .uid = entry->uid,
                                     .gid = entry->gid,
                                     .kind = entry->kind,
                                     .verified = entry->verified,
                                     .incomplete = (entry->meta_flags & CC_META_INCOMPLETE) != 0,
                                     .planned = cc_covered(p, entry, id),
                                     .reviewed = decisions && cc_reviewed(p, id, path),
                                     .rejected = decisions && cc_rejected(p, id, path)};
    memcpy(item->uuid, p->sources[id].uuid, sizeof(item->uuid));
    return 0;
}

static int row_fields(struct cc_project *p, int id, struct cc_entry *e, bool details,
                      struct cc_error *err)
{
    char hash[129] = "";
    const char *names[] = {"unknown", "file", "dir", "link", "special"};
    uint64_t paths = e->verified, sources = e->verified;
    struct cc_row_sources row = {0};
    bool labels = details && cc_active_job && cc_active_job->visible_sources;
    if (e->verified) {
        if (e->key.size) {
            if (cc_matching_sources(p, &e->key, &paths, &sources, labels ? &row : NULL, err)) {
                return -1;
            }
        } else {
            row.index[row.count++] = (uint32_t)id;
        }
    }
    if (labels) {
        cc_active_job->visible_sources(cc_active_job->context, &row);
    }
    if (details && inspection()) {
        struct cc_inspection *reply = inspection();
        reply->paths = paths;
        reply->sources = sources;
        reply->partial = p->missing;
        reply->planned = cc_covered(p, e, id);
        return 0;
    }
    if (details && cc_active_job && cc_active_job->listing)
        return cc_listing_add(cc_active_job->listing, p, id, e, paths, sources, true, err);
    if (e->verified)
        cc_hex(e->key.sha512, 64, hash);
    fprintf(cc_output(), "row\t%s\t", names[e->kind]);
    escaped(e->path);
    fprintf(cc_output(), "\t%" PRIu64 "\t%d\t%" PRIu64 "\t%" PRIu64 "\t%d\t%" PRId64 "\t%s",
            e->key.size, e->verified, paths, sources, cc_covered(p, e, id), e->mtime_ns, hash);
    if (details)
        fprintf(cc_output(), "\t%s\t%" PRId64 "\t%04o\t%u\t%u",
                e->meta_flags & CC_META_INCOMPLETE ? "partial" : "complete", e->btime_ns,
                e->mode & 07777, e->uid, e->gid);
    else if (e->meta_flags & CC_META_INCOMPLETE)
        fputs("\tpartial", cc_output());
    if (p->missing)
        fputs("\tpartial-coverage", cc_output());
    if (details) {
        bool reviewed = cc_reviewed(p, id, e->path), rejected = cc_rejected(p, id, e->path);
        if (reviewed || rejected)
            fprintf(cc_output(), "%s\t%d\t%d", p->missing ? "" : "\t", reviewed, rejected);
    }
    fputc('\n', cc_output());
    return 0;
}

int print_row(struct cc_project *p, int id, struct cc_entry *e, struct cc_error *err)
{
    return row_fields(p, id, e, true, err);
}

static void match(const char *uuid, const struct cc_entry *e)
{
    fprintf(cc_output(), "match\t%s\t", uuid);
    escaped(e->path);
    fprintf(cc_output(), "\t%" PRIu64 "\n", e->key.size);
}

struct usage {
    char *path;
    uint64_t size, files;
};
struct span {
    uint64_t first, n;
};

static int measure(struct cc_catalog *c, struct cc_entry *e, struct usage *u, struct cc_error *err)
{
    if (e->kind != CC_DIR) {
        if (e->kind == CC_FILE) {
            u->size = e->key.size;
            u->files = 1;
        }
        return 0;
    }
    size_t n = 1, cap = 32;
    struct span *stack = calloc(cap, sizeof(*stack));
    if (!stack)
        return cc_fail(err, "Out of memory");
    int rc = cc_children(c, e->path, &stack[0].first, &stack[0].n, err);
    while (n && !rc) {
        if (cc_cancelled) {
            rc = cc_fail(err, "Cancelled");
            break;
        }
        struct span *s = stack + n - 1;
        if (!s->n) {
            --n;
            continue;
        }
        --s->n;
        struct cc_entry child = {0};
        rc = cc_row_meta(c, s->first++, &child, err);
        if (rc)
            break;
        if (child.kind == CC_FILE) {
            u->size += child.key.size;
            u->files++;
        } else if (child.kind == CC_DIR) {
            if (cap == n) {
                cap *= 2;
                struct span *next = realloc(stack, cap * sizeof(*next));
                if (!next)
                    rc = cc_fail(err, "Out of memory");
                else
                    stack = next;
            }
            if (!rc) {
                rc = cc_children(c, child.path, &stack[n].first, &stack[n].n, err);
                n++;
            }
        }
        cc_entry_clear(&child);
    }
    free(stack);
    return rc;
}
static int by_size(const void *x, const void *y)
{
    const struct usage *a = x, *b = y;
    return a->size == b->size ? strcmp(a->path, b->path) : a->size > b->size ? -1 : 1;
}

static int usage(struct cc_catalog *c, uint64_t first, uint64_t count, uint64_t limit,
                 struct cc_error *err)
{
    struct usage *rows = calloc(count + 1, sizeof(*rows));
    if (!rows)
        return cc_fail(err, "Out of memory");
    int rc = 0;
    for (uint64_t i = 0; i < count && !rc; i++) {
        struct cc_entry e = {0};
        if (cc_cancelled) {
            rc = cc_fail(err, "Disk usage cancelled");
            break;
        }
        rc = cc_row_meta(c, first + i, &e, err);
        if (!rc)
            rc = measure(c, &e, rows + i, err);
        rows[i].path = e.path;
        e.path = NULL;
        cc_entry_clear(&e);
    }
    if (!rc) {
        qsort(rows, count, sizeof(*rows), by_size);
        struct usage tail = {0};
        for (uint64_t i = 0; i < count; i++) {
            if (i >= limit) {
                tail.size += rows[i].size;
                tail.files += rows[i].files;
                continue;
            }
            fprintf(cc_output(), "usage\t");
            escaped(rows[i].path);
            fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\n", rows[i].size, rows[i].files);
        }
        if (count > limit)
            fprintf(cc_output(), "usage\tOther\t%" PRIu64 "\t%" PRIu64 "\n", tail.size, tail.files);
    }
    for (uint64_t i = 0; i < count; i++)
        free(rows[i].path);
    free(rows);
    return rc;
}

static int show_content(const char *uuid, struct cc_entry *e, uint64_t paths, size_t sources,
                        void *context)
{
    struct cc_project *p = context;
    fprintf(cc_output(), "match\t%s\t", uuid);
    escaped(e->path);
    fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\t%zu\t%d\n", e->key.size, paths, sources,
            cc_covered(p, e, cc_source_id(p, uuid)));
    return 0;
}

static int drill(struct cc_project *p, int id, int other, uint64_t offset, uint64_t limit,
                 struct cc_error *err)
{
    if (other >= 0 && !p->sources[other].catalog)
        return cc_fail(err, "Locate both catalogs in the selected pair");
    if (other < 0 && p->missing)
        return cc_fail(err, "Cannot establish full coverage until all catalogs are located");
    struct cc_source *s = p->sources + id;
    for (uint64_t j = 0; j < s->info->groups && limit; j++) {
        struct cc_group g = {0};
        if (cc_cancelled)
            return cc_fail(err, "Cancelled");
        if (cc_group(s->catalog, j, &g, err))
            return -1;
        if (other >= 0) {
            struct cc_group partner = {0};
            int found = cc_find(p->sources[other].catalog, &g.key, &partner, err);
            if (found < 0)
                return -1;
            if (found)
                continue;
        } else {
            uint64_t paths, sources;
            struct cc_entry e = {.key = g.key, .verified = true, .kind = CC_FILE};
            if (cc_covered(p, &e, id))
                continue;
            if (cc_matches(p, &g.key, NULL, &paths, &sources, err))
                return -1;
            if (sources != 1)
                continue;
        }
        if (offset) {
            offset--;
            continue;
        }
        uint64_t row;
        struct cc_entry e = {0};
        if (cc_occurrence(s->catalog, &g, 0, &row, err) || cc_row(s->catalog, row, &e, err))
            return -1;
        match(s->uuid, &e);
        cc_entry_clear(&e);
        limit--;
    }
    return 0;
}

static void embedded_bytes(const uint8_t *bytes, size_t count)
{
    while (count && !bytes[count - 1])
        --count;
    for (size_t i = 0; i < count; ++i) {
        unsigned ch = bytes[i];
        if (ch < 32 || ch >= 127 || ch == '%')
            fprintf(cc_output(), "%%%02X", ch);
        else
            fputc((int)ch, cc_output());
    }
}

static void attribute_details(const struct cc_entry *e)
{
    if (e->kind == CC_FILE && !e->verified) {
        fprintf(cc_output(), "attribute\tunavailable\tFile read\t%s\t\n", cc_read_problem(e));
    }
    const char *reason = cc_attribute_problem(e);
    if (*reason) {
        fprintf(cc_output(), "attribute\tunavailable\tAttributes\t%s\t\n", reason);
    }
    if (!e->btime_ns) {
        fputs("attribute\tscope\tCreation time\tNo nonzero value recorded.\t\n", cc_output());
    }
    if (e->kind == CC_SPECIAL || e->kind == CC_LINK) {
        fputs("attribute\tscope\tScope\tDescriptive metadata only. Entry not followed.\t\n",
              cc_output());
    }
    size_t at = 0, count = 0;
    struct cc_field field;
    while (cc_next_attribute(e, &at, &field)) {
        if (++count > 64 || field.name_size > 512) {
            fputs("attribute\tscope\tDisplay limit\tMore attributes in the catalog.\t\n",
                  cc_output());
            break;
        }
        if (!field.name_size) {
            fputs("attribute\ttext\tLink target\t", cc_output());
            if (field.size <= 4096) {
                embedded_bytes(field.data, field.size);
            } else {
                fprintf(cc_output(), "%zu bytes in catalog", field.size);
            }
            fputs("\t\n", cc_output());
            continue;
        }
        fputs("attribute\tbinary\t", cc_output());
        embedded_bytes(field.name, field.name_size);
        fprintf(cc_output(), "\t%zu bytes%s\t", field.size, field.size > 256 ? " in catalog" : "");
        if (field.size <= 256) {
            for (size_t i = 0; i < field.size; ++i) {
                fprintf(cc_output(), "%02x", (unsigned)field.data[i]);
            }
        }
        fputc('\n', cc_output());
    }
}

static const char *header_scope(const struct cc_entry *e, const char *reason)
{
    return *reason        ? reason
           : !e->verified ? "A stable file read is required."
           : !e->key.size ? "Empty file."
           : !(e->meta_flags & CC_META_EMBEDDED)
               ? "No embedded fields indexed for this header or catalog version."
           : cc_attribute_size(e) + 5 == e->metadata_size
               ? "No supported fields found in the sampled header (up to 1 MiB)."
               : "Selected fields from up to 1 MiB of structural data. Other fields may exist.";
}

static void inspection_fields(struct cc_inspection *reply, const struct cc_entry *e)
{
    reply->attribute_bytes = cc_attribute_size(e);
    reply->read_problem = cc_read_problem(e);
    reply->attribute_problem = cc_attribute_problem(e);
    reply->header_scope = header_scope(e, cc_header_problem(e));
    size_t at = 0;
    struct cc_field field;
    while (cc_next_attribute(e, &at, &field)) {
        if (reply->attributes == CC_INSPECT_ATTRIBUTES || field.name_size > 512) {
            reply->more_attributes = true;
            break;
        }
        reply->fields[reply->attributes++] = field;
    }
    at = reply->attribute_bytes;
    while (reply->embedded < CC_TAG_COUNT && cc_next_field(e, &at, &field))
        reply->fields[reply->attributes + reply->embedded++] = field;
}

static void embedded_details(const struct cc_entry *e)
{
    attribute_details(e);
    if (e->kind != CC_FILE)
        return;
    const char *reason = cc_header_problem(e);
    const char *scope = header_scope(e, reason);
    fprintf(cc_output(), "embedded\t%s\tCoverage\t%s\t\n", *reason ? "partial" : "scope", scope);
    size_t at = cc_attribute_size(e);
    struct cc_field field;
    while (cc_next_field(e, &at, &field)) {
        const char *type = field.type == CC_TEXT     ? "text"
                           : field.type == CC_NUMBER ? "number"
                           : field.type == CC_BINARY ? "binary"
                                                     : "unavailable";
        fprintf(cc_output(), "embedded\t%s\t", type);
        embedded_bytes(field.name, field.name_size);
        fputc('\t', cc_output());
        if (field.type == CC_BINARY)
            fprintf(cc_output(), "%zu bytes", field.size);
        else
            embedded_bytes(field.data, field.size);
        fputc('\t', cc_output());
        for (size_t i = 0; i < field.size; ++i)
            fprintf(cc_output(), "%02x", (unsigned)field.data[i]);
        fputc('\n', cc_output());
    }
}

static int location_match(const char *uuid, const struct cc_entry *entry, struct cc_error *err)
{
    struct cc_inspection *reply = inspection();
    if (!reply) {
        match(uuid, entry);
        return 0;
    }
    if (!reply->items || reply->length >= reply->capacity)
        return cc_fail(err, "The requested locations exceed the supplied page");
    struct cc_location *item = reply->items + reply->length;
    item->path = strdup(entry->path);
    if (!item->path)
        return cc_fail(err, "Cannot retain the requested location");
    memcpy(item->uuid, uuid, sizeof(item->uuid));
    ++reply->length;
    return 0;
}

/* Skip entire posting lists before the requested page. Even an unbounded
 * CLI export streams one origin at a time instead of retaining all aliases. */
int cc_locations(struct cc_project *p, int id, struct cc_entry *file, uint64_t offset,
                 uint64_t limit, bool details, const char *order, struct cc_error *err)
{
    if ((details || inspection()) && print_row(p, id, file, err))
        return -1;
    if (details && !inspection()) {
        const char *hint = !file->verified  ? "unavailable"
                           : file->key.size ? cc_format_name(file->format_hint)
                                            : "empty";
        fprintf(cc_output(), "observed\t%s\t%" PRId64 "\t%" PRId64 "\t%zu\t%s\n", hint,
                file->atime_ns, file->ctime_ns, cc_attribute_size(file),
                file->meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric");
    }
    if (p->missing && !details && file->verified && file->key.size)
        return cc_fail(err, "Location count unknown. Locate missing catalogs first");
    return cc_order_locations(p, id, file, offset, limit, order, location_match, err);
}

/* Read from the same checked descriptor. Never reopen a display path. */
static int hex_page(int root, int fd, const struct stat *before, const struct cc_source *s,
                    const struct cc_entry *e, uint64_t offset, struct cc_error *err)
{
    unsigned char data[CC_HEX_BYTES];
    char encoded[sizeof(data) * 2 + 1];
    if (!e->verified || before->st_size < 0 ||
        (flock(fd, LOCK_SH | LOCK_NB) && errno != ENOTSUP && errno != ENOSYS))
        return cc_fail(err, "Cannot read this file. Recheck the source");
    uint64_t size = (uint64_t)before->st_size;
    if (offset >= size && offset)
        return cc_fail(err, "Offset outside the current file");
    size_t count = size - offset > sizeof(data) ? sizeof(data) : (size_t)(size - offset);
    for (size_t i = 0; i < count;) {
        ssize_t got = pread(fd, data + i, count - i, (off_t)(offset + i));
        if (got < 0 && errno == EINTR && !cc_cancelled)
            continue;
        if (got <= 0 || cc_cancelled)
            return cc_fail(err, "Cannot read the requested range");
        i += (size_t)got;
    }
    struct stat after;
    int check = cc_open_input(root, e->path);
    bool stable = check >= 0 && !fstat(check, &after) && cc_stat_unchanged(before, &after) &&
                  cc_bound(root, s->binding);
    if (check >= 0)
        close(check);
    if (!stable)
        return cc_fail(err, "File or mount changed during preview. Refresh and retry");
    struct cc_inspection *reply = inspection();
    if (reply) {
        reply->range = true;
        reply->observation = *before;
        reply->changed = !cc_stat_matches(before, e);
        reply->offset = offset;
        reply->size = size;
        reply->count = count;
        memcpy(reply->bytes, data, count);
        return 0;
    }
    cc_hex(data, count, encoded);
    fprintf(cc_output(), "bytes\t%" PRIu64 "\t%" PRIu64 "\t%s\t%s\n", size, offset,
            cc_stat_matches(before, e) ? "same-attributes" : "changed", encoded);
    return 0;
}

static int live_path(const struct cc_source *s, const struct cc_entry *e, bool hex_view,
                     uint64_t offset, struct cc_error *err)
{
    if (!s->online || e->kind != CC_FILE)
        return cc_fail(err, "Select a regular file on a connected source");
    int root = open(s->binding, O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct cc_root_hint hint;
    struct stat st, current;
    int fd = root < 0 ? -1 : cc_open_input(root, e->path);
    int saved = fd < 0 ? errno : 0;
    char *full = cc_join(s->binding, e->path);
    const char *why = NULL;
    if (fd < 0)
        why = root < 0 ? "open source root" : "open file without following links";
    else if (!full)
        why = "cannot construct the absolute path";
    else if (fstat(fd, &st)) {
        why = "fstat";
        saved = errno;
    } else if (!S_ISREG(st.st_mode))
        why = "the entry is no longer a regular file";
    else if (cc_root_observe(root, &hint) || memcmp(&s->observed, &hint, sizeof(hint)) ||
             !cc_bound(root, s->binding))
        why = "the current root does not match the recorded binding";
    else if (lstat(full, &current)) {
        why = "lstat";
        saved = errno;
    } else if (st.st_ino != current.st_ino || st.st_dev != current.st_dev)
        why = "the path was replaced while opening it";
    int rc = 0;
    if (why) {
        const char *message = "Cannot confirm this regular file on the selected source";
        if (!inspection())
            rc = cc_fail(err, "%s", message);
        else if (saved)
            rc = cc_fail(err, "%s. %s (%d)    %s", message, why, saved, strerror(saved));
        else
            rc = cc_fail(err, "%s. %s", message, why);
    } else if (hex_view)
        rc = hex_page(root, fd, &st, s, e, offset, err);
    else if (inspection()) {
        inspection()->live_path = full;
        full = NULL;
    } else {
        escaped(full);
        fputc('\n', cc_output());
    }
    free(full);
    if (fd >= 0)
        close(fd);
    if (root >= 0)
        close(root);
    return rc;
}

int query(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err)
{
    uint64_t offset = 0, limit = 500;
    if (!strcmp(op, "usage") && n && !strcmp(args[0], "--tree")) {
        return cc_usage_tree_resolved(p, n - 1, args + 1, cc_usage_matches, err);
    }
    if (!strcmp(op, "scope") && n >= 2 && !strcmp(args[0], "--mark"))
        return cc_result_selection(p, n - 1, args + 1, NULL, err);
    if (!strcmp(op, "scope") && n >= 2 && !strcmp(args[0], "--statistics")) {
        return cc_statistics(p, n - 1, args + 1, err);
    }
    if (!strcmp(op, "scope") && n >= 2 && !strcmp(args[0], "--analysis")) {
        return cc_manual_walk(p, args[1], n - 2, args + 2, NULL, NULL, NULL, err);
    }
    if (!strcmp(op, "status") && !n)
        return cc_query_status(p, err);
    if (!strcmp(op, "exposure") && n > 0)
        return cc_exposure(p, n, args, err);
    if (!strcmp(op, "donors") && n == 0)
        return cc_donors(p, err);
    if (!strcmp(op, "source-order") && (n == 1 || n == 2 || n == 4 || n == 5)) {
        uint64_t slots;
        limit = 100;
        if (cc_decimal(args[0], &slots) ||
            (n >= 4 && (cc_decimal(args[2], &offset) || cc_decimal(args[3], &limit))))
            goto bad;
        const char *target = n >= 2 && strcmp(args[1], "-") ? args[1] : NULL;
        return cc_source_order(p, slots, target, offset, limit, n == 5 ? args[4] : NULL, err);
    }
    if (!strcmp(op, "capacity"))
        return cc_capacity(p, n, args, err);
    if (!strcmp(op, "report") && n > 0)
        return cc_report(p, n, args, err);
    if (!strcmp(op, "compare") && n >= 3 && !strcmp(args[0], "--sets")) {
        if (cc_decimal(args[1], &offset) || cc_decimal(args[2], &limit)) {
            goto bad;
        }
        return cc_combinations(p, n - 3, args + 3, offset, limit, err);
    }
    if (!strcmp(op, "compare"))
        return cc_compare(p, n, args, err);
    if (!strcmp(op, "review-originals") && n == 3)
        return cc_review_originals(p, args, err);
    if (!strcmp(op, "originals") && n == 4)
        return cc_originals(p, args, err);
    if ((!strcmp(op, "folder-rank") && n == 4) || (!strcmp(op, "folder-diff") && n == 6)) {
        if (cc_decimal(args[n - 2], &offset) || cc_decimal(args[n - 1], &limit))
            goto bad;
        return cc_folders(p, n == 6, args, offset, limit, err);
    }
    if ((!strcmp(op, "search") && n == 4) || (!strcmp(op, "content") && n == 3) ||
        (!strcmp(op, "groups") && n >= 6 && !strcmp(args[4], "--order")) ||
        (!strcmp(op, "single") && n == 4) || (!strcmp(op, "pair") && n == 5))
        return cc_ordered(p, op, n, args, err);
    if (!strcmp(op, "groups") && n >= 4) {
        if (cc_decimal(args[2], &offset) || cc_decimal(args[3], &limit))
            goto bad;
        return cc_filtered_content(p, n - 4, args + 4, args[0], args[1], offset, limit,
                                   show_content, p, err);
    }
    if (!strcmp(op, "content") && n == 2) {
        if (cc_decimal(args[0], &offset) || cc_decimal(args[1], &limit))
            goto bad;
        return cc_content(p, offset, limit, show_content, p, err);
    }
    if (!strcmp(op, "compare-archive")) {
        bool live = n > 1 && !strcmp(args[n - 1], "--verify");
        if (live)
            --n;
        limit = 100;
        if ((n != 1 && n != 3) ||
            (n == 3 && (cc_decimal(args[1], &offset) || cc_decimal(args[2], &limit))))
            goto bad;
        return cc_compare_archive(p, args[0], offset, limit, live, cc_output(), err);
    }
    if (!strcmp(op, "plan-tree") && (n == 3 || n == 4)) {
        if (cc_decimal(args[1], &offset) || cc_decimal(args[2], &limit))
            goto bad;
        return cc_plan_tree(p, args[0], offset, limit, n == 4 ? args[3] : NULL, err);
    }
    bool detailed = !strcmp(op, "plan-details");
    if ((detailed || !strcmp(op, "plan")) && (n == 0 || n == 2)) {
        if (n && (cc_decimal(args[0], &offset) || cc_decimal(args[1], &limit)))
            goto bad;
        struct cc_review_reply *reply = detailed && cc_active_job ? cc_active_job->review_reply : NULL;
        if (reply) {
            if (limit > 500)
                return cc_fail(err, "A placement page can hold at most 500 entries");
            reply->kind = CC_REVIEW_PLACEMENTS;
            memcpy(reply->snapshot, p->snapshot, sizeof(reply->snapshot));
            struct cc_placement_page *page = &reply->placements;
            page->total = p->n;
            page->offset = offset;
            page->approved = p->approved;
            if (limit && offset < p->n && !(page->rows = calloc(limit, sizeof(*page->rows))))
                return cc_fail(err, "Cannot retain placement page");
        }
        for (uint64_t i = offset; i < p->n && i - offset < limit; i++) {
            if (cc_cancelled)
                return cc_fail(err, "Cancelled");
            struct cc_selection *a = p->items + i;
            bool generated = a->source == CC_NO_SOURCE;
            uint64_t paths = generated ? 0 : 1, sources;
            if (a->n_facts)
                paths = a->n_facts;
            else if (a->kind == CC_FILE && a->key.size &&
                     cc_matches(p, &a->key, NULL, &paths, &sources, err))
                return -1;
            if (reply) {
                struct cc_placement_page *page = &reply->placements;
                struct cc_placement_row *row = page->rows + page->length++;
                if (!generated)
                    memcpy(row->uuid, p->sources[a->source].uuid, sizeof(row->uuid));
                row->path = strdup(a->path);
                row->dest = strdup(a->dest);
                row->bytes = a->key.size;
                row->paths = paths;
                if (!row->path || !row->dest)
                    return cc_fail(err, "Cannot retain placement paths");
                if (plan_details(p, a, row, err))
                    return -1;
                continue;
            }
            fprintf(cc_output(), "item\t");
            escaped(a->dest);
            fprintf(cc_output(), "\t%" PRIu64 "\t%s\t", a->key.size,
                    generated ? "" : p->sources[a->source].uuid);
            escaped(a->path);
            fprintf(cc_output(), "\t%" PRIu64, paths);
            if (detailed && plan_details(p, a, NULL, err))
                return -1;
            fputc('\n', cc_output());
        }
        return 0;
    }
    if (!strcmp(op, "search") && n == 3) {
        if (cc_decimal(args[1], &offset) || cc_decimal(args[2], &limit))
            goto bad;
        struct cc_search *q = cc_search_browse(p, args[0], false, err);
        if (!q)
            return -1;
        int result = cc_search_run(q, offset, limit, NULL, NULL, NULL, err);
        cc_search_close(q);
        return result;
    }
    if (!strcmp(op, "usage-groups") && n >= 9 && !strcmp(args[0], "--scope")) {
        bool eligible = !strcmp(args[6], "eligible");
        if (cc_decimal(args[4], &offset) || cc_decimal(args[5], &limit) ||
            (!eligible && strcmp(args[6], "all")))
            goto bad;
        int focus = -1;
        if (strcmp(args[1], "-") && (focus = cc_source_id(p, args[1])) < 0)
            return cc_fail(err, "Unknown source");
        return cc_usage_scoped(p, focus, args[2], args[3], offset, limit, *args[7] ? args[7] : NULL,
                               eligible, n - 8, args + 8, NULL, err);
    }
    if (!strcmp(op, "usage-groups") && (n == 3 || (n >= 5 && n <= 10))) {
        if (n >= 5 && (cc_decimal(args[3], &offset) || cc_decimal(args[4], &limit)))
            goto bad;
        bool eligible = n >= 7 && !strcmp(args[5], "--eligible-report");
        if (n >= 7 && !eligible && strcmp(args[5], "--report"))
            goto bad;
        int source = -1;
        if (!strcmp(args[0], "--all")) {
            if (*args[1])
                goto bad;
        } else {
            source = cc_source_id(p, args[0]);
            if (source < 0 || !p->sources[source].catalog)
                return cc_fail(err, "Locate the source catalog first");
            uint64_t start, length;
            if (cc_children(p->sources[source].catalog, args[1], &start, &length, err))
                return cc_fail(err, "Cannot read directory");
        }
        const char *child = NULL;
        if (n >= 9) {
            if (source < 0 || strcmp(args[7], "--children"))
                goto bad;
            child = args[8];
        }
        const char *filter = n == 10 || n == 8 || n == 6 ? args[n - 1] : NULL;
        return cc_usage_groups(p, source, args[1], args[2], offset, limit, filter,
                               n >= 7 ? args[6] : NULL, eligible, child, err);
    }
    if (n < 1)
        goto bad;
    int id = cc_source_id(p, args[0]);
    if (id < 0 || !p->sources[id].catalog)
        return cc_fail(err, "Locate the source catalog first");
    struct cc_catalog *c = p->sources[id].catalog;
    if (!strcmp(op, "directory")) {
        bool eligible = n == 7 && !strcmp(args[6], "--eligible");
        bool unsecured = (n == 7 || n == 8) && !strcmp(args[6], "--unsecured");
        const char *target = unsecured ? (n == 8 ? args[7] : "") : NULL;
        if ((!unsecured && !eligible && n != 6) || cc_decimal(args[4], &offset) ||
            cc_decimal(args[5], &limit) || (*args[1] && !cc_valid_path(args[1])))
            goto bad;
        return cc_directory_scope(p, id, eligible, target, args[1], args[2], args[3], offset, limit,
                                  err);
    }
    if (!strcmp(op, "unverified") && (n == 2 || (n == 3 && !strcmp(args[2], "--details")))) {
        if (cc_decimal(args[1], &offset)) {
            goto bad;
        }
        return cc_pending_rows(p->sources + id, offset, n == 3, err);
    }
    if (!strcmp(op, "exclusion-impact") && n == 2) {
        return cc_exclusion_impact(p, id, args[1], err);
    }
    if (!strcmp(op, "exclusions") && n == 1) {
        return cc_exclusion_impact(p, id, NULL, err);
    }
    if ((!strcmp(op, "single") && n == 3) || (!strcmp(op, "pair") && n == 4)) {
        int other = n == 4 ? cc_source_id(p, args[1]) : -1;
        if ((n == 4 && (other < 0 || other == id)) || cc_decimal(args[n - 2], &offset) ||
            cc_decimal(args[n - 1], &limit))
            goto bad;
        return drill(p, id, other, offset, limit, err);
    }
    if (n < 2)
        goto bad;
    if (!strcmp(op, "scope") && n == 2) {
        if (*args[1] && !cc_valid_path(args[1]))
            goto bad;
        struct cc_source *s = p->sources + id;
        uint64_t files = 0, bytes = 0, pending = 0;
        if (!*args[1]) {
            files = s->info->files;
            bytes = s->info->logical_bytes;
            pending = s->info->unverified;
        } else
            for (uint64_t j = 0; j < s->info->rows; j++) {
                if (cc_cancelled)
                    return cc_fail(err, "Cancelled");
                struct cc_entry e = {0};
                if (cc_row_meta(c, j, &e, err))
                    return -1;
                if (e.kind == CC_FILE && cc_under(args[1], e.path)) {
                    files++;
                    bytes += e.key.size;
                    pending += !e.verified;
                }
                cc_entry_clear(&e);
            }
        fprintf(cc_output(), "scope\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%d\n", files, bytes,
                pending, s->online);
        return 0;
    }
    bool live = !strcmp(op, "live-path");
    bool hex_view = !strcmp(op, "hex");
    bool flag = n == 5 || n == 6;
    bool inspect = flag && !strcmp(args[4], "--inspect");
    bool embedded = inspect || (flag && !strcmp(args[4], "--embedded"));
    bool details = embedded || (flag && !strcmp(args[4], "--details"));
    if ((live && n == 2) || (hex_view && n == 3) ||
        (!strcmp(op, "locations") && (n == 2 || n == 4 || n == 5 || details))) {
        limit = UINT64_MAX;
        if (hex_view && cc_decimal(args[2], &offset))
            goto bad;
        if (n >= 4 && (cc_decimal(args[2], &offset) || cc_decimal(args[3], &limit)))
            goto bad;
        struct cc_entry e = {0};
        if (cc_lookup(c, args[1], &e, err))
            return cc_fail(err, "No such file");
        const char *order = n == (details ? 6 : 5) ? args[n - 1] : "natural";
        int rc = (live || hex_view) ? live_path(p->sources + id, &e, hex_view, offset, err)
                                    : cc_locations(p, id, &e, offset, limit, details, order, err);
        struct cc_inspection *reply = inspection();
        if (!rc && reply && !hex_view && !live) {
            reply->offset = offset;
            if (embedded)
                inspection_fields(reply, &e);
            if (inspect) {
                reply->bound = *p->archive != 0;
                const struct cc_selection *item = cc_covering_item(p, &e, id);
                if (item)
                    rc = plan_details(p, item, NULL, err);
            }
            reply->file = e;
            e = (struct cc_entry){0};
        } else if (!rc && embedded) {
            embedded_details(&e);
        }
        if (!rc && inspect && !reply) {
            fprintf(cc_output(), "project-archive\t%s\n", p->archive);
            const struct cc_selection *item = cc_covering_item(p, &e, id);
            if (item) {
                fputs("planned\t", cc_output());
                escaped(item->dest);
                fprintf(cc_output(), "\t%s\t", p->sources[item->source].uuid);
                escaped(item->path);
                fprintf(cc_output(), "\t%s", p->approved ? "approved" : "draft");
                rc = plan_details(p, item, NULL, err);
                fputc('\n', cc_output());
            }
        }
        cc_entry_clear(&e);
        return rc;
    }
    uint64_t first, count;
    if (cc_children(c, args[1], &first, &count, err))
        return cc_fail(err, "Cannot read directory");
    if (!strcmp(op, "folder-nodes") && (n == 3 || n == 4)) {
        if (cc_decimal(args[2], &offset) || offset > count) {
            goto bad;
        }
        if (n == 4 && strcmp(args[3], p->sources[id].info->token)) {
            return cc_fail(err, "The catalog changed. Refresh the project before browsing");
        }
        /* Offset refers to a child row, so successive pages never reread
         * earlier siblings. Bound work even in a very wide, file-only root. */
        uint64_t cursor = offset;
        unsigned folders = 0;
        while (cursor < count && cursor - offset < 65536 && folders < 64) {
            if (cc_cancelled) {
                return cc_fail(err, "Folder lookup cancelled");
            }
            struct cc_entry entry = {0};
            if (cc_row_meta(c, first + cursor, &entry, err)) {
                return -1;
            }
            if (entry.kind == CC_DIR) {
                fputs("folder\t", cc_output());
                escaped(entry.path);
                fputc('\n', cc_output());
                ++folders;
            }
            ++cursor;
            cc_entry_clear(&entry);
        }
        if (cursor < count) {
            fprintf(cc_output(), "next\t%" PRIu64 "\n", cursor);
        }
        return 0;
    }
    if (!strcmp(op, "usage") && (n == 2 || n == 3)) {
        if (n == 3 && cc_decimal(args[2], &limit))
            goto bad;
        return usage(c, first, count, limit, err);
    }
    if (!strcmp(op, "list") && (n == 2 || n == 4)) {
        if (n == 4 && (cc_decimal(args[2], &offset) || cc_decimal(args[3], &limit)))
            goto bad;
        for (uint64_t i = offset; i < count && i - offset < limit; i++) {
            struct cc_entry e = {0};
            if (cc_row(c, first + i, &e, err))
                return -1;
            int rc = row_fields(p, id, &e, false, err);
            cc_entry_clear(&e);
            if (rc)
                return rc;
        }
        return 0;
    }
bad:
    return cc_fail(err, "Unknown command or invalid arguments: %s", op);
}
