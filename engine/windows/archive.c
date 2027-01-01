/* Ledger browsing never opens recorded names. Only the explicit payload
 * commands and restore can use a separate user-selected root. Restore
 * writes only after a successful review to another local folder. */
#include "reader.h"
#include "../transfer/internal.h"
#ifdef _WIN32
#include "input.h"
#include <io.h>
#else
#include <sys/file.h>
#endif

#ifndef _WIN32
static bool same_publication(int fd, const struct stat *before)
{
    struct stat after;
    if (fstat(fd, &after) || after.st_size != before->st_size)
        return false;
#ifdef __APPLE__
    struct timespec a = before->st_ctimespec, b = after.st_ctimespec;
#else
    struct timespec a = before->st_ctim, b = after.st_ctim;
#endif
    return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
}
#endif

struct page {
    uint64_t offset, limit;
};

static void page_header(size_t count, struct page page)
{
    printf("page\t%zu\t%" PRIu64 "\n", count, page.offset);
}

static void cell(const char *text)
{
    putchar('\t');
    cc_reader_escape(text);
}

static const char *state(const struct cc_operation *op)
{
    return op->state == CC_COMPLETE ? "complete" : op->state == CC_READY ? "staged" : "pending";
}

static void summary(const struct cc_book *book, const char *token)
{
    size_t files = 0, completed = 0, events = 0, originals = 0;
    uint64_t bytes = 0;
    for (size_t i = 0; i < book->count; ++i) {
        const struct cc_operation *op = book->ops + i;
        const struct cc_entry *entry = &op->item.origins->entry;
        originals += op->item.count;
        if (entry->kind == CC_FILE) {
            ++files;
            bytes += entry->key.size;
        }
        completed += op->state == CC_COMPLETE;
    }
    for (const struct cc_event *ev = book->events; ev; ev = ev->next)
        ++events;
    cc_reader_field("publication", token);
    cc_reader_field("archive", book->uuid);
    printf("revision\t%" PRIu64 "\nplacements\t%zu\ncompleted\t%zu\npending\t%zu\n"
           "sources\t%zu\nfiles\t%zu\ndirectories\t%zu\nlogical_bytes\t%" PRIu64
           "\noriginals\t%zu\nmapping_events\t%zu\n",
           book->sequence, book->count, completed, book->count - completed, book->nsources,
           files, book->count - files, bytes, originals, events);
    cc_reader_field("evidence", "Ledger only. Live archive files were not checked.");
}

