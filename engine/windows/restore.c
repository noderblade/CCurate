#ifdef _WIN32
/* Rebuild selected original names using only a checked, active archive.
 * Plan every name and verify the source bytes before creating any output. */
#include "reader.h"
#include "ccurate/project.h"
#include "input.h"
#include "write.h"
#include "../transfer/internal.h"
#include <io.h>
#include <wchar.h>

struct entry {
    const struct cc_entry *record;
    const char *from;
    wchar_t *path;
};

struct restore {
    struct entry *entries;
    size_t count, capacity, files, folders, empty, missing, conflicts;
    uint64_t bytes, free_bytes;
    HANDLE archive, target;
};

static wchar_t *resolved(HANDLE handle, DWORD flags)
{
    DWORD n = GetFinalPathNameByHandleW(handle, NULL, 0, flags);
    wchar_t *name = n && n < 32768 ? calloc(n, sizeof(*name)) : NULL;
    DWORD length = name ? GetFinalPathNameByHandleW(handle, name, n, flags) : 0;
    if (length && length < n)
        return name;
    free(name);
    return NULL;
}

static bool overlaps(const wchar_t *a, const wchar_t *b)
{
    if (!a || !b)
        return true;
    size_t left = wcslen(a), right = wcslen(b);
    while (left && a[left - 1] == L'\\')
        --left;
    while (right && b[right - 1] == L'\\')
        --right;
    int n = (int)(left < right ? left : right);
    int order = CompareStringOrdinal(a, n, b, n, TRUE);
    return !order || (order == CSTR_EQUAL &&
                      (left == right || (left < right ? b[n] : a[n]) == L'\\'));
}

static int check_roots(const struct cc_book *book, struct restore *plan, struct cc_error *err)
{
    wchar_t *archive = resolved(plan->archive, VOLUME_NAME_NT);
    wchar_t *target = resolved(plan->target, VOLUME_NAME_NT);
    wchar_t *dos = resolved(plan->target, VOLUME_NAME_DOS);
    ULARGE_INTEGER available;
    bool ok = !overlaps(archive, target) && dos && GetDiskFreeSpaceExW(dos, &available, NULL, NULL);
    if (ok)
        plan->free_bytes = available.QuadPart;
    for (size_t i = 0; ok && i < book->nsources; i++) {
        const char *path = book->sources[i].root;
        if (*path == '/')
            continue; /* Original POSIX path has no local drive mapping. */
        const char *drive = !strncmp(path, "\\\\?\\", 4) ? path + 4 : path;
        if (!*drive || drive[1] != ':')
            continue;
        wchar_t *input = cc_windows_path(drive);
        if (input)
            for (wchar_t *c = input; *c; ++c)
                if (*c == L'/')
                    *c = L'\\';
        ok = !overlaps(input, !wcsncmp(dos, L"\\\\?\\", 4) ? dos + 4 : dos);
        free(input);
        HANDLE source = cc_win_output_root(path, NULL);
        if (source != INVALID_HANDLE_VALUE) {
            wchar_t *actual = resolved(source, VOLUME_NAME_NT);
            ok = ok && !overlaps(actual, target);
            free(actual);
            CloseHandle(source);
        }
    }
    free(archive);
    free(target);
    free(dos);
    return ok ? 0 : cc_fail(err, "Choose a separate working folder outside the archive and sources");
}

static bool identify(HANDLE file, uint64_t out[2])
{
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file, &info))
        return false;
    out[0] = info.dwVolumeSerialNumber;
    out[1] = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    return out[1] != 0;
}

