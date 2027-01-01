/* Offline queries shared by the Windows reader and the POSIX test harness.
 * Never open a root, relative path or symbolic link stored in a catalog. */
#include "reader.h"
#include "win_media.h"
#include "ccurate/embedded.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef _WIN32
#include "input.h"
#include "execution.h"
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#endif

static const char help[] =
    "CCurate offline project, catalog and archive reader\n"
#ifdef _WIN32
    "ccurate-reader scan NEW_CATALOG ROOT LABEL COMMENT --whole|--exclude PATH [PATH ...]\n"
    "ccurate-reader scope ROOT RELATIVE_FOLDER OFFSET\n"
    "ccurate-reader --publication TOKEN review-refresh CATALOG ROOT NEW_CATALOG MODE\n"
    "ccurate-reader --publication TOKEN refresh CATALOG ROOT NEW_CATALOG MODE REVIEW\n"
    "Use --incremental, --rehash or --retry ESCAPED_PATH. The new path must be unused.\n"
    "Only the primary stream is indexed. Reparse points are never followed.\n"
#endif
    "ccurate-reader info|verify CATALOG\n"
    "ccurate-reader find CATALOG TEXT [OFFSET LIMIT]\n"
    "ccurate-reader repeats|issues CATALOG [OFFSET LIMIT]\n"
    "ccurate-reader list CATALOG [DIRECTORY [OFFSET LIMIT]]\n"
    "ccurate-reader show CATALOG PATH\n"
    "ccurate-reader locations CATALOG PATH [OFFSET LIMIT]\n"
#ifdef _WIN32
    "ccurate-reader review-relocate ROOT LEDGER_PUBLICATION FROM TO\n"
    "ccurate-reader relocate ROOT LEDGER_PUBLICATION FROM TO REVIEW\n"
    "ccurate-reader review-copy PROJECT PUBLICATION TARGET NEW_BOUND_PROJECT "
    "[--source CATALOG TOKEN ROOT_OR_DASH] ...\n"
    "ccurate-reader execute-copy PROJECT PUBLICATION TARGET NEW_BOUND_PROJECT REVIEW "
    "[--source CATALOG TOKEN ROOT_OR_DASH] ...\n"
    "  Use - instead of NEW_BOUND_PROJECT to resume an already bound project.\n"
#endif
    "ccurate-reader check-file CATALOG PATH LOCAL_FILE\n"
#ifdef CC_READER_MEDIA
    "ccurate-reader --publication TOKEN media-preview CATALOG PATH LOCAL_FILE\n"
    "ccurate-reader --publication TOKEN media-quality CATALOG PATH CHECKS\n"
    "  Add 1 for dates, 2 for unavailable fields and 4 for extension checks.\n"
    "ccurate-reader --publication TOKEN media-similarity CATALOG PATH LOCAL_FILE\n"
    "  REFERENCE_CATALOG REFERENCE_TOKEN REFERENCE_PATH REFERENCE_LOCAL_FILE\n"
#endif
    "ccurate-reader disk-usage [--plan PROJECT TOKEN] DEPTH ORDER CURSOR -|UUID|plan DIRECTORY "
    "[--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader search-catalogs [--plan PROJECT TOKEN] QUERY OFFSET LIMIT "
    "--catalog CATALOG TOKEN [--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader compare-catalogs [--plan PROJECT TOKEN] "
    "[--panel TOP LEFT SIDE | --groups DIMENSION VALUE | --locations UUID PATH] "
    "OFFSET LIMIT --catalog CATALOG TOKEN [--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader archive-info|archive-verify LEDGER\n"
    "ccurate-reader archive-list LEDGER [DIRECTORY [OFFSET LIMIT]]\n"
    "ccurate-reader archive-find LEDGER TEXT [OFFSET LIMIT]\n"
    "ccurate-reader archive-repeats|archive-sources|archive-events LEDGER [OFFSET LIMIT]\n"
    "ccurate-reader archive-show LEDGER DESTINATION\n"
#ifdef _WIN32
    "ccurate-reader archive-restore-check LEDGER ARCHIVE_ROOT UUID TARGET [SUBTREE]\n"
    "ccurate-reader archive-restore LEDGER ARCHIVE_ROOT UUID TARGET REVIEW_TOKEN [SUBTREE]\n"
    "ccurate-reader archive-payload LEDGER DESTINATION ARCHIVE_ROOT [--times]\n"
    "ccurate-reader archive-payloads LEDGER ARCHIVE_ROOT [--folder DIRECTORY] [--times] [--details]\n"
    "  --times also compares modification and known creation times at 100 ns precision.\n"
