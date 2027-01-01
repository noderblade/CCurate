/* Only the catalogs explicitly named in this request participate. A
 * project supplies an optional coverage index, never paths to open. */
#include "reader.h"
#include "../project/portable.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

struct group_page {
    struct cc_project *p;
    uint64_t count, limit;
    bool plan;
};

static int emit_group(const char *uuid, struct cc_entry *entry, uint64_t paths, size_t sources,
                      void *context)
{
    struct group_page *page = context;
    if (++page->count > page->limit)
        return 0;
    char sha[129];
    cc_hex(entry->key.sha512, sizeof(entry->key.sha512), sha);
    const struct cc_selection *item = cc_covering_item(page->p, entry, 0);
    printf("group\t%s\t", uuid);
    cc_reader_escape(entry->path);
    printf("\t%" PRIu64 "\t%s\t%" PRIu64 "\t%zu\t%s\t", entry->key.size, sha, paths,
           sources, item ? "planned" : page->plan ? "outside" : "no_plan");
    if (item)
        cc_reader_escape(item->dest);
    putchar('\n');
    return 0;
}

static int locations(struct cc_project *p, const char *uuid, char *path, uint64_t offset,
                     uint64_t limit, struct cc_error *err)
{
    int id = cc_source_id(p, uuid);
    if (id < 0 || !p->sources[id].catalog || cc_reader_path(path, err))
        return cc_fail(err, "Choose a file inside the comparison");
    struct cc_entry e = {0};
    int rc = cc_lookup(p->sources[id].catalog, path, &e, err);
    if (rc || !e.verified || e.kind != CC_FILE || !e.key.size) {
        rc = cc_fail(err, "Only verified nonempty files have a content group");
    } else {
        char sha[129];
        cc_hex(e.key.sha512, sizeof(e.key.sha512), sha);
        printf("key\t%s\t%" PRIu64 "\n", sha, e.key.size);
        rc = cc_reader_matches(p, &e.key, NULL, offset, limit, err);
    }
    cc_entry_clear(&e);
    return rc;
}

/* Compare only recorded path components. Matching spellings are a reason
 * for caution, never evidence of mounted hardware or independent copies. */
static bool recorded_parent(const char *base, const char *path)
{
    size_t len = strlen(base);
    if (!len || strncmp(base, path, len))
        return false;
    char slash = *base == '/' ? '/' : '\\';
    return base[len - 1] == slash || !path[len] || path[len] == slash;
}

static int compare(struct cc_project *p, bool plan, int n, char **args, struct cc_error *err)
{
    bool groups = n >= 3 && !strcmp(args[0], "--groups");
    bool members = n >= 3 && !strcmp(args[0], "--locations");
    bool panel = n >= 4 && !strcmp(args[0], "--panel");
    int i = panel ? 4 : groups || members ? 3 : 0;
    uint64_t offset, limit;
    if (n - i < 5 || (n - i - 2) % 3 || cc_reader_decimal(args[i], &offset) ||
        cc_reader_decimal(args[i + 1], &limit) || !limit || limit > 1000)
        return cc_fail(err, "Supply the page position, page size (1–1000) and selected catalogs");
    i += 2;
    size_t expected = p->count;
    int count = (n - i) / 3;
    if (count > 4096)
        return cc_fail(err, "Select at most 4096 sources");
    char *ids[4096 + 4];
    int used = 0;
    if (panel)
        for (; used < 4; ++used)
            ids[used] = args[used];

    bool partial = false;
    for (; i < n; i += 3) {
        if (strcmp(args[i], "--catalog"))
            return cc_fail(err, "Supply each selected catalog and its publication");
        char *active = NULL;
        if (cc_reviewed_catalog(p, args[i + 1], args[i + 2], &active, err))
            return -1;
        if (plan && p->count != expected)
            return cc_fail(err, "Choose only catalogs from the selected project");
        ids[used++] = active;
        int id = cc_source_id(p, active);
        const struct cc_info *m = p->sources[id].info;
        partial |= m->unverified || !m->scanned;
        printf("source\t%s\t", active);
        cc_reader_escape(m->label);
        printf("\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRId64 "\t%zu\n",
               m->groups, m->unique_bytes, m->unverified, m->scanned, m->n_exclude);
        for (size_t j = 0; j < p->count; ++j) {
            const struct cc_info *other = p->sources[j].info;
            if ((int)j == id || !other)
                continue;
            if (recorded_parent(other->root, m->root) || recorded_parent(m->root, other->root)) {
                printf("overlap\t%s\t%s\n", active, other->uuid);
                break;
            }
        }
    }
    printf("scope\t%d\t%zu\t%s\t%s\n", count, expected,
           !plan ? "no_plan" : p->approved ? "approved" : "draft", partial ? "partial" : "verified");
    if (members)
        return locations(p, args[1], args[2], offset, limit, err);
    if (!groups)
        return cc_combinations(p, used, ids, offset, limit, err);

    /* A single look-ahead group provides Next without materializing the
     * result or counting the entire remaining tail on every request. */
    struct group_page page = {.p = p, .limit = limit, .plan = plan};
    int rc = cc_filtered_content(p, used, ids, args[1], args[2], offset, limit + 1,
                                 emit_group, &page, err);
    if (!rc)
        printf("more\t%d\n", page.count > limit);
    return rc;
}

int cc_reader_compare(int n, char **args, struct cc_error *err)
{
    struct cc_project p = {0};
    FILE *image = NULL;
    int rc = -1;
    if (n >= 3 && !strcmp(args[0], "--plan")) {
        image = cc_open_project_image(args[1], &p, err);
        if (!image)
            goto done;
        char publication[65];
        cc_hex(p.prior, sizeof(p.prior), publication);
        if (strcmp(publication, args[2])) {
            cc_fail(err, "Project publication changed. Review the saved plan again");
            goto done;
        }
        args += 3;
        n -= 3;
    }
    rc = compare(&p, image != NULL, n, args, err);
done:
    if (image)
        fclose(image);
    cc_project_release(&p);
    return rc;
}
