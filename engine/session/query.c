#include "directory.h"
#include "internal.h"
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void escaped(const char *s)
{
    while (*s) {
        unsigned char ch = *s++;
        if (ch < 32 || ch >= 127 || ch == '%')
            fprintf(cc_output(), "%%%02X", ch);
        else
            fputc(ch, cc_output());
    }
}
static int decimal(const char *s, uint64_t *v)
{
    char *end;
    errno = 0;
    *v = strtoull(s, &end, 10);
    return !*s || *s == '-' || *end || errno;
}

static int status(struct cc_project *p, struct cc_error *err)
{
    uint64_t size = 0;
    for (size_t i = 0; i < p->n; i++) {
        if (UINT64_MAX - size < p->items[i].key.size)
            return cc_fail(err, "Plan size overflow");
        if (p->items[i].kind == CC_FILE)
            size += p->items[i].key.size;
    }
    fprintf(cc_output(), "project\t");
    escaped(p->name);
    fprintf(cc_output(), "\t%d\t%zu\t%" PRIu64 "\t%s\n", p->approved, p->n, size, p->snapshot);
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = p->sources + i;
        const struct cc_info *info = s->info;
        struct stat st = {0};
        fprintf(cc_output(), "source\t%s\t", s->uuid);
        escaped(info ? info->label : s->label);
        fputc('\t', cc_output());
        if (s->online)
            escaped(s->binding);
        fputc('\t', cc_output());
        escaped(s->file);
        if (!info) {
            fprintf(cc_output(), "\t0\t0\t0\t0\t0\t0\tMissing catalog\t0\tmissing\n");
            continue;
        }
        stat(s->file, &st);
        fprintf(cc_output(),
                "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%jd\t",
                info->files, info->groups, info->logical_bytes, info->unique_bytes,
                info->unverified, (intmax_t)st.st_size);
        escaped(info->note);
        fprintf(cc_output(), "\t%" PRIu64 "\t%s\t%" PRId64 "\t%" PRIu64, info->dirs,
                strcmp(s->token, info->token) ? "changed" : "current", info->scanned, info->empty);
        fprintf(cc_output(), "\t%s\t%s\t%s\t",
                s->volume_conflict ? "conflict"
                : s->online        ? "available"
                                   : "offline",
                s->volume, s->observed.volume);
        escaped(s->binding);
        fprintf(cc_output(), "\t%s\n", info->token);
    }
    return 0;
}

/* Resolve only visible placements. Availability here is advisory. The
 * transfer still opens, hashes and verifies the actual supplier. */
static int plan_details(struct cc_project *p, const struct cc_selection *a, struct cc_error *err)
{
    if (!a->n_facts) {
        fputs("\tdraft", cc_output());
        return 0;
    }
    const struct cc_stamp *original = &p->stamps[a->facts[0].stamp];
    const char *state = a->kind == CC_DIR ? "directory" : "review";
    const struct cc_source *supplier = NULL;
    for (uint32_t j = 0; a->kind != CC_DIR && j < a->n_facts; ++j) {
        const struct cc_stamp *stamp = &p->stamps[a->facts[j].stamp];
        const struct cc_source *s = &p->sources[stamp->source];
        if (!s->info) {
            if (!supplier)
                state = "missing";
            continue;
        }
        int eligible = cc_approved_donor(p, a, j, err);
        if (eligible < 0)
            return -1;
        if (!eligible)
            continue;
        if (!supplier) {
            supplier = s;
            state = "offline";
        }
        if (s->online) {
            supplier = s;
            state = j ? "alternate" : "selected";
            break;
        }
    }
    fprintf(cc_output(), "\t%s\t", state);
    escaped(original->label);
    fprintf(cc_output(), "\t%04o\t%" PRId64 "\t", a->facts[0].mode & 07777, a->facts[0].mtime_ns);
    if (supplier)
        escaped(supplier->info->label);
    return 0;
}

static int row_fields(struct cc_project *p, int id, struct cc_entry *e, bool details,
                      struct cc_error *err)
{
    char hash[129] = "";
    const char *names[] = {"unknown", "file", "dir", "link", "special"};
    uint64_t paths = e->verified, sources = e->verified;
    if (e->verified) {
        cc_hex(e->key.sha512, 64, hash);
        if (e->key.size && cc_matches(p, &e->key, NULL, &paths, &sources, err))
            return -1;
    }
    fprintf(cc_output(), "row\t%s\t", names[e->kind]);
    escaped(e->path);
    fprintf(cc_output(), "\t%" PRIu64 "\t%d\t%" PRIu64 "\t%" PRIu64 "\t%d\t%" PRId64 "\t%s",
            e->key.size, e->verified, paths, sources, cc_covered(p, e, id), e->mtime_ns, hash);
    if (details)
        fprintf(cc_output(), "\t%s\t%" PRId64 "\t%04o\t%u\t%u",
                e->meta_flags & CC_META_PARTIAL ? "partial" : "complete", e->btime_ns,
                e->mode & 07777, e->uid, e->gid);
    else if (e->meta_flags & CC_META_PARTIAL)
        fputs("\tpartial", cc_output());
    fputc('\n', cc_output());
    return 0;
}

