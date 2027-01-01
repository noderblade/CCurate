#include "scan.h"
#include "../catalog/fields.h"
#include "reader.h"
#include "ccurate/embedded.h"

#include <fcntl.h>
#include <io.h>
#include <stddef.h>
#include <stdlib.h>
#include <wchar.h>

/* Directory identities and file numbers are ephemeral race checks. Only
 * the independently observed metadata and verified data reach the catalog. */
struct identity {
    uint64_t id;
    DWORD volume;
    LONGLONG changed, modified;
};

struct directory {
    struct directory *next;
    char *relative;
    uint32_t row;
    struct identity expected;
};

struct scan {
    struct cc_builder *builder;
    struct cc_catalog *previous;
    uint64_t reused;
    struct directory *head, *tail;
    const wchar_t *base;
    ULONGLONG started, reported;
};

struct child {
    struct identity identity;
    char *name;
    DWORD attributes;
    LONGLONG created, accessed, size;
};

static bool identify(HANDLE h, struct identity *id, uint64_t *size, bool directory)
{
    FILE_BASIC_INFO basic;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic)) ||
        (basic.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) ||
        !!(basic.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory) {
        return false;
    }
    id->id = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    id->volume = info.dwVolumeSerialNumber;
    id->changed = basic.ChangeTime.QuadPart;
    id->modified = basic.LastWriteTime.QuadPart;
    if (size) {
        *size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    }
    return true;
}

static bool stable(HANDLE h, const struct identity *expected, const uint64_t *size)
{
    struct identity now;
    uint64_t length;
    return identify(h, &now, &length, !size) && now.id == expected->id &&
           now.volume == expected->volume && now.changed == expected->changed &&
           now.modified == expected->modified && (!size || length == *size);
}

static int order(const void *left, const void *right)
{
    const struct child *a = left, *b = right;
    return strcmp(a->name, b->name);
}

static char *filename(const FILE_ID_BOTH_DIR_INFO *entry)
{
    size_t units = entry->FileNameLength / sizeof(wchar_t);
    wchar_t *wide = calloc(units + 1, sizeof(*wide));
    if (!wide) {
        return NULL;
    }
    memcpy(wide, entry->FileName, entry->FileNameLength);
    /* There is no lossy replacement path for ill-formed UTF-16. */
    char *name = wcslen(wide) == units && !wcspbrk(wide, L"/\\:") ? cc_windows_utf8(wide) : NULL;
    free(wide);
    return name;
}

/* Enumerate the opened handle itself. An I/O error is never accepted as an
 * empty folder, even after some entries were returned successfully. */
int cc_windows_names(HANDLE folder, cc_name_visitor visit, void *context, struct cc_error *err)
{
    enum { CC_WIN_BLOCK = 65536 };
    _Alignas(FILE_ID_BOTH_DIR_INFO) uint8_t bytes[CC_WIN_BLOCK];
    while (!cc_cancelled) {
        if (!GetFileInformationByHandleEx(folder, FileIdBothDirectoryInfo, bytes, sizeof(bytes))) {
            DWORD code = GetLastError();
            if (code != ERROR_NO_MORE_FILES) {
                return cc_fail(err, "Incomplete folder listing (Windows error %lu)",
                               (unsigned long)code);
            }
            return 0;
        }
        size_t at = 0;
        for (;;) {
            FILE_ID_BOTH_DIR_INFO *item = (FILE_ID_BOTH_DIR_INFO *)(bytes + at);
            size_t prefix = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
            if (sizeof(bytes) - at < prefix || !item->FileNameLength ||
                item->FileNameLength % sizeof(wchar_t) ||
                item->FileNameLength > sizeof(bytes) - at - prefix) {
                return cc_fail(err, "Unexpected folder record size");
            }
            char *name = filename(item);
            if (!name) {
                return cc_fail(err, "A filename cannot be represented losslessly");
            }
            bool dot = !strcmp(name, ".") || !strcmp(name, "..");
            int rc = dot ? 0 : visit(context, name, item, err);
            free(name);
            if (rc)
                return rc;
            if (!item->NextEntryOffset) {
                break;
            }
            if (item->NextEntryOffset > sizeof(bytes) - at ||
                item->NextEntryOffset < prefix + item->FileNameLength ||
                item->NextEntryOffset % 8) {
                return cc_fail(err, "Invalid folder entry offset");
            }
            at += item->NextEntryOffset;
        }
    }
    return cc_fail(err, "Scan cancelled");
}

