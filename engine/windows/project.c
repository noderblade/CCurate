/* The caller selects one explicit file. All paths decoded from it are display
 * values, including absolute catalog names and remembered mount points. */
#include "reader.h"
#include "../project/portable.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef _WIN32
#include "input.h"
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#endif

struct page {
    uint64_t offset, limit;
};

static void header(size_t count, struct page page)
{
    printf("page\t%zu\t%" PRIu64 "\n", count, page.offset);
}

static void cell(const char *text)
{
    putchar('\t');
    cc_reader_escape(text);
}

static void summary(const struct cc_project *p, const char *token)
{
    static const char *const goals[] = {"all", "subset", "decide"};
    size_t empty = 0, directories = 0, recorded = 0, aliases = 0;
    for (size_t i = 0; i < p->n; ++i) {
        const struct cc_selection *item = p->items + i;
        directories += item->kind == CC_DIR;
        empty += item->kind == CC_FILE && !item->key.size;
        recorded += !!item->n_facts;
        if (item->n_facts)
            aliases += item->n_facts - 1;
    }
    cc_reader_field("publication", token);
    cc_reader_field("label", p->name);
    cc_reader_field("state", p->approved ? "approved" : "draft");
    cc_reader_field("goal", goals[p->goal]);
    cc_reader_field("notes", p->notes);
    cc_reader_field("revision", p->revision);
    cc_reader_field("archive", p->archive);
    printf("undo\t%zu\nredo\t%zu\n", p->history.cursor, p->history.count - p->history.cursor);
    printf("sources\t%zu\nplacements\t%zu\nplanned_bytes\t%" PRIu64
           "\nfiles\t%zu\nempty\t%zu\nexplicit_directories\t%zu\ndecisions\t%zu\n"
           "placements_with_facts\t%zu\nadditional_originals\t%zu\n",
           p->count, p->n, p->planned_bytes, p->n - directories, empty, directories,
           p->n_decisions, recorded, aliases);
}

