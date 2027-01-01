#ifdef _WIN32
/* Local output on Windows. Every component is opened through a pinned
 * parent. Never resolve a recorded name against the current directory. */
#include "write.h"
#include "input.h"
#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <winternl.h>

wchar_t *cc_win_resolved(HANDLE handle, DWORD flags)
{
    DWORD n = GetFinalPathNameByHandleW(handle, NULL, 0, flags);
    wchar_t *name = n && n < 32768 ? calloc(n, sizeof(*name)) : NULL;
    DWORD length = name ? GetFinalPathNameByHandleW(handle, name, n, flags) : 0;
    if (length && length < n)
        return name;
    free(name);
    return NULL;
}

bool cc_win_overlaps(const wchar_t *a, const wchar_t *b)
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

static bool valid_component(const wchar_t *name)
{
    size_t n = wcslen(name);
    if (!n || n > 255 || name[n - 1] == L'.' || name[n - 1] == L' ' ||
        wcspbrk(name, L"\\/:*?\"<>|"))
        return false;
    for (size_t i = 0; i < n; ++i)
        if (name[i] < 32)
            return false;
    size_t stem = wcscspn(name, L".");
    while (stem && name[stem - 1] == L' ')
        --stem;
    if (stem == 3 && (!_wcsnicmp(name, L"CON", 3) || !_wcsnicmp(name, L"NUL", 3) ||
                      !_wcsnicmp(name, L"AUX", 3) || !_wcsnicmp(name, L"PRN", 3)))
        return false;
    if (stem == 4 && (!_wcsnicmp(name, L"COM", 3) || !_wcsnicmp(name, L"LPT", 3)) &&
        wcschr(L"0123456789\u00b9\u00b2\u00b3", name[3]))
        return false;
    return !(stem == 6 && !_wcsnicmp(name, L"CONIN$", 6)) &&
           !(stem == 7 && !_wcsnicmp(name, L"CONOUT$", 7));
}

/* Compare one component at a time so each parent precedes its entire
 * subtree. A different case spelling anywhere in a shared prefix is unsafe. */
int cc_win_compare_names(const struct cc_win_name *x, const struct cc_win_name *y, bool *conflict)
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

int cc_win_name_order(const void *x, const void *y)
{
    return cc_win_compare_names(x, y, NULL);
}

/* A parent that does not exist yet cannot reveal case aliases during
 * traversal. Compare every planned spelling before creating any paths. */
int cc_win_check_names(const struct cc_placement **items, size_t count, struct cc_error *err)
{
    if (!count)
        return 0;
    struct cc_win_name *names = calloc(count, sizeof(*names));
    if (!names)
        return cc_fail(err, "Cannot check Windows output names");
    int rc = 0;
    for (size_t i = 0; i < count; ++i) {
        const char *path = items[i]->dest;
        names[i] = (struct cc_win_name){&items[i]->origins->entry, path, cc_windows_path(path)};
        if (!names[i].path) {
            rc = cc_fail(err, "Unsupported Windows name %s", path);
            goto done;
        }
        for (wchar_t *part = names[i].path; part;) {
            wchar_t *slash = wcschr(part, L'/');
            if (slash)
                *slash = 0;
            if (!valid_component(part) ||
                (part == names[i].path && !_wcsicmp(part, L".ccurate"))) {
                rc = cc_fail(err, "Unsupported or reserved Windows name %s", path);
                goto done;
            }
            if (slash)
                *slash++ = L'/';
            part = slash;
        }
    }
    qsort(names, count, sizeof(*names), cc_win_name_order);
    for (size_t i = 1; i < count; ++i) {
        bool conflict = false;
        if (!cc_win_compare_names(names + i - 1, names + i, &conflict) || conflict) {
            rc = cc_fail(err, "Conflicting Windows names %s and %s", names[i - 1].from,
                         names[i].from);
            break;
        }
    }
done:
    for (size_t i = 0; i < count; ++i)
        free(names[i].path);
    free(names);
    return rc;
}

