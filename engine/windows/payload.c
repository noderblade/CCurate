/* A separate, explicit live read. The selected root must contain exactly the
 * opened publication as its active ledger. Names are relative to pinned
 * directory handles. Never fall back to a recorded supplier or old mapping. */
#include "reader.h"
#include "../catalog/private.h"
#include "../transfer/internal.h"

struct snapshot {
    uint64_t volume, id, bytes;
    int64_t change, nanos;
};

#ifdef _WIN32
#include "input.h"
#include <io.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>

static int descriptor(HANDLE handle)
{
    if (handle == INVALID_HANDLE_VALUE)
        return -1;
    int fd = _open_osfhandle((intptr_t)handle, _O_BINARY | _O_RDONLY | _O_NOINHERIT);
    if (fd < 0)
        CloseHandle(handle);
    return fd;
}

static int open_root(const char *root)
{
    wchar_t *path = cc_windows_path(root);
    if (!path || !((path[0] >= L'A' && path[0] <= L'Z') ||
                   (path[0] >= L'a' && path[0] <= L'z')) ||
        path[1] != L':' || (path[2] != L'\\' && path[2] != L'/')) {
        free(path);
        return -1;
    }
    wchar_t drive[] = {path[0], L':', L'\\', 0};
    UINT type = GetDriveTypeW(drive);
    HANDLE handle = INVALID_HANDLE_VALUE;
    if (type == DRIVE_FIXED || type == DRIVE_REMOVABLE)
        handle = CreateFileW(path, FILE_TRAVERSE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    free(path);
    return descriptor(handle);
}

/* No path concatenation and no Win32 device or stream interpretation.
 * Reject short-name aliases and case folding as evidence of another name. */
static int child(int parent, const char *name, bool directory)
{
    if (strpbrk(name, "\\/:*?\"<>|"))
        return -1;
    wchar_t *wide = cc_windows_path(name);
    size_t units = wide ? wcslen(wide) : 0;
    if (!units || units > 255 || wide[units - 1] == L'.' || wide[units - 1] == L' ') {
        free(wide);
        return -1;
    }
    USHORT bytes = (USHORT)(units * sizeof(wchar_t));
    UNICODE_STRING leaf = {bytes, bytes, wide};
    OBJECT_ATTRIBUTES object;
    InitializeObjectAttributes(&object, &leaf, 0, (HANDLE)_get_osfhandle(parent), NULL);
    IO_STATUS_BLOCK status;
    HANDLE handle;
    ULONG options = FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT |
                    (directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE);
    ACCESS_MASK access = SYNCHRONIZE | FILE_READ_ATTRIBUTES |
                         (directory ? FILE_TRAVERSE : FILE_READ_DATA);
    ULONG share = FILE_SHARE_READ | (directory ? FILE_SHARE_WRITE : 0);
    if (NtOpenFile(&handle, access, &object, &status, share, options) < 0) {
        free(wide);
        return -1;
    }
    FILE_NAME_INFO *full = malloc(65536);
    bool exact = false;
    if (full && GetFileInformationByHandleEx(handle, FileNameInfo, full, 65536) &&
        full->FileNameLength >= bytes && full->FileNameLength % sizeof(wchar_t) == 0) {
        size_t start = (full->FileNameLength - bytes) / sizeof(wchar_t);
        exact = (!start || full->FileName[start - 1] == L'\\') &&
                !memcmp(full->FileName + start, wide, bytes);
    }
    free(full);
    free(wide);
    if (!exact) {
        CloseHandle(handle);
        return -1;
    }
    return descriptor(handle);
}

static bool observe(int fd, bool directory, struct snapshot *out)
{
    HANDLE handle = (HANDLE)_get_osfhandle(fd);
    BY_HANDLE_FILE_INFORMATION info;
    FILE_BASIC_INFO basic;
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info) ||
        !GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic)) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory ||
        (!directory && info.nNumberOfLinks != 1))
        return false;
    *out = (struct snapshot){
        .volume = info.dwVolumeSerialNumber,
        .id = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow,
        .bytes = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow,
        .change = basic.ChangeTime.QuadPart,
        .nanos = basic.LastWriteTime.QuadPart};
    return out->id != 0;
}
#else
#include <sys/file.h>

static int open_root(const char *root)
{
    int fd = root[0] == '/' ? open(root, CC_DIR_FLAGS) : -1;
    if (fd >= 0 && flock(fd, LOCK_SH | LOCK_NB)) {
        close(fd);
        return -1;
    }
    return fd;
}

static int child(int parent, const char *name, bool directory)
{
    return openat(parent, name, directory ? CC_DIR_FLAGS : CC_READ_FLAGS);
}

static bool observe(int fd, bool directory, struct snapshot *out)
{
    struct stat s;
    if (fstat(fd, &s) || s.st_size < 0 ||
        (directory ? !S_ISDIR(s.st_mode) : !S_ISREG(s.st_mode) || s.st_nlink != 1))
        return false;
#ifdef __APPLE__
    struct timespec changed = s.st_ctimespec;
#else
    struct timespec changed = s.st_ctim;
#endif
    *out = (struct snapshot){.volume = s.st_dev, .id = s.st_ino, .bytes = s.st_size,
                             .change = changed.tv_sec, .nanos = changed.tv_nsec};
    return true;
}
#endif