struct listing {
    struct child *items;
    size_t count, capacity;
    DWORD volume;
};

static int collect(void *context, const char *name, const FILE_ID_BOTH_DIR_INFO *item,
                   struct cc_error *err)
{
    struct listing *list = context;
    if (list->count == list->capacity) {
        size_t next = list->capacity ? 2 * list->capacity : 128;
        struct child *more = next <= CC_LIMIT ? realloc(list->items, next * sizeof(*more)) : NULL;
        if (!more)
            return cc_fail(err, "Cannot allocate the folder listing");
        list->items = more;
        list->capacity = next;
    }
    char *copy = strdup(name);
    if (!copy)
        return cc_fail(err, "Cannot retain a folder entry");
    list->items[list->count++] =
        (struct child){.name = copy,
                       .identity = {.id = (uint64_t)item->FileId.QuadPart,
                                    .volume = list->volume,
                                    .modified = item->LastWriteTime.QuadPart,
                                    .changed = item->ChangeTime.QuadPart},
                       .created = item->CreationTime.QuadPart,
                       .accessed = item->LastAccessTime.QuadPart,
                       .size = item->EndOfFile.QuadPart,
                       .attributes = item->FileAttributes};
    return 0;
}

static int children(HANDLE folder, DWORD volume, struct child **list, size_t *count,
                    struct cc_error *err)
{
    struct listing entries = {.volume = volume};
    int rc = cc_windows_names(folder, collect, &entries, err);
    *list = entries.items;
    *count = entries.count;
    if (!rc && *count > 1)
        qsort(*list, *count, sizeof(**list), order);
    return rc;
}

static bool time_ns(LONGLONG value, int64_t *out)
{
    const int64_t epoch = INT64_C(116444736000000000);
    if (!value) {
        *out = 0;
        return true;
    }
    if (value < epoch + INT64_MIN / 100 || value > epoch + INT64_MAX / 100) {
        return false;
    }
    *out = (value - epoch) * 100;
    return true;
}

static int metadata(const struct child *child, struct cc_entry *e, struct cc_error *err)
{
    static const char key[] = "windows.file_attributes";
    if (!time_ns(child->created, &e->btime_ns) || !time_ns(child->accessed, &e->atime_ns) ||
        !time_ns(child->identity.modified, &e->mtime_ns) ||
        !time_ns(child->identity.changed, &e->ctime_ns)) {
        return cc_fail(err, "Windows timestamp outside the catalog range at %s", e->path);
    }
    e->meta_flags = CC_META_LOCAL_OWNER;
    e->metadata_size = 8 + sizeof(key) - 1 + 4;
    e->metadata = malloc(e->metadata_size);
    if (!e->metadata) {
        return cc_fail(err, "Cannot store file attributes");
    }
    cc_put32(e->metadata, sizeof(key) - 1);
    cc_put32(e->metadata + 4, 4);
    memcpy(e->metadata + 8, key, sizeof(key) - 1);
    cc_put32(e->metadata + e->metadata_size - 4, child->attributes);
    return 0;
}

struct file_task {
    struct scan *scan;
    struct cc_sample header;
};

static void progress(void *context, uint64_t bytes)
{
    struct file_task *task = context;
    struct scan *s = task->scan;
    ULONGLONG now = GetTickCount64();
    if (now - s->reported >= 300) {
        const struct cc_info *m = &s->builder->info;
        s->reported = now;
        double seconds = (double)(now - s->started) / 1000;
        cc_progress("Scanning    %llu files    %llu bytes    %llu unverified    %.1fs\n",
                    (unsigned long long)m->files, (unsigned long long)(m->logical_bytes + bytes),
                    (unsigned long long)m->unverified, seconds);
        fflush(stderr);
    }
}