static void details(const struct cc_operation *op)
{
    const struct cc_placement *item = &op->item;
    const struct cc_origin *o = item->origins;
    const struct cc_entry *e = &o->entry;
    cc_reader_field("destination", item->dest);
    cc_reader_field("executed", op->executed ? op->executed : item->dest);
    cc_reader_field("state", state(op));
    cc_reader_field("kind", e->kind == CC_FILE ? "file" : "folder");
    printf("completed_unix\t%" PRIu64 "\nbytes\t%" PRIu64 "\nrecorded_origins\t%zu\n",
           op->completed, e->key.size, item->count);
    if (item->count) {
        cc_reader_field("source", o->uuid);
        cc_reader_field("original", e->path);
    } else {
        cc_reader_field("creation", "User-created folder");
    }
    const char *supplier = op->supplier ? item->origins[op->supplier - 1].uuid :
                           op->state != CC_INTENT && e->kind == CC_FILE && e->key.size
                             ? "reused" : "none";
    cc_reader_field("supplier", supplier);
    if (e->kind == CC_FILE && e->key.size) {
        char sha[129];
        cc_hex(e->key.sha512, 64, sha);
        cc_reader_field("SHA-512", sha);
    }
    printf("mode\t%04o\nuid\t%u\ngid\t%u\nmtime_ns\t%" PRId64 "\nmetadata_bytes\t%zu\n",
           e->mode & 07777, e->uid, e->gid, e->mtime_ns, e->metadata_size);
    cc_reader_field("ownership", e->meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric");
}

static void origins(const struct cc_operation *op, struct page page)
{
    const struct cc_placement *item = &op->item;
    page_header(item->count, page);
    for (uint64_t i = page.offset; i < item->count && i - page.offset < page.limit; ++i) {
        const struct cc_origin *o = item->origins + i;
        const struct cc_entry *e = &o->entry;
        fputs(i ? "alias" : "preferred", stdout);
        cell(o->uuid);
        cell(o->label);
        cell(e->path);
        cell(i + 1 == op->supplier ? "supplier" : "");
        printf("\t%04o\t%u\t%u\t%" PRId64 "\n", e->mode & 07777, e->uid, e->gid, e->mtime_ns);
    }
}

static void events(const struct cc_book *book, struct page page)
{
    size_t n = 0;
    for (const struct cc_event *ev = book->events; ev; ev = ev->next)
        ++n;
    page_header(n, page);
    n = 0;
    for (const struct cc_event *ev = book->events; ev; ev = ev->next) {
        if (n++ < page.offset)
            continue;
        if (n - page.offset > page.limit)
            break;
        fputs(*ev->to ? "move" : "remove", stdout);
        cell(ev->from);
        cell(ev->to);
        printf("\t%" PRIu64 "\n", ev->when);
    }
}

static void sources(const struct cc_book *book, struct page page)
{
    page_header(book->nsources, page);
    for (uint64_t i = page.offset; i < book->nsources && i - page.offset < page.limit; ++i) {
        const struct cc_book_source *source = book->sources + i;
        size_t names = 0, supplied = 0;
        uint64_t bytes = 0;
        for (size_t j = 0; j < book->count; ++j) {
            const struct cc_operation *op = book->ops + j;
            for (size_t k = 0; k < op->item.count; ++k) {
                const struct cc_origin *o = op->item.origins + k;
                /* The decoder interns original labels per ledger source. */
                if (o->label != source->label)
                    continue;
                ++names;
                if (op->state == CC_COMPLETE && k + 1 == op->supplier) {
                    ++supplied;
                    bytes += o->entry.key.size;
                }
            }
        }
        fputs("source", stdout);
        cell(source->uuid);
        cell(source->label);
        cell(source->root);
        printf("\t%zu\t%zu\t%" PRIu64 "\n", names, supplied, bytes);
    }
}

static int order(const void *a, const void *b)
{
    const struct cc_operation *const *x = a, *const *y = b;
    return cc_transfer_order((*x)->item.dest, (*y)->item.dest);
}

static const char *hit(const struct cc_operation *op, const char *text)
{
    const struct cc_placement *p = &op->item;
    if (!text)
        return p->count > 1 && p->origins->entry.kind == CC_FILE && p->origins->entry.key.size
                   ? p->origins->entry.path : NULL;
    if (strstr(p->dest, text))
        return p->dest;
    if (op->executed && strstr(op->executed, text))
        return op->executed;
    for (size_t i = 0; i < p->count; ++i)
        if (strstr(p->origins[i].entry.path, text))
            return p->origins[i].entry.path;
    return NULL;
}

/* Parent-before-descendant ordering keeps each synthetic directory contiguous.
 * Count first, then emit the requested bounded page without storing path copies. */
static int listing(const struct cc_operation **items, size_t count, const char *folder,
                   const char *text, struct page page, struct cc_error *err)
{
    size_t base = folder ? strlen(folder) : 0;
    size_t first = 0, last = count;
    if (base) {
        while (first < count && cc_transfer_order(items[first]->item.dest, folder) < 0)
            ++first;
        bool explicit = first < count && !strcmp(items[first]->item.dest, folder);
        if (explicit && items[first]->item.origins->entry.kind != CC_DIR)
            return cc_fail(err, "Choose an archive folder");
        first += explicit;
        last = first;
        while (last < count && !strncmp(folder, items[last]->item.dest, base) &&
               items[last]->item.dest[base] == '/')
            ++last;
        if (!explicit && last == first)
            return cc_fail(err, "Folder absent from the archive");
        ++base;
    }
    for (int pass = 0; pass < 2; ++pass) {
        size_t total = 0;
        for (size_t i = first; i < last;) {
            const struct cc_operation *op = items[i];
            const char *path = op->item.dest;
            const char *match = folder ? NULL : hit(op, text);
            if (!folder && !match) {
                ++i;
                continue;
            }
            size_t end = folder ? base + strcspn(path + base, "/") : strlen(path);
            bool implicit = path[end] != 0;
            uint64_t bytes = 0;
            size_t j = i;
            do {
                const struct cc_entry *e = &items[j++]->item.origins->entry;
                if (e->kind == CC_FILE)
                    bytes += e->key.size;
            } while (folder && j < last && !strncmp(path, items[j]->item.dest, end) &&
                     items[j]->item.dest[end] == '/');
            if (pass && total >= page.offset) {
                if (total - page.offset >= page.limit)
                    break;
                char *name = malloc(end + 1);
                if (!name)
                    return cc_fail(err, "Cannot allocate archive path");
                memcpy(name, path, end);
                name[end] = 0;
                fputs(implicit || op->item.origins->entry.kind == CC_DIR ? "dir" : "file", stdout);
                cell(name);
                free(name);
                printf("\t%" PRIu64 "\t%zu\t%s", bytes, folder ? j - i : op->item.count,
                       implicit ? "implicit" : state(op));
                if (match)
                    cell(match);
                putchar('\n');
            }
            ++total;
            i = j;
        }
        if (!pass)
            page_header(total, page);
    }
    return 0;
}

static int query(const struct cc_book *book, const char *token, const char *op, int n,
                 char **args, struct cc_error *err)
{
#ifdef _WIN32
    if (!strcmp(op, "restore-check") || !strcmp(op, "restore"))
        return cc_windows_restore(book, token, !strcmp(op, "restore-check"), n, args, err);
#endif
    if (!strcmp(op, "verify") && !n) {
        puts("Archive ledger verified");
        return 0;
    }
    if (!strcmp(op, "info") && !n) {
        summary(book, token);
        return 0;
    }
    if (!strcmp(op, "reconcile"))
        return cc_archive_reconcile(book, n, args, err);
    if (!strcmp(op, "payload") && n >= 2) {
        struct cc_payload_scope scope = {.file = args[0]};
#ifdef _WIN32
        scope.times = n == 3 && !strcmp(args[2], "--times");
#endif
        if (n != 2 && !scope.times)
            return cc_fail(err, "Unsupported file check option");
        if (cc_reader_path(args[0], err) || !cc_safe_dest(args[0]))
            return cc_fail(err, "Choose a recorded archive file");
        return cc_read_payloads(book, args[1], &scope, err);
    }
    if (!strcmp(op, "payloads") && n) {
        struct cc_payload_scope scope = {0};
        int i = 1;
        if (i + 1 < n && !strcmp(args[i], "--folder")) {
            scope.folder = args[++i];
            if (cc_reader_path(args[i], err) || !cc_safe_dest(scope.folder))
                return cc_fail(err, "Choose a recorded archive folder");
            ++i;
        }
#ifdef _WIN32
        if (i < n && !strcmp(args[i], "--times")) {
            scope.times = true;
            ++i;
        }
#endif
        if (i < n && !strcmp(args[i], "--details")) {
            scope.details = true;
            ++i;
        }
        if (i != n)
            return cc_fail(err, "Unsupported archive check option or option order");
        return cc_read_payloads(book, args[0], &scope, err);
    }
    const char *folder = NULL, *text = NULL;
    bool show = !strcmp(op, "show"), aliases = !strcmp(op, "origins");
    if (show || aliases || !strcmp(op, "list")) {
        if ((show || aliases) && !n)
            return cc_fail(err, "Supply the recorded output path");
        folder = n ? *args++ : ".";
        if (n)
            --n;
        if (!show && !aliases && !strcmp(folder, "."))
            folder = "";
        else if (cc_reader_path((char *)folder, err))
            return -1;
    } else if (!strcmp(op, "find")) {
        if (!n || !*args[0])
            return cc_fail(err, "Supply nonempty search text");
        text = *args++;
        --n;
    }
    struct page page = {.limit = 100};
    if (n && (n != 2 || show || cc_reader_decimal(args[0], &page.offset) ||
              cc_reader_decimal(args[1], &page.limit) || !page.limit))
        return cc_fail(err, "Supply a nonnegative offset and a positive page size");
    if (show || aliases) {
        for (size_t i = 0; i < book->count; ++i) {
            const struct cc_operation *item = book->ops + i;
            if (strcmp(folder, item->item.dest))
                continue;
            if (show)
                details(item);
            else
                origins(item, page);
            return 0;
        }
        return cc_fail(err, "Placement is absent from the saved ledger");
    }
    if (!strcmp(op, "events")) {
        events(book, page);
        return 0;
    }
    if (!strcmp(op, "sources")) {
        sources(book, page);
        return 0;
    }
    if (!folder && !text && strcmp(op, "repeats"))
        return cc_fail(err, "Unknown archive command. See --help");
    const struct cc_operation **items = calloc(book->count + 1, sizeof(*items));
    if (!items)
        return cc_fail(err, "Cannot allocate the archive folder index");
    for (size_t i = 0; i < book->count; ++i)
        items[i] = book->ops + i;
    qsort(items, book->count, sizeof(*items), order);
    int rc = listing(items, book->count, folder, text, page, err);
    free(items);
    return rc;
}

int cc_read_archive(const char *file, const char *publication, const char *op, int n,
                    char **args, struct cc_error *err)
{
    uint64_t size = 0;
#ifdef _WIN32
    int fd = cc_windows_open(file, err);
    if (fd < 0)
        return -1;
    if (cc_windows_size(fd, &size, err)) {
        close(fd);
        return -1;
    }
#else
    int fd = open(file, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        flock(fd, LOCK_SH | LOCK_NB)) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err, "Choose an available regular archive ledger");
    }
    size = (uint64_t)st.st_size;
#endif
    struct cc_book book = {.root = -1, .control = -1, .db = fd};
    int rc = cc_read_ledger(&book, size, err);
#ifndef _WIN32
    if (!rc && !same_publication(fd, &st))
        rc = cc_fail(err, "Archive changed during validation");
#endif
    if (!rc) {
        uint8_t input[36 + 32], digest[32];
        char token[65];
        memcpy(input, book.uuid, 36);
        memcpy(input + 36, book.digest, 32);
        if (cc_sha256(input, sizeof(input), digest))
            rc = cc_fail(err, "Cannot check archive publication");
        else {
            cc_hex(digest, 32, token);
            rc = publication && strcmp(publication, token)
                     ? cc_fail(err, "Archive publication changed. Open the ledger again.")
                     : query(&book, token, op, n, args, err);
        }
    }
#ifndef _WIN32
    if (!rc && !same_publication(fd, &st))
        rc = cc_fail(err, "Archive changed during inspection");
#endif
    close(fd);
    cc_release_ledger(&book);
    return rc;
}