static bool unchanged(int fd, bool directory, const struct snapshot *before)
{
    struct snapshot after;
    return fd >= 0 && observe(fd, directory, &after) && before->id == after.id &&
           before->volume == after.volume && before->bytes == after.bytes &&
           before->change == after.change && before->nanos == after.nanos;
}

static int open_relative(int root, uint64_t volume, const char *path, struct snapshot *stamp)
{
    if (!cc_valid_path(path))
        return -1;
    char *copy = strdup(path);
    if (!copy)
        return -1;
    int current = root;
    for (char *name = copy;;) {
        char *slash = strchr(name, '/');
        if (slash)
            *slash = 0;
        int next = cc_cancelled ? -1 : child(current, name, slash != NULL);
        if (current != root)
            close(current);
        current = next;
        if (current < 0)
            break;
        if (!observe(current, slash != NULL, stamp) || stamp->volume != volume) {
            close(current);
            current = -1;
            break;
        }
        if (!slash)
            break;
        name = slash + 1;
    }
    free(copy);
    return current;
}

static bool still_named(int root, const char *name, const struct snapshot *before)
{
    struct snapshot after;
    int fd = open_relative(root, before->volume, name, &after);
    if (fd < 0)
        return false;
    bool same = unchanged(fd, false, before);
    close(fd);
    return same;
}

static bool matches_ledger(int fd, const struct cc_book *book, struct cc_error *err)
{
    unsigned char a[32768], b[32768];
    for (uint64_t offset = 0; offset < book->end;) {
        size_t n = book->end - offset > sizeof(a) ? sizeof(a) : (size_t)(book->end - offset);
        if (cc_cancelled || cc_read_at(fd, a, n, offset, err) ||
            cc_read_at(book->db, b, n, offset, err) || memcmp(a, b, n))
            return false;
        offset += n;
    }
    return true;
}

static int check_one(int root, uint64_t volume, const struct cc_operation *op,
                     struct cc_error *err)
{
    const char *dest = op->item.dest;
    if (op->state != CC_COMPLETE || !cc_safe_dest(dest))
        return cc_fail(err, "Placement is not complete");
    struct snapshot before;
    int fd = open_relative(root, volume, dest, &before);
    if (fd < 0)
        return cc_fail(err, "Expected an available regular file on this volume without links");
    const struct cc_key *expected = &op->item.origins->entry.key;
    struct cc_key read_key;
    int rc = before.bytes != expected->size ? cc_fail(err, "Different length")
                                           : cc_hash_fd(fd, &read_key, err);
    if (!rc && (read_key.size != expected->size ||
                (expected->size && cc_key_cmp(&read_key, expected))))
        rc = cc_fail(err, "Different SHA-512 or length");
    if (!rc && (!unchanged(fd, false, &before) || !still_named(root, dest, &before)))
        rc = cc_fail(err, "File changed or was replaced during verification");
    close(fd);
    return rc;
}

int cc_read_payloads(const struct cc_book *book, const char *path, const char *root,
                     struct cc_error *err)
{
    static const char active[] = CC_CONTROL "/" CC_LEDGER;
    struct snapshot base, ledger, source;
    int dir = open_root(root), fd = -1;
    int rc = -1;
    if (dir < 0 || !observe(dir, true, &base)) {
        cc_fail(err, "Choose an absolute, local archive folder without a link or reparse point");
        goto done;
    }
    fd = open_relative(dir, base.volume, active, &ledger);
    if (fd < 0 || !observe(book->db, false, &source) || ledger.bytes != book->end ||
        !matches_ledger(fd, book, err) || !unchanged(fd, false, &ledger)) {
        cc_fail(err, "The active ledger is unavailable or differs. Reopen the current archive.");
        goto done;
    }
    size_t verified = 0, failed = 0;
    const char *first = NULL;
    struct cc_error reason = {0};
    for (size_t i = 0; i < book->count && !cc_cancelled; ++i) {
        const struct cc_operation *op = book->ops + i;
        if ((path && strcmp(path, op->item.dest)) || op->item.origins->entry.kind != CC_FILE)
            continue;
        struct cc_error issue = {0};
        if (check_one(dir, base.volume, op, &issue)) {
            if (!failed++) {
                first = op->item.dest;
                reason = issue;
            }
        } else {
            ++verified;
        }
        if (path)
            break;
    }
    int current = open_root(root);
    bool stable = unchanged(current, true, &base) && unchanged(fd, false, &ledger) &&
                  unchanged(book->db, false, &source) && still_named(current, active, &ledger);
    if (current >= 0)
        close(current);
    if (!stable || cc_cancelled) {
        cc_fail(err, "Verification interrupted or the archive changed. Check again.");
        goto done;
    }
    if (!verified && !failed) {
        cc_fail(err, "Choose a recorded file");
        goto done;
    }
    cc_reader_field("archive", book->uuid);
    cc_reader_field("root", root);
    if (path)
        cc_reader_field("destination", path);
    printf("matched\t%zu\nfailed\t%zu\n", verified, failed);
    cc_reader_field("evidence", "File bytes only. Metadata and original files were not checked.");
    if (first) {
        cc_reader_field("first_failure", first);
        cc_fail(err, "%llu matching files, %llu failed. First issue: %s",
                (unsigned long long)verified, (unsigned long long)failed, reason.message);
        goto done;
    }
    rc = 0;
done:
    if (fd >= 0)
        close(fd);
    if (dir >= 0)
        close(dir);
    return rc;
}