static void sample(void *context, const uint8_t *bytes, size_t count)
{
    struct file_task *task = context;
    cc_sample_input(&task->header, bytes, count);
}

static wchar_t *live_path(const struct scan *s, const char *relative)
{
    wchar_t *wide = cc_windows_path(relative);
    wchar_t *path = wide ? cc_windows_join(s->base, wide) : NULL;
    free(wide);
    return path;
}

static void hash_file(struct scan *s, const struct child *child, struct cc_entry *e, HANDLE h,
                      int fd)
{
    struct cc_key key = {0};
    struct cc_error problem = {0};
    struct file_task task = {.scan = s};
    uint8_t hint = 0;
    if (cc_hash_capture(fd, &key, &hint, progress, &task, sample, &problem)) {
        e->read_issue = CC_READ_DATA;
    } else if (key.size != e->key.size || !stable(h, &child->identity, &e->key.size)) {
        e->read_issue = CC_READ_CHANGED;
    } else {
        e->key = key;
        e->format_hint = hint;
        e->verified = true;
        cc_sample_finish(&task.header, e, hint);
    }
    free(task.header.bytes);
}

static int read_file(struct scan *s, const struct child *child, struct cc_entry *e, bool retry,
                     struct cc_error *err)
{
    wchar_t *path = live_path(s, e->path);
    if (!path || child->size < 0) {
        free(path);
        return cc_fail(err, "Invalid Windows path or length");
    }
    e->key.size = (uint64_t)child->size;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    DWORD code = GetLastError();
    free(path);
    if (h == INVALID_HANDLE_VALUE) {
        if (code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) {
            e->read_issue = CC_READ_BUSY;
        } else if (code == ERROR_ACCESS_DENIED) {
            e->read_issue = CC_READ_DENIED;
        } else if (code == ERROR_FILE_NOT_FOUND) {
            e->read_issue = CC_READ_MISSING;
        } else if (code == ERROR_NOT_READY || code == ERROR_DEVICE_NOT_CONNECTED ||
                   code == ERROR_BAD_NETPATH || code == ERROR_NETNAME_DELETED ||
                   code == ERROR_PATH_NOT_FOUND) {
            return cc_fail(err, "Source unavailable at %s (Windows error %lu)", e->path,
                           (unsigned long)code);
        } else {
            e->read_issue = CC_READ_OPEN;
        }
        return 0;
    }
    struct child current;
    if (retry) {
        FILE_BASIC_INFO basic;
        uint64_t length;
        current = *child;
        if (!identify(h, &current.identity, &length, false) || length > INT64_MAX ||
            current.identity.id != child->identity.id ||
            current.identity.volume != child->identity.volume ||
            !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic))) {
            CloseHandle(h);
            e->read_issue = CC_READ_CHANGED;
            return 0;
        }
        /* An enumeration timestamp can already be stale when the reader
         * arrives. Rebuild all observations under the second read handle.
         * Never promote a replacement or a newly encountered reparse point. */
        current.created = basic.CreationTime.QuadPart;
        current.accessed = basic.LastAccessTime.QuadPart;
        current.size = (LONGLONG)length;
        current.attributes = basic.FileAttributes;
        child = &current;
        e->mode = (current.attributes & FILE_ATTRIBUTE_READONLY) ? 0100444 : 0100644;
        e->key.size = length;
        e->read_issue = CC_READ_OK;
        free(e->metadata);
        e->metadata = NULL;
        e->metadata_size = 0;
        if (metadata(child, e, err)) {
            CloseHandle(h);
            return -1;
        }
    }
    if (!stable(h, &child->identity, &e->key.size)) {
        CloseHandle(h);
        e->read_issue = CC_READ_CHANGED;
        return 0;
    }
    if (s->previous && !retry) {
        struct cc_entry prior = {0};
        int found = cc_lookup(s->previous, e->path, &prior, err);
        if (found < 0) {
            CloseHandle(h);
            return -1;
        }
        bool reuse = !found && prior.kind == CC_FILE && prior.verified &&
                     !(prior.meta_flags & CC_META_INCOMPLETE) && prior.key.size == e->key.size &&
                     prior.mtime_ns == e->mtime_ns && prior.ctime_ns == e->ctime_ns &&
                     prior.btime_ns == e->btime_ns && prior.mode == e->mode &&
                     stable(h, &child->identity, &e->key.size);
        if (reuse) {
            cc_reuse_fields(&prior, e, -1);
            e->key = prior.key;
            e->format_hint = prior.format_hint;
            e->verified = true;
            ++s->reused;
        }
        cc_entry_clear(&prior);
        if (reuse) {
            CloseHandle(h);
            return 0;
        }
    }
    int fd = _open_osfhandle((intptr_t)h, _O_BINARY | _O_RDONLY | _O_NOINHERIT);
    if (fd < 0) {
        CloseHandle(h);
        return cc_fail(err, "Cannot allocate a file descriptor");
    }
    hash_file(s, child, e, h, fd);
    _close(fd);
    return 0;
}