#else
    "ccurate-reader archive-payload LEDGER DESTINATION ARCHIVE_ROOT\n"
    "ccurate-reader archive-payloads LEDGER ARCHIVE_ROOT [--folder DIRECTORY] [--details]\n"
#endif
    "ccurate-reader archive-reconcile LEDGER PROJECT [--project-publication TOKEN] "
    "[--live ARCHIVE_ROOT] [--all] [OFFSET LIMIT]\n"
    "ccurate-reader archive-origins LEDGER DESTINATION [OFFSET LIMIT]\n"
    "ccurate-reader preview-draft|new-draft NEW_PROJECT NAME [--from DRAFT PUBLICATION "
    "[--undo COUNT|--redo COUNT] [--move OLD NEW | --remove DESTINATION | --prefer DESTINATION UUID PATH] ...] "
    "[--goal all|subset|decide] [--notes TEXT] [--folder PATH] ... "
    "[--catalog CATALOG TOKEN [--review|--reject PATH on|off] ... "
    "[--tag|--collection PATH path|content NAME on|off] ... [--place PATH DESTINATION] ...] ...\n"
    "ccurate-reader draft-origins DRAFT PUBLICATION DESTINATION OFFSET LIMIT "
    "[--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader review-catalog-change DRAFT PUBLICATION NEW_PROJECT "
    "[--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader change-draft-catalog DRAFT PUBLICATION NEW_PROJECT REVIEW "
    "[--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader review-replacement DRAFT PUBLICATION NEW_PROJECT DESTINATION "
    "[--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader replace-draft DRAFT PUBLICATION NEW_PROJECT DESTINATION REVIEW "
    "[--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader review-approval DRAFT PUBLICATION NEW_PROJECT [--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader approve-draft DRAFT PUBLICATION NEW_PROJECT REVIEW "
    "[--catalog CATALOG TOKEN] ...\n"
    "ccurate-reader project-info|project-verify PROJECT\n"
    "ccurate-reader project-plan PROJECT [DIRECTORY [OFFSET LIMIT]]\n"
    "ccurate-reader project-find PROJECT TEXT [OFFSET LIMIT]\n"
    "ccurate-reader project-repeats PROJECT [OFFSET LIMIT]\n"
    "ccurate-reader project-show PROJECT DESTINATION\n"
    "ccurate-reader project-origins PROJECT DESTINATION [OFFSET LIMIT]\n"
    "ccurate-reader project-sources|project-decisions PROJECT [OFFSET LIMIT]\n"
    "Prefix a query with --publication TOKEN to require the same publication as info.\n"
    "Use . for the catalog root. Paths inside the catalog use / and %HH byte escapes.\n"
    "Use %25 for a percent sign. Pages default to 100 entries with zero-based offsets.\n"
    "Rows show type, path, length, verification flag, SHA-512, mode, UID, GID and mtime (ns).\n"
    "verify checks the index. check-file reads a separately supplied file.\n"
    "archive-payload and archive-payloads compare file bytes under a matching live root.\n";

