#include "reader.h"
#include "ccurate/embedded.h"
#include "ccurate/project.h"
#include "scan.h"
#include "write.h"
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

static bool separate(HANDLE root, HANDLE parent)
{
    wchar_t *source = cc_win_resolved(root, VOLUME_NAME_NT), *target = cc_win_resolved(parent, VOLUME_NAME_NT);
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
    wchar_t *now = cc_win_resolved(directory, VOLUME_NAME_DOS);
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
        return cc_fail(err, "Cannot allocate the output path");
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
        return cc_fail(err, "Cannot publish the file. Use an unused name (Windows error %lu)",
                       (unsigned long)code);
    }
    return FlushFileBuffers(h) ? 0 : cc_fail(err, "Published file needs a durability check");
}

/* A successor is a separate verified publication. Keep the prior file
 * pinned through the rename, without changing any linked project's path
 * or silently choosing a replacement for an approved observation. */
struct request {
    const char *target, *input, *label, *note, *ticket;
    const char *const *exclude;
    size_t count;
    struct cc_catalog *prior;
    const struct cc_entry *retry;
    struct cc_win_retry *pinned;
    bool review, incremental;
    uint64_t reused;
};

/* The optional host volume GUID and root birth time are binding hints,
 * never a source UUID. No hardware ID or directory number is persisted. */
static void root_hint(HANDLE root, const FILE_BASIC_INFO *basic, uint8_t *hint)
{
    memcpy(hint, "WIN1", 4);
    cc_put64(hint + 4, (uint64_t)basic->CreationTime.QuadPart);
    wchar_t *path = cc_win_resolved(root, VOLUME_NAME_GUID);
    if (path && !wcsncmp(path, L"\\\\?\\Volume{", 11) && wcslen(path) >= 48 && path[47] == L'}' &&
        wcsspn(path + 11, L"0123456789abcdefABCDEF-") == 36) {
        for (size_t i = 0; i < 36; ++i) {
            hint[12 + i] = (uint8_t)path[11 + i];
        }
    }
    free(path);
}

/* Several sibling directories can have exactly the same creation time.
 * Permit an identified volume to change drive letter, never the spelling
 * of the selected root on that volume. */
static bool same_root(const char *saved, const char *selected)
{
    if (!selected)
        return false;
    if (!strncmp(saved, "\\\\?\\", 4))
        saved += 4;
    if (!strncmp(selected, "\\\\?\\", 4))
        selected += 4;
    return *saved && *selected && saved[1] == ':' && selected[1] == ':' &&
           saved[2] == '\\' && !strcmp(saved + 2, selected + 2);
}

int cc_windows_match_source(struct cc_catalog *catalog, HANDLE root, HANDLE target,
                            struct cc_error *err)
{
    FILE_BASIC_INFO basic;
    uint8_t saved[CC_WIN_BINDING_BYTES], hint[CC_WIN_BINDING_BYTES] = {0};
    if (!separate(root, target) || !separate(target, root))
        return cc_fail(err, "Keep source and destination trees separate");
    if (!GetFileInformationByHandleEx(root, FileBasicInfo, &basic, sizeof(basic)) ||
        cc_read_at(catalog->fd, saved, sizeof(saved), CC_WIN_BINDING, err))
        return cc_fail(err, "Cannot verify the mounted source");
    root_hint(root, &basic, hint);
    wchar_t *base = cc_win_resolved(root, VOLUME_NAME_DOS);
    char *current = base ? cc_windows_utf8(base) : NULL;
    bool match = same_root(catalog->info.root, current);
    free(current);
    free(base);
    if (!match || !saved[12] || !cc_get64(saved + 4) || memcmp(hint, saved, sizeof(saved)))
        return cc_fail(err, "Check the Windows volume, source folder path and creation time");
    return 0;
}

/* Never open a saved root just to compare it. Check the stored drive
 * path in both directions. The volume hint also catches a changed drive
 * letter when the volume is present but the source was marked offline. */