/* Pin the exact relative name under a user-selected, matched root. Keep
 * each parent open without delete sharing through final publication. No
 * stored live path, short-name alias or reparse traversal is accepted. */
struct cc_win_retry {
    struct cc_entry entry;
    struct child current;
    int fd;
    size_t count;
    struct {
        HANDLE handle;
        struct identity identity;
    } parents[];
};

void cc_windows_retry_close(struct cc_win_retry *file)
{
    if (!file)
        return;
    if (file->fd >= 0)
        _close(file->fd);
    while (file->count)
        CloseHandle(file->parents[--file->count].handle);
    cc_entry_clear(&file->entry);
    free(file);
}

bool cc_windows_retry_stable(const struct cc_win_retry *file)
{
    for (size_t i = 0; i < file->count; ++i) {
        if (!stable(file->parents[i].handle, &file->parents[i].identity, NULL))
            return false;
    }
    return stable((HANDLE)_get_osfhandle(file->fd), &file->current.identity, &file->entry.key.size);
}

int cc_windows_retry_open(struct cc_win_retry **out, HANDLE root, const struct cc_entry *prior,
                          uint8_t digest[32], struct cc_error *err)
{
    struct identity base;
    if (!identify(root, &base, NULL, true))
        return cc_fail(err, "Cannot inspect the selected source");
    size_t depth = 0;
    for (const char *p = prior->path; *p; ++p)
        depth += *p == '/';
    struct cc_win_retry *file = calloc(1, sizeof(*file) + depth * sizeof(*file->parents));
    if (!file)
        return cc_fail(err, "Cannot reserve the retry path");
    *out = file;
    file->fd = -1;
    struct cc_entry *e = &file->entry;
    e->kind = CC_FILE;
    e->row = prior->row;
    e->path = strdup(prior->path);
    if (!e->path)
        return cc_fail(err, "Cannot copy the retry path");
    HANDLE parent = root;
    char *part = e->path;
    while (file->count < depth) {
        char *separator = strchr(part, '/');
        *separator = 0;
        HANDLE folder = cc_windows_child(parent, part, true, false);
        *separator = '/';
        if (folder == INVALID_HANDLE_VALUE)
            return cc_fail(err, "Cannot open the exact parent folder. Check access or refresh");
        size_t i = file->count++;
        file->parents[i].handle = folder;
        struct identity *id = &file->parents[i].identity;
        if (!identify(folder, id, NULL, true) || !id->id || id->volume != base.volume)
            return cc_fail(err, "Unsafe or changed parent folder. Review a full refresh");
        part = separator + 1;
        parent = folder;
    }
    HANDLE h = cc_windows_child(parent, part, false, false);
    if (h == INVALID_HANDLE_VALUE)
        return cc_fail(err, "Cannot open the exact file. Close writers and check access or refresh");
    file->fd = _open_osfhandle((intptr_t)h, _O_BINARY | _O_RDONLY | _O_NOINHERIT);
    if (file->fd < 0) {
        CloseHandle(h);
        return cc_fail(err, "Cannot allocate a retry descriptor");
    }
    struct child *current = &file->current;
    struct identity *id = &current->identity;
    FILE_BASIC_INFO basic;
    if (!identify(h, id, &e->key.size, false) || !id->id || id->volume != base.volume ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic)))
        return cc_fail(err, "Cannot verify a regular file on this volume");
    current->created = basic.CreationTime.QuadPart;
    current->accessed = basic.LastAccessTime.QuadPart;
    current->attributes = basic.FileAttributes;
    e->mode = (current->attributes & FILE_ATTRIBUTE_READONLY) ? 0100444 : 0100644;
    if (metadata(current, e, err))
        return -1;
    if (e->key.size != prior->key.size || !e->btime_ns || e->btime_ns != prior->btime_ns ||
        e->mtime_ns != prior->mtime_ns || !cc_windows_retry_stable(file))
        return cc_fail(err, "File size or timestamps changed. Review a full refresh");
    /* Bind confirmation to the exact observed object. Numbers here never
     * become persistent file identifiers in a catalog. */
    uint8_t evidence[88];
    if (cc_sha256(e->path, strlen(e->path), evidence))
        return cc_fail(err, "Cannot check the retry path");
    cc_put64(evidence + 32, base.id);
    cc_put64(evidence + 40, id->volume);
    cc_put64(evidence + 48, id->id);
    cc_put64(evidence + 56, e->key.size);
    cc_put64(evidence + 64, (uint64_t)current->created);
    cc_put64(evidence + 72, (uint64_t)id->modified);
    cc_put64(evidence + 80, (uint64_t)id->changed);
    return cc_sha256(evidence, sizeof(evidence), digest)
               ? cc_fail(err, "Cannot bind the selected file") : 0;
}