static const struct cc_selection *lookup(const struct cc_project *p, const char *dest)
{
    size_t lo = 0, hi = p->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const struct cc_selection *item = p->by_destination[mid];
        int cmp = cc_path_order(dest, item->dest);
        if (!cmp)
            return item;
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

static int plan(const struct cc_project *p, const char *folder, struct page page,
                struct cc_error *err)
{
    /* The shared destination index orders each subtree contiguously, even
     * for implicit parents and names containing punctuation or raw bytes. */
    size_t base = *folder ? strlen(folder) + 1 : 0, first = 0, last = p->n;
    if (base) {
        while (first < p->n && !cc_under(folder, p->by_destination[first]->dest))
            ++first;
        if (first == p->n)
            return cc_fail(err, "Folder is absent from the virtual output");
        if (!strcmp(folder, p->by_destination[first]->dest)) {
            if (p->by_destination[first]->kind != CC_DIR)
                return cc_fail(err, "Select a virtual folder");
            ++first;
        }
        last = first;
        while (last < p->n && cc_under(folder, p->by_destination[last]->dest))
            ++last;
    }
    for (unsigned pass = 0; pass < 2; ++pass) {
        size_t count = 0;
        for (size_t i = first; i < last;) {
            const struct cc_selection *item = p->by_destination[i];
            const char *name = item->dest;
            size_t end = base + strcspn(name + base, "/");
            bool implicit = name[end] != 0;
            uint64_t bytes = 0;
            size_t j = i;
            do {
                const struct cc_selection *child = p->by_destination[j++];
                if (child->kind == CC_FILE)
                    bytes += child->key.size;
            } while (j < last && !strncmp(name, p->by_destination[j]->dest, end) &&
                     p->by_destination[j]->dest[end] == '/');
            if (pass && count >= page.offset) {
                if (count - page.offset >= page.limit)
                    break;
                char *path = malloc(end + 1);
                if (!path)
                    return cc_fail(err, "Cannot allocate virtual folder name");
                memcpy(path, name, end);
                path[end] = 0;
                fputs(implicit || item->kind == CC_DIR ? "dir" : "file", stdout);
                cell(path);
                printf("\t%" PRIu64 "\t%zu\t%s\n", bytes, j - i,
                       implicit ? "implicit" : "planned");
                free(path);
            }
            ++count;
            i = j;
        }
        if (!pass)
            header(count, page);
    }
    return 0;
}

static const char *matching_path(const struct cc_selection *item, const char *text)
{
    if (!text)
        return item->n_facts > 1 && item->kind == CC_FILE && item->key.size ? item->path : NULL;
    if (strstr(item->dest, text))
        return item->dest;
    if (strstr(item->path, text))
        return item->path;
    for (uint32_t j = 1; j < item->n_facts; ++j)
        if (strstr(item->facts[j].alias, text))
            return item->facts[j].alias;
    return NULL;
}

static void filtered(const struct cc_project *p, const char *text, struct page page)
{
    for (unsigned pass = 0; pass < 2; ++pass) {
        size_t count = 0;
        for (size_t i = 0; i < p->n; ++i) {
            const struct cc_selection *item = p->by_destination[i];
            const char *path = matching_path(item, text);
            if (!path || count++ < page.offset || !pass)
                continue;
            fputs(item->kind == CC_DIR ? "dir" : "file", stdout);
            cell(item->dest);
            printf("\t%" PRIu64 "\t%u\tplanned", item->key.size, item->n_facts);
            cell(path);
            putchar('\n');
            if (count - page.offset >= page.limit)
                break;
        }
        if (!pass)
            header(count, page);
    }
}

static void details(const struct cc_project *p, const struct cc_selection *item)
{
    cc_reader_field("destination", item->dest);
    cc_reader_field("kind", item->kind == CC_FILE ? "file" : "folder");
    printf("bytes\t%" PRIu64 "\nrecorded_origins\t%u\n", item->key.size, item->n_facts);
    if (item->source == CC_NO_SOURCE) {
        cc_reader_field("creation", "Virtual folder");
        return;
    }
    const struct cc_source *s = p->sources + item->source;
    cc_reader_field("source", s->uuid);
    cc_reader_field("original", item->path);
    if (item->kind == CC_FILE && item->key.size) {
        char sha[129];
        cc_hex(item->key.sha512, 64, sha);
        cc_reader_field("SHA-512", sha);
    }
    if (item->n_facts) {
        const struct cc_fact *f = item->facts;
        printf("mode\t%04o\nuid\t%u\ngid\t%u\nmtime_ns\t%" PRId64
               "\nmetadata_bytes\t%u\n", f->mode & 07777, f->uid, f->gid, f->mtime_ns,
               f->metadata_size);
        cc_reader_field("ownership", f->meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric");
    }
}

static void origins(const struct cc_project *p, const struct cc_selection *item, struct page page)
{
    header(item->n_facts, page);
    for (uint64_t i = page.offset; i < item->n_facts && i - page.offset < page.limit; ++i) {
        const struct cc_fact *f = item->facts + i;
        const struct cc_stamp *stamp = p->stamps + f->stamp;
        fputs(i ? "alias" : "preferred", stdout);
        cell(p->sources[stamp->source].uuid);
        cell(stamp->label);
        cell(i ? f->alias : item->path);
        cell(stamp->token);
        printf("\t%04o\t%u\t%u\t%" PRId64 "\n", f->mode & 07777, f->uid, f->gid, f->mtime_ns);
    }
}

struct source_totals {
    uint64_t selected, bytes, original_paths, represented, sole;
    size_t previous;
};

static int sources(const struct cc_project *p, struct page page, struct cc_error *err)
{
    struct source_totals *stats = calloc(p->count, sizeof(*stats));
    if (p->count && !stats)
        return cc_fail(err, "Cannot calculate source totals");
    for (size_t i = 0; i < p->n; ++i) {
        const struct cc_selection *item = p->items + i;
        if (item->source == CC_NO_SOURCE)
            continue;
        ++stats[item->source].selected;
        if (item->kind == CC_FILE)
            stats[item->source].bytes += item->key.size;
        size_t distinct = 0;
        for (size_t j = 0; j < item->n_facts; ++j) {
            uint32_t source = p->stamps[item->facts[j].stamp].source;
            struct source_totals *t = stats + source;
            ++t->original_paths;
            if (t->previous != i + 1) {
                t->previous = i + 1;
                ++distinct;
                if (item->kind == CC_FILE)
                    t->represented += item->key.size;
            }
        }
        if (distinct == 1 && item->kind == CC_FILE)
            stats[item->source].sole += item->key.size;
    }
    header(p->count, page);
    for (uint64_t i = page.offset; i < p->count && i - page.offset < page.limit; ++i) {
        const struct cc_source *s = p->sources + i;
        const struct source_totals *t = stats + i;
        fputs("source", stdout);
        cell(s->uuid);
        cell(s->label);
        cell(s->token);
        cell(s->file);
        printf("\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\n",
               t->selected, t->bytes, t->original_paths, t->represented, t->sole);
    }
    free(stats);
    return 0;
}

static void decisions(const struct cc_project *p, struct page page)
{
    static const char *const kinds[] = {"review", "reject", "tag", "collection"};
    header(p->n_decisions, page);
    for (uint64_t i = page.offset; i < p->n_decisions && i - page.offset < page.limit; ++i) {
        const struct cc_decision *d = p->decisions + i;
        fputs(kinds[d->kind], stdout);
        if (d->key) {
            char sha[129];
            cc_hex(d->key->sha512, 64, sha);
            cell("content");
            cell(sha);
        } else {
            cell(p->sources[d->source].uuid);
            cell(d->path);
        }
        cell(d->name ? d->name : "");
        printf("\t%" PRIu64 "\n", d->key ? d->key->size : UINT64_C(0));
    }
}

static int project_query(const struct cc_project *p, const char *token, const char *op, int n,
                         char **args, struct cc_error *err)
{
    if (!strcmp(op, "info") && !n) {
        summary(p, token);
        return 0;
    }
    if (!strcmp(op, "verify") && !n) {
        puts("Project verified");
        return 0;
    }
    bool tree = !strcmp(op, "plan"), show = !strcmp(op, "show");
    bool links = !strcmp(op, "origins");
    const char *folder = "", *text = NULL;
    if (!strcmp(op, "find")) {
        if (!n || !*args[0])
            return cc_fail(err, "Supply nonempty search text");
        text = *args++;
        --n;
    }
    if ((links || show) && !n)
        return cc_fail(err, "Supply the recorded destination");
    if (tree || links || show) {
        if (n) {
            if ((!tree || strcmp(args[0], ".")) && cc_reader_path(args[0], err))
                return -1;
            folder = tree && !strcmp(args[0], ".") ? "" : args[0];
            --n;
            ++args;
        }
    }
    struct page page = {.limit = 100};
    if (n && (n != 2 || show || cc_reader_decimal(args[0], &page.offset) ||
              cc_reader_decimal(args[1], &page.limit) || !page.limit))
        return cc_fail(err, "Supply a nonnegative offset and a positive page size");
    if (tree)
        return plan(p, folder, page, err);
    if (text || !strcmp(op, "repeats")) {
        filtered(p, text, page);
        return 0;
    }
    if (links || show) {
        const struct cc_selection *item = lookup(p, folder);
        if (!item)
            return cc_fail(err, "Placement is absent from the saved plan");
        if (show)
            details(p, item);
        else
            origins(p, item, page);
    } else if (!strcmp(op, "sources"))
        return sources(p, page, err);
    else if (!strcmp(op, "decisions"))
        decisions(p, page);
    else
        return cc_fail(err, "Unknown project reader command. See --help");
    return 0;
}

FILE *cc_open_project_image(const char *file, struct cc_project *p, struct cc_error *err)
{
    uint64_t length = 0;
#ifdef _WIN32
    int fd = cc_windows_open(file, err);
    if (fd < 0)
        return NULL;
    if (cc_windows_size(fd, &length, err)) {
        close(fd);
        return NULL;
    }
#else
    int fd = open(file, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        flock(fd, LOCK_SH | LOCK_NB)) {
        if (fd >= 0)
            close(fd);
        cc_fail(err, "Choose an available regular project file");
        return NULL;
    }
    length = (uint64_t)st.st_size;
#endif
    FILE *stream = fdopen(fd, "rb");
    if (!stream) {
        close(fd);
        cc_fail(err, "Cannot open project for reading");
        return NULL;
    }
    if (cc_project_decode(stream, length, p, err)) {
        fclose(stream);
        return NULL;
    }
    return stream;
}

int cc_read_project(const char *file, const char *publication, const char *op, int n,
                    char **args, struct cc_error *err)
{
    struct cc_project p = {0};
    FILE *stream = cc_open_project_image(file, &p, err);
    int rc = stream ? fclose(stream) : -1;
    if (!rc) {
        char token[65];
        cc_hex(p.prior, 32, token);
        if (publication && strcmp(publication, token))
            rc = cc_fail(err, "Project publication changed. Open the project again.");
        else
            rc = project_query(&p, token, op, n, args, err);
    }
    cc_project_release(&p);
    return rc;
}
