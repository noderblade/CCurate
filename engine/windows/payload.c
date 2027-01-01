/* A separate, explicit live read. The selected root must contain exactly the
 * opened publication as its active ledger. Names are relative to pinned
 * directory handles. Never fall back to a recorded supplier or old mapping. */
#include "reader.h"
#include "ccurate/project.h"
#include "../catalog/private.h"
#include "../transfer/internal.h"

struct snapshot {
    uint64_t volume, id, bytes;
    int64_t change, nanos;
};

#ifdef _WIN32
#include "scan.h"
#include <io.h>
#define WIN32_LEAN_AND_MEAN
#include "write.h"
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

static int open_root(const char *root, bool inventory)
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
        handle = CreateFileW(path, FILE_TRAVERSE | FILE_READ_ATTRIBUTES | SYNCHRONIZE |
                             (inventory ? FILE_LIST_DIRECTORY : 0),
                             FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    free(path);
    return descriptor(handle);
}

/* No path concatenation and no Win32 device or stream interpretation.
 * Reject short-name aliases and case folding as evidence of another name. */
HANDLE cc_windows_child(HANDLE parent, const char *name, bool directory, bool inventory)
{
    if (strpbrk(name, "\\/:*?\"<>|"))
        return INVALID_HANDLE_VALUE;
    wchar_t *wide = cc_windows_path(name);
    size_t units = wide ? wcslen(wide) : 0;
    if (!units || units > 255 || wide[units - 1] == L'.' || wide[units - 1] == L' ') {
        free(wide);
        return INVALID_HANDLE_VALUE;
    }
    USHORT bytes = (USHORT)(units * sizeof(wchar_t));
    UNICODE_STRING leaf = {bytes, bytes, wide};
    OBJECT_ATTRIBUTES object;
    InitializeObjectAttributes(&object, &leaf, 0, parent, NULL);
    IO_STATUS_BLOCK status;
    HANDLE handle;
    ULONG options = FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT |
                    (directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE);
    ACCESS_MASK access = SYNCHRONIZE | FILE_READ_ATTRIBUTES |
                         (directory ? FILE_TRAVERSE : FILE_READ_DATA) |
                         (inventory ? FILE_LIST_DIRECTORY : 0);
    ULONG share = FILE_SHARE_READ | (directory ? FILE_SHARE_WRITE : 0);
    if (NtOpenFile(&handle, access, &object, &status, share, options) < 0) {
        free(wide);
        return INVALID_HANDLE_VALUE;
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
        return INVALID_HANDLE_VALUE;
    }
    return handle;
}