int cc_windows_offline_target(struct cc_catalog *catalog, HANDLE target, struct cc_error *err)
{
    const char *name = catalog->info.root;
    if (*name == '/')
        return 0;
    uint8_t saved[CC_WIN_BINDING_BYTES];
    if (cc_read_at(catalog->fd, saved, sizeof(saved), CC_WIN_BINDING, err))
        return -1;
    wchar_t *source = cc_windows_path(name);
    wchar_t *dest = cc_win_resolved(target, VOLUME_NAME_DOS);
    const wchar_t *a = source && !wcsncmp(source, L"\\\\?\\", 4) ? source + 4 : source;
    const wchar_t *b = dest && !wcsncmp(dest, L"\\\\?\\", 4) ? dest + 4 : dest;
    bool overlap = cc_win_overlaps(a, b);
    if (!overlap && saved[12] && a[0] && a[1] == L':' && b[0] && b[1] == L':') {
        uint8_t hint[CC_WIN_BINDING_BYTES] = {0};
        FILE_BASIC_INFO basic = {0};
        root_hint(target, &basic, hint);
        if (!memcmp(saved + 12, hint + 12, 36))
            overlap = cc_win_overlaps(a + 2, b + 2);
    }
    free(source);
    free(dest);
    return overlap ? cc_fail(err, "Keep the archive separate from every recorded source") : 0;
}

/* An offline availability hint only. The actual operation checks the
 * supplied root and both publication and review tokens again. */
int cc_windows_refresh_mode(struct cc_catalog *catalog, struct cc_error *err)
{
    uint8_t hint[CC_WIN_BINDING_BYTES];
    if (cc_read_at(catalog->fd, hint, sizeof(hint), CC_WIN_BINDING, err))
        return -1;
    if (memcmp(hint, "WIN1", 4) || !cc_get64(hint + 4))
        return 0;
    return hint[12] ? 2 : 1;
}

static int refresh_review(struct request *request, HANDLE root, const struct cc_info *next,
                          const FILE_BASIC_INFO *basic, const wchar_t *destination,
                          const uint8_t *hint, struct cc_error *err)
{
    struct cc_catalog *prior = request->prior;
    uint8_t saved[CC_WIN_BINDING_BYTES];
    if (cc_read_at(prior->fd, saved, sizeof(saved), CC_WIN_BINDING, err)) {
        return -1;
    }
    if (memcmp(saved, hint, 4) || !cc_get64(saved + 4) || memcmp(saved + 4, hint + 4, 8)) {
        return cc_fail(err, "Root creation time missing or changed. Check the original source");
    }
    bool volume = saved[12] && hint[12];
    if ((volume && (memcmp(saved + 12, hint + 12, 36) ||
                    !same_root(prior->info.root, next->root))) ||
        (!volume && strcmp(prior->info.root, next->root))) {
        return cc_fail(err, "The selected root conflicts with this catalog");
    }
    if (!volume && (request->incremental || request->retry)) {
        return cc_fail(err,
                       "Volume evidence unavailable. Review a full rehash at the original root");
    }
    /* Bind the review to the checked header, exact chosen paths, observed
     * root state and requested hashing policy. The archive stays unrelated. */
    BY_HANDLE_FILE_INFORMATION identity;
    if (!GetFileInformationByHandle(root, &identity))
        return cc_fail(err, "Cannot confirm the selected source directory");
    uint8_t evidence[32 * 4 + CC_WIN_BINDING_BYTES + 29], digest[32];
    size_t length = sizeof(evidence) - 32;
    uint8_t header[CC_PAGE];
    if (cc_read_at(prior->fd, header, sizeof(header), 0, err) ||
        cc_sha256(header, sizeof(header), evidence) ||
        cc_sha256(next->root, strlen(next->root), evidence + 32) ||
        cc_sha256(destination, wcslen(destination) * sizeof(*destination), evidence + 64)) {
        return cc_fail(err, "Unable to bind the catalog review");
    }
    memcpy(evidence + 96, hint, CC_WIN_BINDING_BYTES);
    uint8_t *state = evidence + 96 + CC_WIN_BINDING_BYTES;
    cc_put64(state, (uint64_t)basic->ChangeTime.QuadPart);
    cc_put64(state + 8, (uint64_t)basic->LastWriteTime.QuadPart);
    cc_put32(state + 16, identity.dwVolumeSerialNumber);
    cc_put32(state + 20, identity.nFileIndexLow);
    cc_put32(state + 24, identity.nFileIndexHigh);
    state[28] = request->retry ? 2 : request->incremental;
    if (request->retry) {
        if (cc_windows_retry_open(&request->pinned, root, request->retry, state + 29, err))
            return -1;
        length += 32;
    }
    if (cc_sha256(evidence, length, digest)) {
        return cc_fail(err, "Cannot check the refresh review");
    }
    char token[65];
    cc_hex(digest, sizeof(digest), token);
    if (!request->review) {
        return request->ticket && !strcmp(token, request->ticket)
                   ? 0
                   : cc_fail(err, "The source or refresh request changed. Review it again");
    }
    cc_reader_field("Source", prior->info.uuid);
    cc_reader_field("Label", prior->info.label);
    cc_reader_field("Comment", prior->info.note);
    cc_reader_field("Prior root", prior->info.root);
    cc_reader_field("Selected root", next->root);
    cc_reader_field("Binding",
                    volume ? "Volume, path and creation time match" : "Path and creation time match");
    if (request->retry) {
        cc_reader_field("Operation", "Retry one unverified file");
        cc_reader_field("File", request->retry->path);
        cc_reader_field("Last issue", cc_read_problem(request->retry));
        printf("File bytes\t%llu\n", (unsigned long long)request->retry->key.size);
        cc_reader_field("Retained", "Other entries and the full scan date stay unchanged. "
                                    "Other files will not be checked");
    } else {
        cc_reader_field("Operation", request->incremental ? "Reuse stable verified observations"
                                                         : "Rehash every regular file");
    }
    cc_reader_field("New catalog", request->target);
    cc_reader_field(request->retry ? "Saved scope" : "Scope",
                    next->n_exclude ? "Keep the following exclusions" : "Whole root");
    for (size_t i = 0; i < next->n_exclude; ++i) {
        cc_reader_field("Exclude", next->exclude[i]);
    }
    cc_reader_field("review", token);
    return 0;
}