int cc_windows_retry_read(struct cc_win_retry *file, struct cc_builder *b, struct cc_catalog *prior,
                          uint64_t *retained, struct cc_error *err)
{
    struct cc_entry *e = &file->entry;
    struct scan s = {.builder = b, .started = GetTickCount64()};
    cc_progress("Reading the selected file (%llu bytes)...\n", (unsigned long long)e->key.size);
    hash_file(&s, &file->current, e, (HANDLE)_get_osfhandle(file->fd), file->fd);
    if (!e->verified)
        return cc_fail(err, "Retry failed. %s", cc_read_problem(e));
    for (uint32_t row = 0; row < prior->info.rows; ++row) {
        if (!(row % 65536))
            cc_progress("Rebuilding catalog    %u of %llu entries\n", row,
                        (unsigned long long)prior->info.rows);
        uint32_t parent;
        struct cc_entry old = {0};
        if (cc_read_entry(prior, row, &old, &parent, err))
            return -1;
        int rc = row == e->row ? cc_builder_push(b, e, parent, old.path, err)
                               : cc_retain_row(b, &old, parent, err);
        if (row != e->row && old.kind == CC_FILE && old.verified)
            ++*retained;
        cc_entry_clear(&old);
        if (rc)
            return -1;
    }
    return b->info.unverified + 1 == prior->info.unverified
               ? 0 : cc_fail(err, "Retry did not resolve exactly one file");
}

static int enqueue(struct scan *s, const struct identity *id, const char *path, uint32_t row,
                   struct cc_error *err)
{
    struct directory *d = calloc(1, sizeof(*d));
    if (!d || !(d->relative = strdup(path))) {
        free(d);
        return cc_fail(err, "Cannot queue the next directory");
    }
    d->row = row;
    d->expected = *id;
    if (s->tail) {
        s->tail->next = d;
    } else {
        s->head = d;
    }
    s->tail = d;
    return 0;
}