static bool suitable(HANDLE handle, bool folder)
{
    BY_HANDLE_FILE_INFORMATION info;
    return GetFileType(handle) == FILE_TYPE_DISK &&
           GetFileInformationByHandle(handle, &info) &&
           !(info.dwFileAttributes & (FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == folder &&
           (folder || info.nNumberOfLinks == 1);
}

static bool exact_name(HANDLE handle, const wchar_t *name)
{
    FILE_NAME_INFO *full = malloc(65536);
    DWORD bytes = (DWORD)(wcslen(name) * sizeof(*name));
    bool ok = false;
    if (full && GetFileInformationByHandleEx(handle, FileNameInfo, full, 65536) &&
        full->FileNameLength >= bytes && !(full->FileNameLength % sizeof(*name))) {
        size_t start = (full->FileNameLength - bytes) / sizeof(*name);
        ok = (!start || full->FileName[start - 1] == L'\\') &&
             !memcmp(full->FileName + start, name, bytes);
    }
    free(full);
    return ok;
}

enum action { inspect, ensure, stage, rename_source };

/* 1 is reserved for an absent path, never a denied open or name collision.
 * Reject folded and short aliases even on a case-insensitive filesystem. */
static int component(HANDLE parent, const wchar_t *name, bool folder, enum action action,
                     HANDLE *out)
{
    if (!valid_component(name))
        return -1;
    USHORT bytes = (USHORT)(wcslen(name) * sizeof(*name));
    UNICODE_STRING leaf = {bytes, bytes, (wchar_t *)name};
    OBJECT_ATTRIBUTES object;
    InitializeObjectAttributes(&object, &leaf, OBJ_CASE_INSENSITIVE, parent, NULL);
    IO_STATUS_BLOCK result;
    ACCESS_MASK access = SYNCHRONIZE | FILE_READ_ATTRIBUTES |
                         (folder ? FILE_TRAVERSE : FILE_READ_DATA);
    ULONG share = FILE_SHARE_READ | (folder ? FILE_SHARE_WRITE : 0);
    ULONG options = FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT |
                    (folder ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE);
    if (action == rename_source) {
        access |= DELETE;
        share = 0;
    }
    if (action == stage) {
        access |= FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES | DELETE;
        share = 0;
    }
    HANDLE file;
    NTSTATUS status = NtCreateFile(&file, access, &object, &result, NULL, FILE_ATTRIBUTE_NORMAL,
                                   share, action == inspect || action == rename_source ? FILE_OPEN
                                          : action == ensure ? FILE_OPEN_IF : FILE_CREATE,
                                   options, NULL, 0);
    if (status < 0) {
        ULONG code = RtlNtStatusToDosError(status);
        SetLastError(code);
        return action == inspect && (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
                   ? 1 : -1;
    }
    if (!suitable(file, folder) || !exact_name(file, name)) {
        if (action == stage) {
            FILE_DISPOSITION_INFO remove = {.DeleteFile = TRUE};
            SetFileInformationByHandle(file, FileDispositionInfo, &remove, sizeof(remove));
        }
        CloseHandle(file);
        SetLastError(ERROR_INVALID_NAME);
        return -1;
    }
    *out = file;
    return 0;
}

/* Return a new owned handle. Validate even suffixes below missing parents
 * during read-only preview, before any folders can be created. */
static int walk(HANDLE root, const char *path, bool folder, bool create, HANDLE *out)
{
    if (!cc_valid_path(path))
        return -1;
    char *copy = strdup(path);
    if (!copy)
        return -1;
    HANDLE parent = root;
    int rc = 0;
    for (char *name = copy; name;) {
        char *next = strchr(name, '/');
        if (next)
            *next++ = 0;
        wchar_t *wide = cc_windows_path(name);
        if (!wide || !valid_component(wide)) {
            free(wide);
            rc = -1;
            break;
        }
        if (!rc) {
            HANDLE child;
            rc = component(parent, wide, next || folder, create ? ensure : inspect, &child);
            if (!rc) {
                if (parent != root)
                    CloseHandle(parent);
                parent = child;
            }
        }
        free(wide);
        if (rc < 0)
            break;
        name = next;
    }
    if (!rc)
        *out = parent;
    else if (parent != root)
        CloseHandle(parent);
    free(copy);
    return rc;
}

HANDLE cc_win_output_root(const char *absolute, struct cc_error *err)
{
    if (absolute && !strncmp(absolute, "\\\\?\\", 4))
        absolute += 4;
    if (!absolute || !*absolute || absolute[1] != ':' ||
        (absolute[2] != '/' && absolute[2] != '\\') ||
        !((absolute[0] >= 'a' && absolute[0] <= 'z') ||
          (absolute[0] >= 'A' && absolute[0] <= 'Z')))
        goto fail;
    wchar_t drive[] = {(wchar_t)absolute[0], L':', L'\\', 0};
    UINT type = GetDriveTypeW(drive);
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
        goto fail;
    HANDLE base = CreateFileW(drive, FILE_TRAVERSE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (base == INVALID_HANDLE_VALUE)
        goto fail;
    if (!suitable(base, true)) {
        CloseHandle(base);
        goto fail;
    }
    if (!absolute[3])
        return base;
    char *rel = strdup(absolute + 3);
    if (!rel) {
        CloseHandle(base);
        goto fail;
    }
    for (char *c = rel; *c; ++c)
        if (*c == '\\')
            *c = '/';
    size_t n = strlen(rel);
    if (n && rel[n - 1] == '/')
        rel[n - 1] = 0;
    HANDLE root;
    int rc = walk(base, rel, true, false, &root);
    free(rel);
    CloseHandle(base);
    if (!rc)
        return root;
fail:
    cc_fail(err, "Choose an existing local directory with exact spelling and no reparse points");
    return INVALID_HANDLE_VALUE;
}

int cc_win_directory(HANDLE root, const char *path, struct cc_error *err)
{
    HANDLE folder;
    if (walk(root, path, true, true, &folder))
        return cc_fail(err, "Cannot safely create or open folder %s", path);
    CloseHandle(folder);
    return 0;
}

HANDLE cc_win_open_file(HANDLE root, const char *relative, struct cc_error *err)
{
    HANDLE file;
    if (walk(root, relative, false, false, &file)) {
        cc_fail(err, "Cannot safely read %s", relative);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

/* Only the private delete-pending handle can bypass the ordinary named
 * file check. Its identity and link count are checked before and after. */
static int verify_stream(HANDLE input, HANDLE output, const struct cc_key *expected,
                         struct cc_error *err)
{
    LARGE_INTEGER zero = {0}, size;
    FILE_BASIC_INFO before, after;
    if (!GetFileSizeEx(input, &size) || !SetFilePointerEx(input, zero, NULL, FILE_BEGIN) ||
        !GetFileInformationByHandleEx(input, FileBasicInfo, &before, sizeof(before)))
        return cc_fail(err, "Cannot start the file read (Windows error %lu)", GetLastError());
    if ((uint64_t)size.QuadPart != expected->size)
        return cc_fail(err, "File length differs from the recorded size");
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    DWORD chunk = 256 * 1024;
    unsigned char *data = malloc(chunk);
    uint64_t count = 0;
    bool ok = ctx && data && EVP_DigestInit_ex(ctx, EVP_sha512(), NULL) == 1;
    DWORD failure = 0;
    while (ok && !cc_cancelled) {
        DWORD got = 0, sent = 0;
        ok = ReadFile(input, data, chunk, &got, NULL) != FALSE;
        if (!ok)
            failure = GetLastError();
        if (!ok || !got)
            break;
        ok = got <= expected->size - count && EVP_DigestUpdate(ctx, data, got) == 1;
        if (ok && output != INVALID_HANDLE_VALUE) {
            ok = WriteFile(output, data, got, &sent, NULL) && got == sent;
            if (!ok)
                failure = GetLastError();
        }
        count += got;
    }
    unsigned char hash[64];
    unsigned int length;
    ok = ok && !cc_cancelled && count == expected->size &&
         EVP_DigestFinal_ex(ctx, hash, &length) == 1 && length == sizeof(hash) &&
         (!count || !memcmp(expected->sha512, hash, sizeof(hash))) &&
         GetFileInformationByHandleEx(input, FileBasicInfo, &after, sizeof(after)) &&
         after.ChangeTime.QuadPart == before.ChangeTime.QuadPart &&
         after.LastWriteTime.QuadPart == before.LastWriteTime.QuadPart;
    EVP_MD_CTX_free(ctx);
    free(data);
    if (failure)
        return cc_fail(err, "File I/O failed at byte %llu (Windows error %lu)",
                       (unsigned long long)count, failure);
    return ok ? 0 : cc_fail(err, "File changed, interrupted or failed SHA-512 verification");
}

static int read_verified(HANDLE input, HANDLE output, const struct cc_key *expected,
                         struct cc_error *err)
{
    if (input == INVALID_HANDLE_VALUE)
        return expected->size ? cc_fail(err, "Missing input") : 0;
    if (!suitable(input, false))
        return cc_fail(err, "Expected a regular file with exactly one link");
    return verify_stream(input, output, expected, err);
}

bool cc_win_vacant(HANDLE root, const char *path, bool folder)
{
    HANDLE current;
    int rc = walk(root, path, folder, false, &current);
    if (!rc)
        CloseHandle(current);
    return rc == 1;
}

static int checked_path(HANDLE root, const char *relative, const struct cc_entry *expected,
                        bool times, struct cc_error *err)
{
    if (!expected || (expected->kind != CC_DIR && expected->kind != CC_FILE))
        return cc_fail(err, "Unsupported path type");
    HANDLE current;
    int rc = walk(root, relative, expected->kind == CC_DIR, false, &current);
    if (rc < 0)
        return cc_fail(err, "Unsafe or inaccessible path %s", relative);
    if (rc)
        return 1;
    if (expected->kind == CC_FILE)
        rc = read_verified(current, INVALID_HANDLE_VALUE, &expected->key, err);
    if (!rc && times && expected->kind == CC_FILE)
        rc = cc_win_check_times(current, expected, err);
    CloseHandle(current);
    return rc;
}

int cc_win_check(HANDLE root, const char *relative, const struct cc_entry *expected,
                 struct cc_error *err)
{
    return checked_path(root, relative, expected, false, err);
}

int cc_win_verify_output(HANDLE root, const char *relative, const struct cc_entry *expected,
                         struct cc_error *err)
{
    return checked_path(root, relative, expected, true, err);
}

/* Pin the actual source before hashing and use that same handle for
 * rename. A differently cased alias, a reparse point or an overlapping
 * hard link cannot be used to replace a different file. */
static HANDLE existing_parent(HANDLE root, const char *path, wchar_t **name)
{
    const char *slash = strrchr(path, '/');
    *name = cc_windows_path(slash ? slash + 1 : path);
    if (!*name || !valid_component(*name))
        return INVALID_HANDLE_VALUE;
    if (!slash)
        return root;
    char *prefix = strdup(path);
    if (!prefix)
        return INVALID_HANDLE_VALUE;
    prefix[slash - path] = 0;
    HANDLE parent;
    int rc = walk(root, prefix, true, false, &parent);
    free(prefix);
    return rc ? INVALID_HANDLE_VALUE : parent;
}

static int rename_new(HANDLE file, HANDLE parent, const wchar_t *leaf, struct cc_error *err)
{
    if (cc_cancelled)
        return cc_fail(err, "Cancelled before publication");
    DWORD n = (DWORD)(wcslen(leaf) * sizeof(*leaf));
    DWORD bytes = sizeof(FILE_RENAME_INFORMATION) + n;
    FILE_RENAME_INFORMATION *move = calloc(1, bytes);
    if (!move)
        return cc_fail(err, "Cannot allocate a rename request");
    IO_STATUS_BLOCK result;
    move->ReplaceIfExists = FALSE;
    move->RootDirectory = parent;
    move->FileNameLength = n;
    memcpy(move->FileName, leaf, n);
    NTSTATUS status = NtSetInformationFile(file, &result, move, bytes, FileRenameInformation);
    free(move);
    return status < 0 ? cc_fail(err, "Cannot publish without replacement (Windows error %lu)",
                                RtlNtStatusToDosError(status)) : 0;
}

int cc_win_rename(HANDLE root, const char *from, const char *to,
                  const struct cc_entry *expected, bool review, struct cc_error *err)
{
    wchar_t *old = NULL, *next = NULL;
    HANDLE a = existing_parent(root, from, &old);
    HANDLE b = existing_parent(root, to, &next);
    HANDLE file = INVALID_HANDLE_VALUE;
    int rc = -1;
    if (a == INVALID_HANDLE_VALUE || b == INVALID_HANDLE_VALUE ||
        component(a, old, false, review ? inspect : rename_source, &file)) {
        cc_fail(err, "Choose a verified file and two existing parent directories");
        goto done;
    }
    if (read_verified(file, INVALID_HANDLE_VALUE, &expected->key, err))
        goto done;
    rc = review ? 0 : rename_new(file, b, next, err);
done:
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    if (a != root && a != INVALID_HANDLE_VALUE)
        CloseHandle(a);
    if (b != root && b != INVALID_HANDLE_VALUE)
        CloseHandle(b);
    free(old);
    free(next);
    return rc;
}

static FILETIME timestamp(int64_t ns)
{
    ULARGE_INTEGER value;
    int64_t ticks = ns / 100 - (ns % 100 < 0);
    value.QuadPart = (ULONGLONG)(ticks + INT64_C(116444736000000000));
    return (FILETIME){value.LowPart, value.HighPart};
}

/* FILETIME has 100 ns precision. Use the same conversion during writing
 * and auditing, including for imported records with finer timestamps.
 * Reading a file can advance its access time, so it is never evidence. */
int cc_win_check_times(HANDLE file, const struct cc_entry *expected, struct cc_error *err)
{
    FILETIME creation, write;
    FILETIME created = timestamp(expected->btime_ns), modified = timestamp(expected->mtime_ns);
    if (!GetFileTime(file, &creation, NULL, &write))
        return cc_fail(err, "Cannot read file times");
    if (CompareFileTime(&write, &modified))
        return cc_fail(err, "Modification time differs at 100 ns precision");
    if (expected->btime_ns && CompareFileTime(&creation, &created))
        return cc_fail(err, "Creation time differs at 100 ns precision");
    return 0;
}

static BOOL disposition(HANDLE file, BOOL remove)
{
    FILE_DISPOSITION_INFO info = {.DeleteFile = remove};
    return SetFileInformationByHandle(file, FileDispositionInfo, &info, sizeof(info));
}

static int apply_times(HANDLE output, const struct cc_entry *expected, struct cc_error *err)
{
    FILETIME created = timestamp(expected->btime_ns), modified = timestamp(expected->mtime_ns);
    FILETIME accessed = timestamp(expected->atime_ns);
    if (!SetFileTime(output, expected->btime_ns ? &created : NULL,
                     expected->atime_ns ? &accessed : NULL, &modified))
        return cc_fail(err, "Cannot apply recorded times (Windows error %lu)", GetLastError());
    return cc_win_check_times(output, expected, err);
}

static int stage_and_publish(HANDLE output, const wchar_t *temp, HANDLE parent, const wchar_t *leaf,
                             HANDLE input, const struct cc_entry *expected, struct cc_error *err)
{
    BY_HANDLE_FILE_INFORMATION opened, current;
    if (!GetFileInformationByHandle(output, &opened))
        return cc_fail(err, "Cannot identify temporary file (Windows error %lu)", GetLastError());
    if ((!opened.nFileIndexLow && !opened.nFileIndexHigh) || opened.nNumberOfLinks != 1)
        return cc_fail(err, "Temporary file requires a stable identity and exactly one link");
    if (!disposition(output, TRUE))
        return cc_fail(err, "Cannot protect temporary file (Windows error %lu)", GetLastError());
    if (read_verified(input, output, &expected->key, err))
        return -1;
    if (!FlushFileBuffers(output))
        return cc_fail(err, "Cannot flush temporary file (Windows error %lu)", GetLastError());

    /* A pending deletion can temporarily lower the visible link count to
     * zero. Read the same exclusive handle and leave its cleanup armed. */
    struct cc_error reason = {0};
    if (verify_stream(output, INVALID_HANDLE_VALUE, &expected->key, &reason))
        return cc_fail(err, "Temporary file readback failed. %s", reason.message);
    if (apply_times(output, expected, err))
        return -1;
    if (!disposition(output, FALSE))
        return cc_fail(err, "Cannot release temporary file (Windows error %lu)", GetLastError());
    FILE_STANDARD_INFO info;
    if (!GetFileInformationByHandle(output, &current) ||
        !GetFileInformationByHandleEx(output, FileStandardInfo, &info, sizeof(info)))
        return cc_fail(err, "Cannot recheck temporary file (Windows error %lu)", GetLastError());
    if (info.DeletePending || info.Directory || info.NumberOfLinks != 1 ||
        (uint64_t)info.EndOfFile.QuadPart != expected->key.size ||
        current.dwVolumeSerialNumber != opened.dwVolumeSerialNumber ||
        current.nFileIndexLow != opened.nFileIndexLow || current.nFileIndexHigh != opened.nFileIndexHigh ||
        !suitable(output, false) || !exact_name(output, temp))
        return cc_fail(err, "Temporary file identity, name, size or link state changed");
    return rename_new(output, parent, leaf, err);
}

static int publish(HANDLE parent, const wchar_t *leaf, HANDLE input,
                   const struct cc_entry *expected, struct cc_error *err)
{
    char uuid[37];
    if (cc_uuid(uuid, err))
        return -1;
    wchar_t *temp = cc_windows_path(uuid);
    if (!temp)
        return cc_fail(err, "Cannot allocate a temporary name");
    HANDLE output;
    if (component(parent, temp, false, stage, &output)) {
        DWORD code = GetLastError();
        free(temp);
        return cc_fail(err, "Cannot create a temporary file (Windows error %lu)", code);
    }
    int rc = stage_and_publish(output, temp, parent, leaf, input, expected, err);
    free(temp);
    if (rc) {
        disposition(output, TRUE);
    } else {
        /* NTFS may restore a previous occupant's creation time on rename.
         * Reapply the recorded times while the output is still exclusive. */
        struct cc_error reason = {0};
        if (apply_times(output, expected, &reason))
            rc = cc_fail(err, "File published. %s", reason.message);
        else if (!FlushFileBuffers(output))
            rc = cc_fail(err, "File published. Flush failed (Windows error %lu)", GetLastError());
    }
    CloseHandle(output);
    return rc;
}

int cc_win_copy(HANDLE root, const char *relative, HANDLE input, const struct cc_entry *expected,
                struct cc_error *err)
{
    if (!expected || expected->kind != CC_FILE || !cc_valid_path(relative))
        return cc_fail(err, "Choose a regular file and a relative output path");
    const char *slash = strrchr(relative, '/');
    wchar_t *leaf = cc_windows_path(slash ? slash + 1 : relative);
    if (!leaf || !valid_component(leaf)) {
        free(leaf);
        return cc_fail(err, "Unsupported Windows output name");
    }
    HANDLE parent = root;
    int rc = 0;
    if (slash) {
        char *prefix = strdup(relative);
        if (prefix)
            prefix[slash - relative] = 0;
        if (!prefix || walk(root, prefix, true, true, &parent))
            rc = cc_fail(err, "Cannot prepare the destination folder");
        free(prefix);
    }
    if (!rc)
        rc = publish(parent, leaf, input, expected, err);
    free(leaf);
    if (parent != root)
        CloseHandle(parent);
    return rc;
}
#endif