static int write_catalog(struct cc_builder *b, HANDLE root, HANDLE parent, const wchar_t *base,
                         const wchar_t *destination, struct request *request, struct cc_error *err)
{
    uint8_t header[CC_PAGE] = {0};
    FILE_BASIC_INFO before, after;
    if (!GetFileInformationByHandleEx(root, FileBasicInfo, &before, sizeof(before))) {
        return cc_fail(err, "Cannot inspect the source root");
    }
    root_hint(root, &before, header + CC_WIN_BINDING);
    if (request->prior) {
        memcpy(b->info.uuid, request->prior->info.uuid, sizeof(b->info.uuid));
        int rc = refresh_review(request, root, &b->info, &before, destination,
                                header + CC_WIN_BINDING, err);
        if (rc || request->review) {
            return rc;
        }
    } else if (cc_uuid(b->info.uuid, err)) {
        return -1;
    }
    b->info.scanned = request->retry ? request->prior->info.scanned : time(NULL);
    if (cc_uuid(b->info.token, err)) {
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
    struct cc_catalog *reuse = request->incremental ? request->prior : NULL;
    if (cc_catalog_start(b, header, err))
        return -1;
    int rc = request->retry ? cc_windows_retry_read(request->pinned, b, request->prior,
                                                    &request->reused, err)
                            : cc_windows_inventory(b, root, base, reuse, &request->reused, err);
    if (rc || cc_catalog_finish(b, header, NULL, err)) {
        return -1;
    }
    if (request->prior && request->prior->info.files && !b->info.files) {
        return cc_fail(err, "The root appears empty. Check the mount and scan again");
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
    if (request->pinned && !cc_windows_retry_stable(request->pinned))
        return cc_fail(err, "The selected file or a parent folder changed. Review it again");
    return publish(b->dest, destination, err);
}

static int create_catalog(struct request *request, struct cc_error *err)
{
    int rc = -1;
    struct cc_builder b = {0};
    wchar_t *input = cc_windows_path(request->input), *output = cc_windows_path(request->target);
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
    if (request->retry && root == INVALID_HANDLE_VALUE) {
        cc_fail(err, "Source unavailable. Reconnect it and select the original folder");
        goto done;
    }
    folder = cc_windows_directory(full);
    if (root != INVALID_HANDLE_VALUE && folder != INVALID_HANDLE_VALUE && separate(root, folder)) {
        base = cc_win_resolved(root, VOLUME_NAME_DOS);
        parent = cc_win_resolved(folder, VOLUME_NAME_DOS);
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
    if (request->prior && !separate(root, (HANDLE)_get_osfhandle(request->prior->fd))) {
        cc_fail(err, "Move the existing catalog outside the source before refreshing");
        goto done;
    }
    b.info.label = request->label;
    b.info.note = request->note;
    b.info.n_exclude = request->count;
    b.info.exclude = request->exclude;
    if (request->prior) {
        /* Preparing the retained index also verifies the pinned catalog. */
        if (!request->review)
            cc_progress("Checking the original catalog...\n");
        if (request->retry && !request->review ? cc_retain_begin(&b, request->prior, err)
                                               : cc_catalog_verify(request->prior, err))
            goto done;
    }
    rc = write_catalog(&b, root, folder, base, destination, request, err);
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
    cc_windows_retry_close(request->pinned);
    free(b.sort.positions);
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
    if (!rc && !request->review) {
        printf("scan\t%llu\t%llu\t%llu\t%llu\n", (unsigned long long)b.info.files,
               (unsigned long long)b.info.logical_bytes, (unsigned long long)b.info.unverified,
               (unsigned long long)request->reused);
    }
    return rc;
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
    struct request request = {.target = args[0],
                              .input = args[1],
                              .label = args[2],
                              .note = args[3],
                              .count = (size_t)n - 5,
                              .exclude = (const char *const *)(args + 5)};
    return create_catalog(&request, err);
}

int cc_windows_refresh(struct cc_catalog *catalog, bool review, int n, char **args,
                       struct cc_error *err)
{
    bool retry = n > 2 && !strcmp(args[2], "--retry");
    if (n != (review ? 3 : 4) + retry ||
        (!retry && strcmp(args[2], "--incremental") && strcmp(args[2], "--rehash"))) {
        return cc_fail(err, "Choose a root, unused catalog, hashing policy and review token");
    }
    const struct cc_info *prior = &catalog->info;
    for (size_t i = 0; i < prior->n_exclude; ++i) {
        if (strpbrk(prior->exclude[i], "\\:")) {
            return cc_fail(err, "The saved exclusions cannot be applied to a Windows source");
        }
    }
    struct request request = {.target = args[1],
                              .input = args[0],
                              .label = prior->label,
                              .note = prior->note,
                              .count = prior->n_exclude,
                              .exclude = prior->exclude,
                              .review = review,
                              .prior = catalog,
                              .ticket = review ? NULL : args[n - 1],
                              .incremental = !strcmp(args[2], "--incremental")};
    struct cc_entry entry = {0};
    if (retry) {
        if (cc_reader_path(args[3], err))
            return -1;
        int found = cc_lookup(catalog, args[3], &entry, err);
        if (found < 0)
            return -1;
        if (found || entry.kind != CC_FILE || entry.verified || strpbrk(entry.path, "\\:") ||
            cc_omitted(prior, entry.path)) {
            cc_entry_clear(&entry);
            return cc_fail(err, "Select an unverified regular file in this catalog");
        }
        request.retry = &entry;
    }
    int rc = create_catalog(&request, err);
    cc_entry_clear(&entry);
    return rc;
}

/* Encode native paths like /C:/Catalogs/data.cci. UNC names retain their
 * leading double slash. Live source bindings remain empty. */
char *cc_windows_link(struct cc_catalog *catalog)
{
    wchar_t *path = cc_win_resolved((HANDLE)_get_osfhandle(catalog->fd), VOLUME_NAME_DOS);
    if (!path)
        return NULL;
    wchar_t *name = path;
    if (!wcsncmp(name, L"\\\\?\\UNC\\", 8)) {
        name += 6;
        *name = L'/';
    } else if (!wcsncmp(name, L"\\\\?\\", 4)) {
        name += 3;
    }
    for (wchar_t *c = name; *c; ++c) {
        if (*c == L'\\')
            *c = L'/';
    }
    char *result = *name == L'/' ? cc_windows_utf8(name) : NULL;
    free(path);
    return result;
}

/* Source roots are offline data. Check their recorded names without
 * traversing a source or attempting to reconnect a recorded share. */
static bool under_source(const wchar_t *target, const char *root)
{
    if (strncmp(root, "\\\\?\\", 4))
        return false;
    wchar_t *base = cc_windows_path(root);
    if (!base)
        return true;
    int n = (int)wcslen(base);
    while (n && base[n - 1] == L'\\')
        --n;
    bool match = wcslen(target) >= (size_t)n &&
                 CompareStringOrdinal(target, n, base, n, TRUE) == CSTR_EQUAL &&
                 (!target[n] || target[n] == L'\\');
    free(base);
    return match;
}

static int save_project(struct cc_project *p, const char *path, HANDLE archive,
                        const HANDLE *sources, bool preview, struct cc_error *err)
{
    wchar_t *input = cc_windows_path(path), *full = calloc(32768, sizeof(*full)), *leaf = NULL;
    DWORD length = input && full ? GetFullPathNameW(input, 32768, full, &leaf) : 0;
    free(input);
    if (!length || length >= 32768 || !leaf || !*leaf || wcspbrk(leaf, L":*?\"<>|") ||
        wcschr(L". ", leaf[wcslen(leaf) - 1])) {
        free(full);
        return cc_fail(err, "Choose an ordinary project filename");
    }
    wchar_t *name = _wcsdup(leaf);
    *leaf = 0;
    if (leaf > full + 3 && leaf[-1] == L'\\')
        leaf[-1] = 0;
    char *absolute = archive ? cc_windows_utf8(full) : NULL;
    HANDLE parent = archive ? cc_win_output_root(absolute, err) : cc_windows_directory(full);
    free(absolute);
    free(full);
    wchar_t *base = parent != INVALID_HANDLE_VALUE ? cc_win_resolved(parent, VOLUME_NAME_DOS) : NULL;
    wchar_t *target = name && base ? cc_windows_join(base, name) : NULL;
    free(name);
    int rc = 0;
    if (!target || GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES ||
        GetLastError() != ERROR_FILE_NOT_FOUND)
        rc = cc_fail(err, "Choose an unused project path in an available folder");
    if (!rc && archive && !separate(archive, parent))
        rc = cc_fail(err, "Keep the bound project outside the archive");
    for (size_t i = 0; !rc && i < p->count; ++i) {
        if (under_source(target, p->sources[i].info->root) ||
            (sources && sources[i] && !separate(sources[i], parent)))
            rc = cc_fail(err, "Keep the new project outside every recorded source root");
    }
    if (!rc && !preview) {
        struct cc_builder scratch = {.scratch_dir = base};
        FILE *file = cc_catalog_scratch(&scratch);
        if (!file) {
            rc = cc_fail(err, "Cannot create a private project file");
        } else {
            rc = cc_draft_image(p, file, err);
            if (!rc && !still_resolved(parent, base))
                rc = cc_fail(err, "The project folder moved. Choose it again");
            if (!rc)
                rc = publish(file, target, err);
            if (fclose(file) && !rc)
                rc = cc_fail(err, "Project published. Check durability before proceeding");
        }
    }
    if (parent != INVALID_HANDLE_VALUE)
        CloseHandle(parent);
    free(base);
    free(target);
    return rc;
}

int cc_windows_save_draft(struct cc_project *p, const char *path, bool preview,
                          struct cc_error *err)
{
    return save_project(p, path, NULL, NULL, preview, err);
}

int cc_windows_save_bound(struct cc_project *p, const char *path, HANDLE archive,
                          const HANDLE *sources, bool preview, struct cc_error *err)
{
    return save_project(p, path, archive, sources, preview, err);
}