/* NTFS can cache an older child folder timestamp in its parent's name
 * index. Confirm the enumerated volume and file number, then take all
 * timestamps from the directory itself. A subsequent visit must match
 * this handle observation both before and after the listing. */
static int observe_directory(struct scan *s, struct child *child, const char *relative,
                             struct cc_error *err)
{
    wchar_t *path = live_path(s, relative);
    HANDLE h = path ? cc_windows_directory(path) : INVALID_HANDLE_VALUE;
    DWORD code = GetLastError();
    free(path);
    if (h == INVALID_HANDLE_VALUE)
        return cc_fail(err, "Cannot open folder %s (Windows error %lu)", relative,
                       (unsigned long)code);
    struct identity id;
    FILE_BASIC_INFO basic;
    int rc = 0;
    if (!identify(h, &id, NULL, true) ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic))) {
        rc = cc_fail(err, "Cannot read folder metadata at %s", relative);
    } else if (id.id != child->identity.id || id.volume != child->identity.volume) {
        rc = cc_fail(err, "Folder volume or file number changed at %s", relative);
    } else if (id.modified != basic.LastWriteTime.QuadPart || id.changed != basic.ChangeTime.QuadPart) {
        rc = cc_fail(err, "Folder changed while reading metadata at %s", relative);
    } else {
        child->identity = id;
        child->attributes = basic.FileAttributes;
        child->accessed = basic.LastAccessTime.QuadPart;
        child->created = basic.CreationTime.QuadPart;
    }
    CloseHandle(h);
    return rc;
}

static int observe(struct scan *s, struct child *child, struct cc_error *err)
{
    struct cc_entry e = {.path = cc_join(s->head->relative, child->name)};
    if (!e.path) {
        return cc_fail(err, "Cannot allocate relative path");
    }
    if (cc_omitted(&s->builder->info, e.path)) {
        cc_entry_clear(&e);
        return 0;
    }
    DWORD attributes = child->attributes;
    bool folder = (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
                  !(attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE));
    int rc = folder ? observe_directory(s, child, e.path, err) : 0;
    if (!rc)
        rc = metadata(child, &e, err);
    if (!rc && (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))) {
        e.kind = CC_SPECIAL;
    } else if (!rc && (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        e.kind = CC_DIR;
        e.mode = 0040755;
        rc = enqueue(s, &child->identity, e.path, (uint32_t)s->builder->info.rows, err);
    } else if (!rc) {
        e.kind = CC_FILE;
        e.mode = (attributes & FILE_ATTRIBUTE_READONLY) ? 0100444 : 0100644;
        rc = read_file(s, child, &e, false, err);
        if (!rc && !cc_cancelled && e.read_issue == CC_READ_CHANGED) {
            cc_progress("File changed during observation. Checking again...\n");
            rc = read_file(s, child, &e, true, err);
        }
    }
    if (!rc) {
        rc = cc_builder_push(s->builder, &e, s->head->row, child->name, err);
    }
    cc_entry_clear(&e);
    progress(&(struct file_task){.scan = s}, 0);
    return rc;
}

static int visit(struct scan *s, HANDLE folder, struct cc_error *err)
{
    if (folder == INVALID_HANDLE_VALUE || !stable(folder, &s->head->expected, NULL)) {
        return cc_fail(err, "Cannot confirm folder identity at %s", s->head->relative);
    }
    struct child *list = NULL;
    size_t count = 0;
    int rc = children(folder, s->head->expected.volume, &list, &count, err);
    for (size_t i = 0; i < count; ++i) {
        if (!rc) {
            if (i && !strcmp(list[i].name, list[i - 1].name)) {
                rc = cc_fail(err, "Directory changed during listing");
            } else {
                rc = observe(s, &list[i], err);
            }
        }
        if (i) {
            free(list[i - 1].name);
        }
    }
    if (count) {
        free(list[count - 1].name);
    }
    free(list);
    if (!rc && !stable(folder, &s->head->expected, NULL)) {
        return cc_fail(err, "Directory changed during listing at %s", s->head->relative);
    }
    return rc;
}