int print_row(struct cc_project *p, int id, struct cc_entry *e, struct cc_error *err)
{
    return row_fields(p, id, e, true, err);
}

static void match(const char *uuid, struct cc_entry *e)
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
    if (p->missing)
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

int query(struct cc_project *p, const char *op, int n, char **args, struct cc_error *err)
{
    uint64_t offset = 0, limit = 500;
    if (!strcmp(op, "status") && !n)
        return status(p, err);
    if (!strcmp(op, "exposure") && n > 0)
        return cc_exposure(p, n, args, err);
    if (!strcmp(op, "donors") && n == 0)
        return cc_donors(p, err);
    if (!strcmp(op, "capacity"))
        return cc_capacity(p, n, args, err);
    if (!strcmp(op, "compare"))
        return cc_compare(p, n, args, err);
    if (!strcmp(op, "content") && n == 2) {
        if (decimal(args[0], &offset) || decimal(args[1], &limit))
            goto bad;
        return cc_content(p, offset, limit, show_content, p, err);
    }
    bool detailed = !strcmp(op, "plan-details");
    if ((detailed || !strcmp(op, "plan")) && (n == 0 || n == 2)) {
        if (n && (decimal(args[0], &offset) || decimal(args[1], &limit)))
            goto bad;
        for (uint64_t i = offset; i < p->n && i - offset < limit; i++) {
            struct cc_selection *a = p->items + i;
            uint64_t paths = 1, sources;
            if (a->n_facts)
                paths = a->n_facts;
            else if (a->kind == CC_FILE && a->key.size &&
                     cc_matches(p, &a->key, NULL, &paths, &sources, err))
                return -1;
            fprintf(cc_output(), "item\t");
            escaped(a->dest);
            fprintf(cc_output(), "\t%" PRIu64 "\t%s\t", a->key.size, p->sources[a->source].uuid);
            escaped(a->path);
            fprintf(cc_output(), "\t%" PRIu64, paths);
            if (detailed && plan_details(p, a, err))
                return -1;
            fputc('\n', cc_output());
        }
        return 0;
    }
    if (!strcmp(op, "search") && n == 3) {
        if (decimal(args[1], &offset) || decimal(args[2], &limit))
            goto bad;
        for (size_t i = 0; i < p->count && limit; i++) {
            struct cc_source *s = p->sources + i;
            if (!s->catalog)
                continue;
            for (uint64_t j = 0; j < s->info->rows && limit; j++) {
                if (cc_cancelled)
                    return cc_fail(err, "Cancelled");
                struct cc_entry e = {0};
                if (cc_row_meta(s->catalog, j, &e, err))
                    return -1;
                if (strcasestr(e.path, args[0])) {
                    if (offset)
                        offset--;
                    else {
                        match(s->uuid, &e);
                        limit--;
                    }
                }
                cc_entry_clear(&e);
            }
        }
        return 0;
    }
    if (n < 1)
        goto bad;
    int id = cc_source_id(p, args[0]);
    if (id < 0 || !p->sources[id].catalog)
        return cc_fail(err, "Locate the source catalog first");
    struct cc_catalog *c = p->sources[id].catalog;
    if (!strcmp(op, "directory")) {
        if (n != 6 || decimal(args[4], &offset) || decimal(args[5], &limit) ||
            (*args[1] && !cc_valid_path(args[1])))
            goto bad;
        return cc_directory(p, id, args[1], args[2], args[3], offset, limit, err);
    }
    if (!strcmp(op, "exclusions") && n == 1) {
        const struct cc_info *info = p->sources[id].info;
        for (size_t i = 0; i < info->n_exclude; i++) {
            fprintf(cc_output(), "exclude\t");
            escaped(info->exclude[i]);
            fputc('\n', cc_output());
        }
        return 0;
    }
    if ((!strcmp(op, "single") && n == 3) || (!strcmp(op, "pair") && n == 4)) {
        int other = n == 4 ? cc_source_id(p, args[1]) : -1;
        if ((n == 4 && (other < 0 || other == id)) || decimal(args[n - 2], &offset) ||
            decimal(args[n - 1], &limit))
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
    if (!strcmp(op, "locations") && n == 2) {
        struct cc_entry e = {0};
        if (cc_lookup(c, args[1], &e, err))
            return cc_fail(err, "No such file");
        struct cc_placement item = {0};
        uint64_t paths, sources;
        int rc = 0;
        if (e.verified && e.key.size) {
            rc = cc_matches(p, &e.key, &item, &paths, &sources, err);
            if (!rc)
                for (size_t i = 0; i < item.count; i++)
                    match(item.origins[i].uuid, &item.origins[i].entry);
        } else
            match(args[0], &e);
        cc_drop_placement(&item);
        cc_entry_clear(&e);
        return rc;
    }
    uint64_t first, count;
    if (cc_children(c, args[1], &first, &count, err))
        return cc_fail(err, "Cannot read directory");
    if (!strcmp(op, "usage") && (n == 2 || n == 3)) {
        if (n == 3 && decimal(args[2], &limit))
            goto bad;
        return usage(c, first, count, limit, err);
    }
    if (!strcmp(op, "list") && (n == 2 || n == 4)) {
        if (n == 4 && (decimal(args[2], &offset) || decimal(args[3], &limit)))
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
