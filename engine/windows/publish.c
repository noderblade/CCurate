#include "scan.h"
#include <fcntl.h>
#include <io.h>
#include <stddef.h>
#include <stdlib.h>
#include <time.h>
#include <wchar.h>

/* The chosen directory handles deny removal. Compare their resolved NT
 * names, including the volume, before creating any candidate or scratch. */
HANDLE cc_windows_directory(const wchar_t *path)
{
    HANDLE h = CreateFileW(path, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    BY_HANDLE_FILE_INFORMATION info;
    if (h != INVALID_HANDLE_VALUE && (!GetFileInformationByHandle(h, &info) ||
                                      !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                                      (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

wchar_t *cc_windows_join(const wchar_t *base, const wchar_t *leaf)
{
    size_t n = wcslen(base), m = wcslen(leaf);
    if (!n || !m || n + m + 2 > 32767) {
        return NULL;
    }
    wchar_t *path = malloc((n + m + 2) * sizeof(*path));
    if (path) {
        memcpy(path, base, n * sizeof(*path));
        if (path[n - 1] != L'\\') {
            path[n++] = L'\\';
        }
        memcpy(path + n, leaf, (m + 1) * sizeof(*path));
        for (size_t i = 0; i < m; ++i) {
            if (path[n + i] == L'/') {
                path[n + i] = L'\\';
            }
        }
    }
    return path;
}

static wchar_t *resolved(HANDLE directory, DWORD volume)
{
    DWORD n = GetFinalPathNameByHandleW(directory, NULL, 0, volume);
    wchar_t *path = n && n < 32768 ? calloc(n, sizeof(*path)) : NULL;
    DWORD used = path ? GetFinalPathNameByHandleW(directory, path, n, volume) : 0;
    if (!used || used >= n) {
        free(path);
        return NULL;
    }
    return path;
}

static bool separate(HANDLE root, HANDLE parent)
{
    wchar_t *source = resolved(root, VOLUME_NAME_NT), *target = resolved(parent, VOLUME_NAME_NT);
    bool safe = false;
    if (source && target) {
        int n = (int)wcslen(source);
        while (n > 1 && source[n - 1] == L'\\') {
            --n;
        }
        int order = wcslen(target) < (size_t)n ? CSTR_LESS_THAN
                                               : CompareStringOrdinal(source, n, target, n, TRUE);
        safe = order && (order != CSTR_EQUAL || (target[n] && target[n] != L'\\'));
    }
    free(source);
    free(target);
    return safe;
}

static bool still_resolved(HANDLE directory, const wchar_t *base)
{
    wchar_t *now = resolved(directory, VOLUME_NAME_DOS);
    bool same = now && !wcscmp(now, base);
    free(now);
    return same;
}

static bool remove_on_close(HANDLE h, bool remove_file)
{
    FILE_DISPOSITION_INFO policy = {.DeleteFile = remove_file};
    return SetFileInformationByHandle(h, FileDispositionInfo, &policy, sizeof(policy)) != FALSE;
}

/* CREATE_NEW never takes over a user file. Delete disposition also handles
 * termination during traversal, compression or verification. The final
 * candidate is the only file whose delete disposition can be cleared. */
FILE *cc_catalog_scratch(const struct cc_builder *b)
{
    char uuid[37];
    if (cc_uuid(uuid, NULL)) {
        return NULL;
    }
    char basename[64];
    snprintf(basename, sizeof(basename), ".ccurate-scan-%s.tmp", uuid);
    wchar_t *name = cc_windows_path(basename);
    wchar_t *path = name ? cc_windows_join(b->scratch_dir, name) : NULL;
    free(name);
    if (!path) {
        return NULL;
    }
    HANDLE h = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        free(path);
        return NULL;
    }
    if (!remove_on_close(h, true)) {
        CloseHandle(h);
        free(path);
        return NULL;
    }
    free(path);
    int fd = _open_osfhandle((intptr_t)h, _O_RDWR | _O_BINARY | _O_NOINHERIT);
    if (fd < 0) {
        CloseHandle(h);
        return NULL;
    }
    FILE *stream = _fdopen(fd, "w+b");
    if (!stream) {
        _close(fd);
    }
    return stream;
}

static int publish(FILE *candidate, const wchar_t *destination, struct cc_error *err)
{
    HANDLE h = (HANDLE)_get_osfhandle(fileno(candidate));
    DWORD n = (DWORD)(wcslen(destination) * sizeof(wchar_t));
    DWORD bytes = (DWORD)sizeof(FILE_RENAME_INFO) + n;
    FILE_RENAME_INFO *rename_info = calloc(1, bytes);
    if (!rename_info) {
        return cc_fail(err, "Cannot allocate the catalog destination");
    }
    rename_info->ReplaceIfExists = FALSE;
    rename_info->FileNameLength = n;
    memcpy(rename_info->FileName, destination, n);
    bool ok = !cc_cancelled && remove_on_close(h, false) &&
              SetFileInformationByHandle(h, FileRenameInfo, rename_info, bytes);
    DWORD code = GetLastError();
    free(rename_info);
    if (!ok) {
        remove_on_close(h, true);
        return cc_fail(err, "Cannot publish a new catalog. Use an unused name (Windows error %lu)",
                       (unsigned long)code);
    }
    return FlushFileBuffers(h) ? 0 : cc_fail(err, "Published catalog needs a durability check");
}

static int write_catalog(struct cc_builder *b, HANDLE root, HANDLE parent, const wchar_t *base,
                         const wchar_t *destination, struct cc_error *err)
{
    uint8_t header[CC_PAGE] = {0};
    b->info.scanned = time(NULL);
    if (cc_uuid(b->info.uuid, err) || cc_uuid(b->info.token, err)) {
        return -1;
    }
    memcpy(b->disk.tag, b->info.token, 16);
    b->dest = cc_catalog_scratch(b);
    b->desc = cc_catalog_scratch(b);
    b->frame = calloc(1, CC_FRAME_MAX);
    b->length = 4 * CC_FRAME;
    if (!b->dest || !b->desc || !b->frame) {
        return cc_fail(err, "Cannot create private catalog scratch on that filesystem");
    }
    FILE_BASIC_INFO before, after;
    if (!GetFileInformationByHandleEx(root, FileBasicInfo, &before, sizeof(before))) {
        return cc_fail(err, "Cannot inspect the source root");
    }
    if (cc_catalog_start(b, header, err) || cc_windows_inventory(b, root, base, err) ||
        cc_catalog_finish(b, header, NULL, err)) {
        return -1;
    }
    /* The verifier duplicates this exact, still exclusive handle. */
    struct cc_catalog candidate = {.fd = fileno(b->dest), .info = b->info};
    cc_progress("Verifying all catalog pages and digest references...\n");
    if (cc_catalog_verify(&candidate, err)) {
        return -1;
    }
    if (!GetFileInformationByHandleEx(root, FileBasicInfo, &after, sizeof(after)) ||
        before.ChangeTime.QuadPart != after.ChangeTime.QuadPart ||
        before.LastWriteTime.QuadPart != after.LastWriteTime.QuadPart ||
        !still_resolved(root, base) || !still_resolved(parent, b->scratch_dir) ||
        !separate(root, parent)) {
        return cc_fail(err, "Source or catalog directory changed before publication");
    }
    return publish(b->dest, destination, err);
}

int cc_windows_scan(int n, char **args, struct cc_error *err)
{
    if (n < 5 || !*args[2] ||
        (n == 5 ? strcmp(args[4], "--whole") : strcmp(args[4], "--exclude"))) {
        return cc_fail(err, "Choose a new catalog, root, label, comment and explicit scope");
    }
    for (int i = 5; i < n; ++i) {
        if (!cc_valid_path(args[i]) || strpbrk(args[i], "\\:")) {
            return cc_fail(err, "Enter exact exclusions relative to the root, using /");
        }
    }
    int rc = -1;
    struct cc_builder b = {0};
    wchar_t *input = cc_windows_path(args[1]), *output = cc_windows_path(args[0]);
    wchar_t *full = calloc(32768, sizeof(*full)), *leaf = NULL, *destination = NULL;
    wchar_t *base = NULL, *parent = NULL;
    char *source = NULL;
    HANDLE root = INVALID_HANDLE_VALUE, folder = INVALID_HANDLE_VALUE;
    DWORD length = output && full ? GetFullPathNameW(output, 32768, full, &leaf) : 0;
    if (!input || !length || length >= 32768 || !leaf || !*leaf || wcspbrk(leaf, L":*?\"<>|") ||
        wcschr(L". ", leaf[wcslen(leaf) - 1])) {
        cc_fail(err, "Invalid source or catalog name. Alternate streams are excluded");
        goto done;
    }
    wchar_t *target = _wcsdup(leaf);
    *leaf = 0;
    if (leaf > full + 3 && leaf[-1] == L'\\') {
        leaf[-1] = 0;
    }
    root = cc_windows_directory(input);
    folder = cc_windows_directory(full);
    if (root != INVALID_HANDLE_VALUE && folder != INVALID_HANDLE_VALUE && separate(root, folder)) {
        base = resolved(root, VOLUME_NAME_DOS);
        parent = resolved(folder, VOLUME_NAME_DOS);
    }
    destination = target && parent ? cc_windows_join(parent, target) : NULL;
    free(target);
    source = base ? cc_windows_utf8(base) : NULL;
    if (!destination || !source || GetFileAttributesW(destination) != INVALID_FILE_ATTRIBUTES ||
        GetLastError() != ERROR_FILE_NOT_FOUND) {
        cc_fail(err,
                "Use an unused catalog path outside the source and ordinary accessible folders");
        goto done;
    }
    b.scratch_dir = parent;
    b.info.root = source;
    b.info.label = args[2];
    b.info.note = args[3];
    b.info.n_exclude = (size_t)n - 5;
    b.info.exclude = (const char *const *)(args + 5);
    rc = write_catalog(&b, root, folder, base, destination, err);
done:
    if (b.desc) {
        fclose(b.desc);
    }
    if (b.sort.file) {
        fclose(b.sort.file);
    }
    if (b.dest && fclose(b.dest) && !rc) {
        rc = cc_fail(err, "Published catalog needs a close and durability check");
    }
    if (folder != INVALID_HANDLE_VALUE) {
        CloseHandle(folder);
    }
    if (root != INVALID_HANDLE_VALUE) {
        CloseHandle(root);
    }
    free(b.sort.items);
    free(b.refs);
    free(b.frame);
    free(source);
    free(base);
    free(parent);
    free(destination);
    free(full);
    free(output);
    free(input);
    if (!rc) {
        printf("scan\t%llu\t%llu\t%llu\n", (unsigned long long)b.info.files,
               (unsigned long long)b.info.logical_bytes, (unsigned long long)b.info.unverified);
    }
    return rc;
}