static int ticket(const struct cc_book *book, const char *publication, const struct restore *plan,
                  const char *uuid, const char *folder, char token[65], struct cc_error *err)
{
    struct {
        uint64_t archive[2], target[2], ledger[2];
        uint8_t scope[32], location[32];
        char publication[65], uuid[37];
    } review;
    memset(&review, 0, sizeof(review));
    HANDLE ledger = cc_win_open_file(plan->archive, CC_CONTROL "/" CC_LEDGER, err);
    if (ledger == INVALID_HANDLE_VALUE)
        return -1;
    uint64_t saved[2];
    wchar_t *name = resolved(plan->target, VOLUME_NAME_NT);
    bool ok = identify((HANDLE)_get_osfhandle(book->db), saved) && identify(ledger, review.ledger) &&
              !memcmp(review.ledger, saved, sizeof(saved)) && identify(plan->archive, review.archive) &&
              identify(plan->target, review.target) && name &&
              !cc_sha256(name, wcslen(name) * sizeof(*name), review.location);
    free(name);
    CloseHandle(ledger);
    uint8_t hash[32];
    memcpy(review.publication, publication, 65);
    memcpy(review.uuid, uuid, 37);
    if (!ok || cc_sha256(folder, strlen(folder), review.scope) ||
        cc_sha256(&review, sizeof(review), hash))
        return cc_fail(err, "Open the active ledger from the selected local archive");
    cc_hex(hash, sizeof(hash), token);
    return 0;
}

static int add(struct restore *plan, const struct cc_entry *e, const char *from,
               struct cc_error *err)
{
    if (plan->count == plan->capacity) {
        size_t cap = plan->capacity ? plan->capacity * 2 : 64;
        if (cap < plan->capacity || cap > SIZE_MAX / sizeof(*plan->entries))
            return cc_fail(err, "Restore scope too large");
        struct entry *items = realloc(plan->entries, cap * sizeof(*items));
        if (!items)
            return cc_fail(err, "Cannot allocate restore entries");
        plan->entries = items;
        plan->capacity = cap;
    }
    wchar_t *path = cc_windows_path(e->path);
    if (!path || !cc_safe_dest(e->path)) {
        free(path);
        return cc_fail(err, "Unsupported original path. Restore this scope on Linux");
    }
    plan->entries[plan->count++] = (struct entry){e, from, path};
    return 0;
}

/* Compare one component at a time so each parent precedes its entire
 * subtree. A different case spelling anywhere in a shared prefix is unsafe. */
static int compare_names(const struct entry *x, const struct entry *y, bool *conflict)
{
    const wchar_t *a = x->path, *b = y->path;
    for (;;) {
        int n = (int)wcscspn(a, L"/"), m = (int)wcscspn(b, L"/");
        int order = CompareStringOrdinal(a, n, b, m, TRUE);
        if (order != CSTR_EQUAL)
            return order - CSTR_EQUAL;
        if (conflict && (n != m || wmemcmp(a, b, n)))
            *conflict = true;
        if (!a[n] || !b[m]) {
            if (conflict && ((!a[n] && b[m] && x->record->kind == CC_FILE) ||
                             (!b[m] && a[n] && y->record->kind == CC_FILE)))
                *conflict = true;
            return !!a[n] - !!b[m];
        }
        a += n + 1;
        b += m + 1;
    }
}

static int order(const void *x, const void *y)
{
    return compare_names(x, y, NULL);
}

static void issue(const struct restore *plan, const char *why, const char *path)
{
    if (plan->missing + plan->conflicts <= 24) {
        printf("issue\t%s\t", why);
        cc_reader_escape(path);
        putchar('\n');
    }
}