static int child(int parent, const char *name, bool directory, bool inventory)
{
    return descriptor(cc_windows_child((HANDLE)_get_osfhandle(parent), name, directory, inventory));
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
#include <dirent.h>

static int open_root(const char *root, bool inventory)
{
    (void)inventory;
    int fd = root[0] == '/' ? open(root, CC_DIR_FLAGS) : -1;
    if (fd >= 0 && flock(fd, LOCK_SH | LOCK_NB)) {
        close(fd);
        return -1;
    }
    return fd;
}

static int child(int parent, const char *name, bool directory, bool inventory)
{
    (void)inventory;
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

static int open_relative(int root, uint64_t volume, const char *path, bool folder,
                         struct snapshot *stamp)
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
        int next = cc_cancelled ? -1 : child(current, name, slash || folder, !slash && folder);
        if (current != root)
            close(current);
        current = next;
        if (current < 0)
            break;
        if (!observe(current, slash || folder, stamp) || stamp->volume != volume) {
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
    int fd = open_relative(root, before->volume, name, false, &after);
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

enum outcome { outside, matched, pending, unavailable, length, unreadable, different, replaced, times_differ };

static const char *const labels[] = {
    "outside", "matched", "pending", "unavailable", "length", "unreadable", "different", "replaced", "times"
};

static enum outcome check_one(int root, uint64_t volume, const struct cc_operation *op,
                              bool times, struct cc_error *err)
{
    const char *dest = op->item.dest;
    if (op->state != CC_COMPLETE || !cc_safe_dest(dest)) {
        cc_fail(err, "Placement is not complete");
        return pending;
    }
    struct snapshot before;
    int fd = open_relative(root, volume, dest, false, &before);
    if (fd < 0) {
        cc_fail(err, "Expected an available regular file on this volume without links");
        return unavailable;
    }
    const struct cc_key *expected = &op->item.origins->entry.key;
    struct cc_key read_key;
    enum outcome result = matched;
    if (before.bytes != expected->size) {
        cc_fail(err, "Different length");
        result = length;
    } else if (cc_hash_fd(fd, &read_key, err)) {
        result = unreadable;
    } else if (read_key.size != expected->size ||
               (expected->size && cc_key_cmp(&read_key, expected))) {
        cc_fail(err, "Different SHA-512 or length");
        result = different;
    }
#ifdef _WIN32
    if (times && result == matched &&
        cc_win_check_times((HANDLE)_get_osfhandle(fd), &op->item.origins->entry, err))
        result = times_differ;
#else
    (void)times;
#endif
    if (!unchanged(fd, false, &before) || !still_named(root, dest, &before)) {
        cc_fail(err, "File changed or was replaced during verification");
        result = replaced;
    }
    close(fd);
    return result;
}

struct folder {
    struct folder *next;
    char *path;
    struct snapshot before;
};

struct walk {
    struct folder *current, *tail;
    int root, parent;
    cc_live_member visit;
    void *context;
};

static int inspect_member(struct walk *walk, const char *name, enum cc_kind kind, uint64_t id,
                          uint64_t bytes, struct cc_error *err)
{
    const char *prefix = walk->current->path;
    if (!prefix && !strcmp(name, CC_CONTROL))
        return 0;
    char *path = prefix ? cc_join(prefix, name) : strdup(name);
    if (!path)
        return cc_fail(err, "Cannot retain archive path");
    bool folder = kind == CC_DIR;
    int fd = folder || kind == CC_FILE ? child(walk->parent, name, folder, false) : -1;
    struct snapshot before;
    int rc = 0;
    if (fd >= 0 && !observe(fd, folder, &before)) {
        close(fd);
        fd = -1;
    }
    if (folder && fd < 0)
        rc = cc_fail(err, "Cannot enumerate archive directory %s", path);
    if (fd >= 0 && (walk->current->before.volume != before.volume || before.id != id))
        rc = cc_fail(err, "Archive entry changed or crossed volumes at %s", path);
    if (!rc)
        rc = walk->visit(walk->context, path, kind, fd, fd < 0 ? bytes : before.bytes, err);
    if (!rc && folder) {
        struct folder *next = calloc(1, sizeof(*next));
        if (next) {
            next->before = before;
            next->path = path;
            path = NULL;
            walk->tail->next = next;
            walk->tail = next;
        } else {
            rc = cc_fail(err, "Cannot schedule archive directory");
        }
    } else if (!rc && fd >= 0 && (!unchanged(fd, false, &before) ||
                                  !still_named(walk->root, path, &before))) {
        rc = cc_fail(err, "File changed during verification at %s", path);
    }
    if (fd >= 0)
        close(fd);
    free(path);
    return rc;
}

#ifdef _WIN32
static int inspect_win(void *context, const char *name, const FILE_ID_BOTH_DIR_INFO *entry,
                       struct cc_error *err)
{
    DWORD mask = entry->FileAttributes;
    enum cc_kind kind = mask & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)
                            ? CC_SPECIAL : mask & FILE_ATTRIBUTE_DIRECTORY ? CC_DIR : CC_FILE;
    return inspect_member(context, name, kind, (uint64_t)entry->FileId.QuadPart,
                          (uint64_t)entry->EndOfFile.QuadPart, err);
}
#endif

static int inspect_folder(struct walk *walk, struct cc_error *err)
{
#ifdef _WIN32
    return cc_windows_names((HANDLE)_get_osfhandle(walk->parent), inspect_win, walk, err);
#else
    int copy = dup(walk->parent);
    DIR *stream = copy < 0 ? NULL : fdopendir(copy);
    if (!stream) {
        if (copy >= 0)
            close(copy);
        return cc_fail(err, "Cannot list archive directory");
    }
    int rc = 0;
    while (!rc && !cc_cancelled) {
        errno = 0;
        struct dirent *entry = readdir(stream);
        if (!entry) {
            if (errno)
                rc = cc_fail(err, "Incomplete archive directory listing");
            break;
        }
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, ".."))
            continue;
        struct stat st;
        if (fstatat(walk->parent, name, &st, AT_SYMLINK_NOFOLLOW)) {
            rc = cc_fail(err, "Cannot identify archive entry %s", name);
            break;
        }
        enum cc_kind kind = S_ISDIR(st.st_mode) ? CC_DIR :
                            S_ISREG(st.st_mode) && st.st_nlink == 1 ? CC_FILE : CC_SPECIAL;
        rc = inspect_member(walk, name, kind, st.st_ino, st.st_size, err);
    }
    closedir(stream);
    return rc;
#endif
}

/* Only the root and the current directory need open handles. Reopen
 * queued names component by component and reject identity changes. */
static int inventory(int root, const struct snapshot *base, cc_live_member visit,
                     void *context, struct cc_error *err)
{
    struct folder top = {.before = *base};
    struct walk walk = {.current = &top, .tail = &top, .root = root, .parent = root,
                        .visit = visit, .context = context};
    int rc = 0;
    for (struct folder *at = &top; !rc && at && !cc_cancelled; at = at->next) {
        struct snapshot current;
        walk.current = at;
        walk.parent = at->path ? open_relative(root, base->volume, at->path, true, &current) : root;
        if (!unchanged(walk.parent, true, &at->before))
            rc = cc_fail(err, "Archive directory changed before inspection");
        if (!rc)
            rc = inspect_folder(&walk, err);
        if (!rc && !unchanged(walk.parent, true, &at->before))
            rc = cc_fail(err, "Archive directory changed during inspection");
        if (walk.parent >= 0 && walk.parent != root)
            close(walk.parent);
    }
    for (struct folder *at = top.next; at;) {
        if (!rc && !cc_cancelled) {
            struct snapshot current;
            int fd = open_relative(root, base->volume, at->path, true, &current);
            if (!unchanged(fd, true, &at->before))
                rc = cc_fail(err, "Archive directory changed after listing: %s", at->path);
            if (fd >= 0)
                close(fd);
        }
        struct folder *next = at->next;
        free(at->path);
        free(at);
        at = next;
    }
    return rc;
}