int cc_windows_inventory(struct cc_builder *b, HANDLE root, const wchar_t *base,
                         struct cc_catalog *previous, uint64_t *reused, struct cc_error *err)
{
    struct scan s = {.builder = b, .base = base, .previous = previous, .started = GetTickCount64()};
    struct identity id;
    if (!identify(root, &id, NULL, true)) {
        return cc_fail(err, "Cannot establish source identity");
    }
    int rc = enqueue(&s, &id, "", CC_ROW_NONE, err);
    while (s.head) {
        struct directory *d = s.head;
        if (!rc) {
            bool first = d->row == CC_ROW_NONE;
            wchar_t *path = first ? NULL : live_path(&s, d->relative);
            HANDLE folder = first ? root : path ? cc_windows_directory(path) : INVALID_HANDLE_VALUE;
            rc = visit(&s, folder, err);
            if (!first && folder != INVALID_HANDLE_VALUE) {
                CloseHandle(folder);
            }
            free(path);
        }
        s.head = d->next;
        free(d->relative);
        free(d);
    }
    *reused = s.reused;
    return rc;
}

/* Preview one explicitly expanded branch without opening any child file.
 * Open each requested directory component with reparse traversal disabled. */
int cc_windows_scope(const char *root, const char *relative, const char *offset,
                     struct cc_error *err)
{
    uint64_t first;
    bool top = !strcmp(relative, ".");
    if ((!top && (!cc_valid_path(relative) || strpbrk(relative, "\\:"))) ||
        cc_reader_decimal(offset, &first)) {
        return cc_fail(err, "Choose an ordinary source folder");
    }
    wchar_t *base = cc_windows_path(root);
    HANDLE folder = base ? cc_windows_directory(base) : INVALID_HANDLE_VALUE;
    wchar_t *remaining = top ? NULL : cc_windows_path(relative);
    int rc = -1;
    struct child *list = NULL;
    size_t count = 0;
    if (folder == INVALID_HANDLE_VALUE || (!top && !remaining)) {
        cc_fail(err, "Cannot open the selected source root");
        goto done;
    }
    for (wchar_t *part = remaining; part && *part;) {
        wchar_t *next = wcschr(part, L'/');
        if (next) {
            *next++ = 0;
        }
        wchar_t *path = cc_windows_join(base, part);
        HANDLE child = path ? cc_windows_directory(path) : INVALID_HANDLE_VALUE;
        free(base);
        base = path;
        CloseHandle(folder);
        folder = child;
        if (folder == INVALID_HANDLE_VALUE) {
            cc_fail(err, "Cannot expand the directory without following a reparse point");
            goto done;
        }
        part = next;
    }
    struct identity id;
    if (!identify(folder, &id, NULL, true) || children(folder, id.volume, &list, &count, err) ||
        !stable(folder, &id, NULL) || first > count) {
        cc_fail(err, "The folder changed or could not be fully enumerated");
        goto done;
    }
    uint64_t end = count - first > 128 ? first + 128 : count;
    for (uint64_t i = first; i < end; i++) {
        DWORD flags = list[i].attributes;
        const char *kind = flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)
                               ? "special"
                           : flags & FILE_ATTRIBUTE_DIRECTORY ? "folder"
                                                              : "file";
        printf("%s\t", kind);
        cc_reader_escape(list[i].name);
        printf("\t%s\n", flags & FILE_ATTRIBUTE_HIDDEN ? "hidden" : "visible");
    }
    if (end < count) {
        printf("next\t%llu\n", (unsigned long long)end);
    }
    rc = 0;
done:
    for (size_t i = 0; i < count; ++i) {
        free(list[i].name);
    }
    free(list);
    free(base);
    free(remaining);
    if (folder != INVALID_HANDLE_VALUE) {
        CloseHandle(folder);
    }
    return rc;
}