void cc_reader_escape(const char *text)
{
    while (*text) {
        unsigned char ch = *text++;
        if (ch < 32 || ch >= 127 || ch == '%')
            printf("%%%02X", ch);
        else
            putchar(ch);
    }
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

int cc_reader_path(char *path, struct cc_error *err)
{
    char *to = path;
    for (char *p = path; *p; ++p) {
        if (*p != '%') {
            *to++ = *p;
            continue;
        }
        int hi = hex_digit(p[1]);
        int lo = hi < 0 ? -1 : hex_digit(p[2]);
        if (hi < 0 || lo < 0 || !(hi || lo))
            return cc_fail(err, "Invalid path escape. Use %%25 for a percent sign");
        *to++ = (char)(hi * 16 + lo);
        p += 2;
    }
    *to = 0;
    return cc_valid_path(path) ? 0 : cc_fail(err, "Expected a relative path");
}

void cc_reader_field(const char *name, const char *value)
{
    printf("%s\t", name);
    cc_reader_escape(value);
    putchar('\n');
}

static void info(const struct cc_info *m)
{
    cc_reader_field("source", m->uuid);
    cc_reader_field("publication", m->token);
    cc_reader_field("label", m->label);
    cc_reader_field("comment", m->note);
    cc_reader_field("root", m->root);
    printf("scanned_unix\t%" PRId64 "\nfiles\t%" PRIu64 "\ndirectories\t%" PRIu64
           "\nlogical_bytes\t%" PRIu64 "\ndistinct_bytes\t%" PRIu64 "\ndistinct_nonempty\t%" PRIu64
           "\nempty\t%" PRIu64 "\nunverified\t%" PRIu64 "\n",
           m->scanned, m->files, m->dirs, m->logical_bytes, m->unique_bytes, m->groups, m->empty,
           m->unverified);
    printf("metadata_partial\t%" PRIu64 "\nissues\t%" PRIu64 "\n", m->metadata_partial, m->issues);
    for (size_t i = 0; i < m->n_exclude; ++i)
        cc_reader_field("excluded", m->exclude[i]);
}

static void row(const struct cc_entry *entry, bool detail, uint64_t occurrences)
{
    static const char *const kinds[] = {"unknown", "file", "dir", "link", "special"};
    char sha[129] = "";
    if (entry->verified)
        cc_hex(entry->key.sha512, 64, sha);
    printf("%s\t", kinds[entry->kind]);
    cc_reader_escape(entry->path);
    printf("\t%" PRIu64 "\t%d\t%s\t%04o\t%u\t%u\t%" PRId64, entry->key.size, entry->verified,
           sha, entry->mode & 07777, entry->uid, entry->gid, entry->mtime_ns);
    if (occurrences)
        printf("\t%" PRIu64, occurrences);
    putchar('\n');
    if (!detail)
        return;
    size_t at = 0;
    struct cc_field field;
    while (cc_next_attribute(entry, &at, &field)) {
        if (field.name_size == sizeof("windows.file_attributes") - 1 && field.size == 4 &&
            !memcmp(field.name, "windows.file_attributes", field.name_size)) {
            printf("windows_attributes\t0x%02x%02x%02x%02x\n", field.data[3], field.data[2],
                   field.data[1], field.data[0]);
        }
    }
    if (entry->kind == CC_FILE && !entry->verified) {
        cc_reader_field("verification", cc_read_problem(entry));
    }
    if (*cc_attribute_problem(entry)) {
        cc_reader_field("attributes", cc_attribute_problem(entry));
    }
    if (*cc_header_problem(entry)) {
        cc_reader_field("embedded", cc_header_problem(entry));
    }
    if (entry->verified && entry->key.size)
        cc_reader_field("format_hint", cc_format_name(entry->format_hint));
    printf("atime_ns\t%" PRId64 "\nctime_ns\t%" PRId64 "\nbtime_ns\t%" PRId64
           "\nmetadata_partial\t%d\nowner_policy\t%s\nmetadata_hex\t",
           entry->atime_ns, entry->ctime_ns, entry->btime_ns,
           !!(entry->meta_flags & CC_META_INCOMPLETE),
           entry->meta_flags & CC_META_LOCAL_OWNER ? "local" : "numeric");
    for (size_t i = 0; i < entry->metadata_size; ++i)
        printf("%02x", entry->metadata[i]);
    putchar('\n');
}

int cc_reader_decimal(const char *s, uint64_t *value)
{
    if (!*s || s[strspn(s, "0123456789")])
        return -1;
    errno = 0;
    *value = strtoull(s, NULL, 10);
    return errno ? -1 : 0;
}

static int page(struct cc_catalog *catalog, const char *directory, const struct cc_entry *target,
                int n, char **args, struct cc_error *err)
{
    uint64_t offset = 0, limit = 100, first = 0, count = 0;
    if (n && (n != 2 || cc_reader_decimal(args[0], &offset) ||
              cc_reader_decimal(args[1], &limit) || !limit))
        return cc_fail(err, "Supply a nonnegative offset and a positive page size");
    struct cc_group group;
    if (!target) {
        int rc = cc_children(catalog, directory, &first, &count, err);
        if (rc)
            return rc < 0 ? -1 : cc_fail(err, "Directory is absent from this catalog");
    } else if (!target->verified) {
        return cc_fail(err, "Locations require a verified regular file");
    } else if (!target->key.size) {
        first = target->row;
        count = 1;
    } else {
        if (cc_find(catalog, &target->key, &group, err))
            return cc_fail(err, "Missing content group for the verified file");
        count = group.count;
    }
    printf("page\t%" PRIu64 "\t%" PRIu64 "\n", count, offset);
    for (uint64_t i = offset; i < count && i - offset < limit; ++i) {
        struct cc_entry e;
        uint64_t index = first + i;
        if (target && target->key.size && cc_occurrence(catalog, &group, i, &index, err))
            return -1;
        if (cc_row(catalog, index, &e, err))
            return -1;
        if (target && (!e.verified || cc_key_cmp(&target->key, &e.key))) {
            cc_entry_clear(&e);
            return cc_fail(err, "Invalid occurrence in the selected content group");
        }
        row(&e, false, 0);
        cc_entry_clear(&e);
        if (ferror(stdout))
            return cc_fail(err, "Unable to write the result page");
    }
    return 0;
}

/* One row per path, including every independent reason. Incomplete
 * optional fields do not invalidate a stable primary-stream digest. */
static int issues(struct cc_catalog *catalog, int n, char **args, struct cc_error *err)
{
    uint64_t offset = 0, limit = 100;
    if (n && (n != 2 || cc_reader_decimal(args[0], &offset) ||
              cc_reader_decimal(args[1], &limit) || !limit || limit > 10000))
        return cc_fail(err, "Use a nonnegative offset and a page size from 1 through 10000");
    const struct cc_info *m = cc_catalog_info(catalog);
    printf("page\t%" PRIu64 "\t%" PRIu64 "\n", m->issues, offset);
    if (offset >= m->issues)
        return 0;
    uint64_t needed = m->issues - offset < limit ? m->issues - offset : limit;
    for (uint64_t i = 0; i < m->rows; ++i) {
        struct cc_entry e;
        if (cc_row_meta(catalog, i, &e, err))
            return -1;
        bool pending = e.kind == CC_FILE && !e.verified;
        if (pending || (e.meta_flags & CC_META_INCOMPLETE)) {
            if (offset) {
                --offset;
            } else {
                fputs("issue\t", stdout);
                cc_reader_escape(e.path);
                printf("\t%" PRIu64 "\t%s\t%s\t%s\n", e.key.size,
                       pending ? cc_read_problem(&e) : "", cc_attribute_problem(&e),
                       cc_header_problem(&e));
                --needed;
            }
        }
        cc_entry_clear(&e);
        if (!needed)
            return 0;
    }
    return cc_fail(err, "The recorded issue count differs from the available observations");
}

/* Count all matches but retain only the result page. Group browsing reads
 * one representative per repeated hash, without reopening any source. */
static int filtered(struct cc_catalog *catalog, const char *text, int n, char **args,
                    struct cc_error *err)
{
    uint64_t offset = 0, limit = 100;
    if (n && (n != 2 || cc_reader_decimal(args[0], &offset) ||
              cc_reader_decimal(args[1], &limit) || !limit || limit > 10000))
        return cc_fail(err, "Use a nonnegative offset and a page size from 1 through 10000");
    uint64_t *ids = calloc((size_t)limit, sizeof(*ids));
    if (!ids)
        return cc_fail(err, "Cannot allocate reader result page");
    const struct cc_info *info = cc_catalog_info(catalog);
    uint64_t total = text ? info->rows : info->groups, count = 0, shown = 0;
    int rc = -1;
    for (uint64_t i = 0; i < total; ++i) {
        bool match;
        if (text) {
            struct cc_entry e;
            if (cc_row_meta(catalog, i, &e, err))
                goto done;
            match = strstr(e.path, text) != NULL;
            cc_entry_clear(&e);
        } else {
            struct cc_group g;
            if (cc_group(catalog, i, &g, err))
                goto done;
            match = g.count > 1;
        }
        if (match && count++ >= offset && shown < limit)
            ids[shown++] = i;
    }
    printf("page\t%" PRIu64 "\t%" PRIu64 "\n", count, offset);
    for (uint64_t i = 0; i < shown; ++i) {
        struct cc_entry e;
        struct cc_group g = {0};
        uint64_t index = ids[i];
        if (!text && (cc_group(catalog, index, &g, err) ||
                      cc_occurrence(catalog, &g, 0, &index, err)))
            goto done;
        if (cc_row(catalog, index, &e, err))
            goto done;
        if (!text && (!e.verified || cc_key_cmp(&e.key, &g.key))) {
            cc_entry_clear(&e);
            cc_fail(err, "Invalid occurrence in repeated content group");
            goto done;
        }
        row(&e, false, g.count);
        cc_entry_clear(&e);
    }
    rc = 0;
done:
    free(ids);
    return rc;
}

static int check_file(const struct cc_entry *entry, const char *local, struct cc_error *err)
{
    if (!entry->verified)
        return cc_fail(err, "Select a verified regular file");
    struct cc_key key;
#ifdef _WIN32
    int fd = cc_windows_open(local, err);
    if (fd < 0)
        return -1;
    uint64_t size = 0;
    int rc = cc_windows_size(fd, &size, err);
    if (!rc && size != entry->key.size)
        rc = cc_fail(err, "Local file has a different length");
#else
    int fd = open(local, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return cc_fail(err, "Cannot open the local file: %s", strerror(errno));
    struct stat before, after;
    int rc = 0;
    if (fstat(fd, &before) || !S_ISREG(before.st_mode) || flock(fd, LOCK_SH | LOCK_NB))
        rc = cc_fail(err, "Expected an available regular file");
    else if (before.st_size < 0 || (uint64_t)before.st_size != entry->key.size)
        rc = cc_fail(err, "Local file has a different length");
#endif
    if (!rc)
        rc = cc_hash_fd(fd, &key, err);
#ifndef _WIN32
#ifdef __APPLE__
#define CC_CHANGE_TIME(s) (s).st_ctimespec
#else
#define CC_CHANGE_TIME(s) (s).st_ctim
#endif
    if (!rc && (fstat(fd, &after) || after.st_size != before.st_size ||
                CC_CHANGE_TIME(after).tv_sec != CC_CHANGE_TIME(before).tv_sec ||
                CC_CHANGE_TIME(after).tv_nsec != CC_CHANGE_TIME(before).tv_nsec))
        rc = cc_fail(err, "File changed during verification");
#endif
    close(fd);
    if (!rc && cc_key_cmp(&key, &entry->key))
        rc = cc_fail(err, "Local file does not match the recorded SHA-512 and length");
    if (!rc)
        puts("SHA-512 and length match");
    return rc;
}

static int query(struct cc_catalog *catalog, const char *op, int n, char **args,
                 struct cc_error *err)
{
    if (!strcmp(op, "verify") && !n) {
        if (cc_catalog_verify(catalog, err))
            return -1;
        puts("Catalog verified");
        return 0;
    }
    if (!strcmp(op, "info") && !n) {
        info(cc_catalog_info(catalog));
#ifdef _WIN32
        int mode = cc_windows_refresh_mode(catalog, err);
        if (mode < 0)
            return -1;
        cc_reader_field("windows_refresh", mode == 2 ? "incremental or rehash"
                                          : mode == 1 ? "rehash" : "unavailable");
#endif
        return 0;
    }
    if (!strcmp(op, "find") && n && *args[0])
        return filtered(catalog, args[0], n - 1, args + 1, err);
    if (!strcmp(op, "issues"))
        return issues(catalog, n, args, err);
    if (!strcmp(op, "repeats"))
        return filtered(catalog, NULL, n, args, err);
    if (!strcmp(op, "list")) {
        bool root = !n || !*args[0] || !strcmp(args[0], ".");
        if (!root && cc_reader_path(args[0], err))
            return -1;
        return page(catalog, root ? "" : args[0], NULL, n ? n - 1 : 0, n ? args + 1 : args, err);
    }
    bool show = !strcmp(op, "show") && n == 1;
    bool locations = !strcmp(op, "locations") && (n == 1 || n == 3);
    bool check = !strcmp(op, "check-file") && n == 2;
    if (!show && !locations && !check)
        return cc_fail(err, "Unknown reader command or arguments. See --help");
    if (cc_reader_path(args[0], err))
        return -1;
    struct cc_entry entry;
    int rc = cc_lookup(catalog, args[0], &entry, err);
    if (rc)
        return rc < 0 ? -1 : cc_fail(err, "Path is absent from this catalog");
    if (show)
        row(&entry, true, 0);
    else if (locations)
        rc = page(catalog, NULL, &entry, n - 1, args + 1, err);
    else
        rc = check_file(&entry, args[1], err);
    cc_entry_clear(&entry);
    return rc;
}

#ifdef _WIN32
int cc_reader_main(int argc, char **argv)
#else
int main(int argc, char **argv)
#endif
{
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        fputs(help, stdout);
        return EXIT_SUCCESS;
    }
    const char *publication = NULL;
    if (argc >= 3 && !strcmp(argv[1], "--publication")) {
        publication = argv[2];
        argv += 2;
        argc -= 2;
    }
    if (argc < 3) {
        fputs(help, stderr);
        return EXIT_FAILURE;
    }
    struct cc_error err = {0};
    int rc;
#ifdef _WIN32
    if (!publication && (!strcmp(argv[1], "review-relocate") || !strcmp(argv[1], "relocate"))) {
        rc = cc_windows_move(!strcmp(argv[1], "review-relocate"), argc - 2, argv + 2, &err);
    } else if (!publication && (!strcmp(argv[1], "review-copy") || !strcmp(argv[1], "execute-copy"))) {
        rc = cc_windows_execute(!strcmp(argv[1], "review-copy"), argc - 2, argv + 2, &err);
    } else if (!strcmp(argv[1], "scan") && !publication) {
        rc = cc_windows_scan(argc - 2, argv + 2, &err);
    } else if (!strcmp(argv[1], "scope") && argc == 5 && !publication) {
        rc = cc_windows_scope(argv[2], argv[3], argv[4], &err);
    } else
#endif
    if (!publication && (!strcmp(argv[1], "preview-draft") || !strcmp(argv[1], "new-draft"))) {
        rc = cc_new_draft(!strcmp(argv[1], "preview-draft"), argc - 2, argv + 2, &err);
    } else if (!publication && (!strcmp(argv[1], "compare-catalogs") ||
                                !strcmp(argv[1], "search-catalogs") ||
                                !strcmp(argv[1], "disk-usage"))) {
        rc = cc_reader_compare(argv[1], argc - 2, argv + 2, &err);
    } else if (!publication && !strcmp(argv[1], "draft-origins")) {
        rc = cc_draft_origins(argc - 2, argv + 2, &err);
    } else if (!publication &&
               (!strcmp(argv[1], "review-catalog-change") || !strcmp(argv[1], "change-draft-catalog"))) {
        rc = cc_change_draft_catalog(!strcmp(argv[1], "review-catalog-change"), argc - 2,
                                     argv + 2, &err);
    } else if (!publication &&
               (!strcmp(argv[1], "review-replacement") || !strcmp(argv[1], "replace-draft"))) {
        rc = cc_replace_draft(!strcmp(argv[1], "review-replacement"), argc - 2, argv + 2, &err);
    } else if (!publication &&
               (!strcmp(argv[1], "review-approval") || !strcmp(argv[1], "approve-draft"))) {
        rc = cc_review_approval(!strcmp(argv[1], "review-approval"), argc - 2, argv + 2, &err);
    } else if (!strncmp(argv[1], "archive-", 8)) {
        rc = cc_read_archive(argv[2], publication, argv[1] + 8, argc - 3, argv + 3, &err);
    } else if (!strncmp(argv[1], "project-", 8)) {
        rc = cc_read_project(argv[2], publication, argv[1] + 8, argc - 3, argv + 3, &err);
    } else {
        struct cc_catalog *catalog = NULL;
        rc = cc_catalog_open(argv[2], &catalog, &err);
        if (!rc && publication && strcmp(publication, cc_catalog_info(catalog)->token))
            rc = cc_fail(&err, "The catalog publication changed. Open the catalog again.");
#ifdef _WIN32
        if (!rc && publication &&
            (!strcmp(argv[1], "review-refresh") || !strcmp(argv[1], "refresh"))) {
            rc = cc_windows_refresh(catalog, !strcmp(argv[1], "review-refresh"), argc - 3,
                                    argv + 3, &err);
        } else
#endif
#ifdef CC_READER_MEDIA
        if (!rc && publication && !strncmp(argv[1], "media-", 6)) {
            rc = cc_reader_media(catalog, argv[1], argc - 3, argv + 3, &err);
        } else
#endif
        if (!rc) {
            rc = query(catalog, argv[1], argc - 3, argv + 3, &err);
        }
        cc_catalog_close(catalog);
    }
    if (rc)
        fprintf(stderr, "%s\n", *err.message ? err.message : "Catalog read failed");
    return rc || fflush(stdout) || ferror(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
}