static int read_archive(const struct cc_book *book, const char *root,
                        const struct cc_payload_scope *scope, cc_live_member visit,
                        void *context, struct cc_error *err)
{
    static const char active[] = CC_CONTROL "/" CC_LEDGER;
    struct snapshot base, ledger, source;
    unsigned char *results = NULL;
    int dir = open_root(root, visit != NULL), fd = -1;
    int rc = -1;
    if (dir < 0 || !observe(dir, true, &base)) {
        cc_fail(err, "Choose an absolute, local archive folder without a link or reparse point");
        goto done;
    }
    fd = open_relative(dir, base.volume, active, false, &ledger);
    if (fd < 0 || !observe(book->db, false, &source) || ledger.bytes != book->end ||
        !matches_ledger(fd, book, err) || !unchanged(fd, false, &ledger)) {
        cc_fail(err, "The active ledger is unavailable or differs. Reopen the current archive.");
        goto done;
    }
    /* Keep one byte per placement only on request. Do not emit file claims
     * until we have rechecked the root and both ledger handles. */
    if (scope && scope->details && book->count) {
        results = calloc(book->count, sizeof(*results));
        if (!results) {
            cc_fail(err, "Cannot retain file results");
            goto done;
        }
    }
    size_t verified = 0, failed = 0;
    const char *first = NULL;
    struct cc_error reason = {0};
    if (visit && inventory(dir, &base, visit, context, err))
        goto done;
    for (size_t i = 0; !visit && i < book->count && !cc_cancelled; ++i) {
        const struct cc_operation *op = book->ops + i;
        const char *dest = op->item.dest;
        if (op->item.origins->entry.kind != CC_FILE ||
            (scope->file && strcmp(scope->file, dest)) ||
            (scope->folder && (!cc_under(scope->folder, dest) || !strcmp(scope->folder, dest))))
            continue;
        struct cc_error issue = {0};
        enum outcome result = check_one(dir, base.volume, op, scope->times, &issue);
        if (results)
            results[i] = (unsigned char)result;
        if (result != matched) {
            if (!failed++) {
                first = op->item.dest;
                reason = issue;
            }
        } else {
            ++verified;
        }
        if (scope->file)
            break;
    }
    int current = open_root(root, false);
    bool stable = unchanged(current, true, &base) && unchanged(fd, false, &ledger) &&
                  unchanged(book->db, false, &source) && still_named(current, active, &ledger);
    if (current >= 0)
        close(current);
    if (!stable || cc_cancelled) {
        cc_fail(err, "Verification interrupted or the archive changed. Check again.");
        goto done;
    }
    if (visit) {
        rc = 0;
        goto done;
    }
    if (!verified && !failed) {
        cc_fail(err, "%s", scope->folder ? "Choose a folder containing recorded files"
                                        : "Choose a recorded file");
        goto done;
    }
    cc_reader_field("archive", book->uuid);
    cc_reader_field("root", root);
    if (scope->file)
        cc_reader_field("destination", scope->file);
    if (scope->folder)
        cc_reader_field("folder", scope->folder);
    printf("matched\t%zu\nfailed\t%zu\n", verified, failed);
    cc_reader_field("evidence", scope->times
        ? "File bytes, modification and known creation times at 100 ns precision. "
          "Other metadata and original files were not checked."
        : "File bytes only. Metadata and original files were not checked.");
    if (results) {
        for (size_t i = 0; i < book->count; ++i) {
            if (results[i] == outside)
                continue;
            const struct cc_placement *p = &book->ops[i].item;
            printf("file\t%s\t%" PRIu64 "\t", labels[results[i]], p->origins->entry.key.size);
            cc_reader_escape(p->dest);
            putchar('\n');
        }
    }
    if (first) {
        cc_reader_field("first_failure", first);
        cc_fail(err, "%llu matching files, %llu failed. First issue: %s",
                (unsigned long long)verified, (unsigned long long)failed, reason.message);
        goto done;
    }
    rc = 0;
done:
    free(results);
    if (fd >= 0)
        close(fd);
    if (dir >= 0)
        close(dir);
    return rc;
}

int cc_read_payloads(const struct cc_book *book, const char *root,
                     const struct cc_payload_scope *scope, struct cc_error *err)
{
    return read_archive(book, root, scope, NULL, NULL, err);
}

int cc_archive_inventory(const struct cc_book *book, const char *root, cc_live_member visit,
                         void *context, struct cc_error *err)
{
    return read_archive(book, root, NULL, visit, context, err);
}