static int inspect(struct restore *plan, const struct cc_book *book, const char *uuid,
                   const char *folder, struct cc_error *err)
{
    for (size_t i = 0; i < book->count; i++) {
        const struct cc_operation *op = book->ops + i;
        bool checked = false;
        for (size_t j = 0; j < op->item.count; j++) {
            const struct cc_origin *origin = op->item.origins + j;
            const struct cc_entry *e = &origin->entry;
            if (strcmp(origin->uuid, uuid) || (*folder && !cc_under(folder, e->path)))
                continue;
            if (!checked) {
                if (op->state != CC_COMPLETE ||
                    cc_win_check(plan->archive, op->item.dest, e, NULL)) {
                    ++plan->missing;
                    issue(plan, "Incomplete or unavailable archive placement", op->item.dest);
                }
                checked = true;
            }
            if (add(plan, e, op->item.dest, err))
                return -1;
        }
    }
    if (!plan->count)
        return cc_fail(err, "No archived originals under that source and path");
    qsort(plan->entries, plan->count, sizeof(*plan->entries), order);
    for (size_t i = 0; i < plan->count; ++i) {
        struct entry *item = &plan->entries[i];
        const struct cc_entry *e = item->record;
        bool conflict = false;
        if (i && !compare_names(&plan->entries[i - 1], item, &conflict)) {
            const struct cc_entry *prior = plan->entries[i - 1].record;
            if (!(e->kind == CC_FILE && e->key.size) && cc_same_record(e, prior)) {
                item->from = NULL;
                continue;
            }
            conflict = true;
        }
        if (conflict || !cc_win_vacant(plan->target, e->path, e->kind == CC_DIR)) {
            ++plan->conflicts;
            issue(plan, "Existing, conflicting or unsupported Windows name", e->path);
        }
        if (e->kind == CC_FILE) {
            ++plan->files;
            plan->empty += !e->key.size;
            if (e->key.size > UINT64_MAX - plan->bytes)
                return cc_fail(err, "Restore size overflow");
            plan->bytes += e->key.size;
        } else {
            ++plan->folders;
        }
    }
    printf("files\t%zu\nfolders\t%zu\nempty_files\t%zu\nrequired_bytes\t%" PRIu64
           "\nfree_bytes\t%" PRIu64 "\nmissing\t%zu\nconflicts\t%zu\n",
           plan->files, plan->folders, plan->empty, plan->bytes, plan->free_bytes,
           plan->missing, plan->conflicts);
    puts("metadata\tFile modification and known creation times require 100 ns precision. "
         "Folder times, permissions, ownership and extended attributes remain in the ledger.");
    if (plan->conflicts || plan->missing || plan->bytes > plan->free_bytes)
        return cc_fail(err, "Resolve all conflicts, unavailable files and space shortages first");
    return 0;
}

static int restore_tree(struct restore *plan, struct cc_error *err)
{
    for (size_t i = 0; i < plan->count; ++i) {
        const struct entry *item = &plan->entries[i];
        const struct cc_entry *e = item->record;
        if (!item->from)
            continue;
        if (e->kind == CC_DIR) {
            if (!cc_win_vacant(plan->target, e->path, true) ||
                cc_win_directory(plan->target, e->path, err))
                return cc_fail(err, "Cannot create original directory %s", e->path);
        } else {
            HANDLE input = cc_win_open_file(plan->archive, item->from, err);
            if (input == INVALID_HANDLE_VALUE)
                return -1;
            int rc = cc_win_copy(plan->target, e->path, input, e, err);
            CloseHandle(input);
            if (rc)
                return -1;
        }
        if (cc_win_verify_output(plan->target, e->path, e, err))
            return cc_fail(err, "Restored path failed verification: %s", e->path);
    }
    puts("result\tOriginal names restored. File bytes and recorded modification and creation times verified");
    return 0;
}

int cc_windows_restore(const struct cc_book *book, const char *publication, bool preview,
                       int n, char **args, struct cc_error *err)
{
    int required = preview ? 3 : 4;
    if ((n != required && n != required + 1) || strlen(args[1]) != 36)
        return cc_fail(err, "Choose an archive root, source UUID and separate restore folder");
    const char *scope = n == required ? "" : args[required];
    if (*scope && cc_reader_path(args[required], err))
        return -1;
    struct restore plan = {.archive = cc_win_output_root(args[0], err),
                           .target = cc_win_output_root(args[2], err)};
    char token[65];
    int rc = -1;
    if (plan.archive == INVALID_HANDLE_VALUE || plan.target == INVALID_HANDLE_VALUE ||
        check_roots(book, &plan, err) ||
        ticket(book, publication, &plan, args[1], scope, token, err))
        goto done;
    if (!preview && strcmp(args[3], token)) {
        cc_fail(err, "The restore target, ledger or scope changed. Run a fresh preview");
        goto done;
    }
    if (inspect(&plan, book, args[1], scope, err))
        goto done;
    if (preview) {
        cc_reader_field("review", token);
        rc = 0;
    } else {
        rc = restore_tree(&plan, err);
    }
done:
    for (size_t i = 0; i < plan.count; ++i)
        free(plan.entries[i].path);
    free(plan.entries);
    if (plan.archive != INVALID_HANDLE_VALUE)
        CloseHandle(plan.archive);
    if (plan.target != INVALID_HANDLE_VALUE)
        CloseHandle(plan.target);
    return rc;
}
#endif
