#ifdef _WIN32
/* One explicit invocation owns the reviewed project and the destination
 * ledger. No path from a decoded catalog is ever used as a mounted root. */
#include "execution.h"
#include "reader.h"
#include "scan.h"
#include "write.h"
#include "../project/approval.h"
#include "../project/portable.h"
#include <io.h>
#include <openssl/evp.h>
#include <winternl.h>
#include <time.h>

struct run_copy {
    struct cc_project project;
    struct cc_book archive;
    struct cc_placement *items;
    HANDLE target, control, *sources;
    size_t *ids;
    uint64_t bytes, waiting, done;
    uint8_t *exists;
    size_t source_count;
};

static void release(struct run_copy *run)
{
    if (run->archive.db >= 0)
        _close(run->archive.db);
    if (run->control && run->control != INVALID_HANDLE_VALUE)
        CloseHandle(run->control);
    if (run->target && run->target != INVALID_HANDLE_VALUE)
        CloseHandle(run->target);
    cc_release_ledger(&run->archive);
    for (size_t i = 0; run->sources && i < run->source_count; ++i)
        if (run->sources[i] && run->sources[i] != INVALID_HANDLE_VALUE)
            CloseHandle(run->sources[i]);
    for (size_t i = 0; run->items && i < run->project.n; ++i)
        free(run->items[i].origins);
    free(run->items);
    free(run->sources);
    free(run->ids);
    free(run->exists);
    cc_project_release(&run->project);
}

/* Both ancestors and the ledger are held without delete sharing. A write
 * lease denies all other handles and rejects links or reparse points. */
int cc_book_check(const struct cc_book *book, struct cc_error *err)
{
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE db = (HANDLE)_get_osfhandle(book->db);
    if (db == INVALID_HANDLE_VALUE || GetFileType(db) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(db, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY |
                                  FILE_ATTRIBUTE_DEVICE)))
        return cc_fail(err, "Destination ledger is unavailable or has unsafe links");
    return 0;
}

static HANDLE ledger_member(HANDLE parent, wchar_t *name, bool directory, bool create,
                            bool writing)
{
    USHORT bytes = (USHORT)(wcslen(name) * sizeof(*name));
    UNICODE_STRING leaf = {bytes, bytes, name};
    OBJECT_ATTRIBUTES object;
    InitializeObjectAttributes(&object, &leaf, 0, parent, NULL);
    IO_STATUS_BLOCK result;
    ACCESS_MASK access = SYNCHRONIZE | FILE_READ_ATTRIBUTES |
                         (directory ? FILE_TRAVERSE : FILE_READ_DATA);
    if (writing && !directory)
        access |= FILE_WRITE_DATA;
    if (create && !directory && wcscmp(name, L"archive.ccr"))
        access |= DELETE;
    ULONG options = FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT |
                    (directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE);
    HANDLE file;
    if (NtCreateFile(&file, access, &object, &result, NULL, FILE_ATTRIBUTE_NORMAL,
                     directory ? FILE_SHARE_READ | FILE_SHARE_WRITE : writing ? 0 : FILE_SHARE_READ,
                     create ? FILE_CREATE : FILE_OPEN, options, NULL, 0) < 0)
        return INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) ||
        !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory) {
        CloseHandle(file);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

static int ledger(struct run_copy *run, bool create, bool writing, struct cc_error *err)
{
    struct cc_book *b = &run->archive;
    run->control = ledger_member(run->target, L".ccurate", true, create, writing);
    if (run->control == INVALID_HANDLE_VALUE)
        return cc_fail(err, "Cannot open the exclusive archive control folder");
    HANDLE handle = ledger_member(run->control, L"archive.ccr", false, create, writing);
    if (handle == INVALID_HANDLE_VALUE)
        return cc_fail(err, "Check the archive database and close other writers");
    b->db = _open_osfhandle((intptr_t)handle, _O_BINARY | (writing ? _O_RDWR : _O_RDONLY));
    if (b->db < 0) {
        CloseHandle(handle);
        return cc_fail(err, "Cannot attach the ledger handle");
    }
    if (cc_book_check(b, err))
        return -1;
    if (create)
        return cc_windows_initialize(b, err);
    uint64_t bytes;
    if (cc_windows_size(b->db, &bytes, err) || cc_read_ledger(b, bytes, err))
        return -1;
    if (*run->project.archive && strcmp(run->project.archive, b->uuid))
        return cc_fail(err, "The project is bound to another archive");
    return 0;
}

static int links(struct run_copy *run, int n, char **args, struct cc_error *err)
{
    struct cc_project *p = &run->project;
    if (n % 4 || (size_t)n / 4 != p->count)
        return cc_fail(err, "Choose every linked catalog and a mounted root or - for offline");
    run->source_count = p->count;
    run->sources = calloc(p->count, sizeof(*run->sources));
    if (!run->sources)
        return cc_fail(err, "Cannot allocate source list");
    for (int i = 0; i < n; i += 4) {
        char *active = NULL;
        size_t count = p->count;
        if (strcmp(args[i], "--source") ||
            cc_reviewed_catalog(p, args[i + 1], args[i + 2], &active, err))
            return cc_fail(err, "Select a verified catalog from this project for each source");
        if (p->count != count) {
            /* The rejected addition is owned by the project, not the handle array. */
            return cc_fail(err, "Catalog is outside the approved project");
        }
        size_t at = 0;
        while (at < p->count && strcmp(p->sources[at].uuid, active))
            ++at;
        if (at == p->count)
            return cc_fail(err, "Missing source identity");
        struct cc_source *s = p->sources + at;
        if (!strcmp(args[i + 3], "-")) {
            if (cc_windows_offline_target(s->catalog, run->target, err))
                return -1;
            continue;
        }
        HANDLE root = cc_win_output_root(args[i + 3], err);
        run->sources[at] = root;
        if (root == INVALID_HANDLE_VALUE || cc_windows_match_source(s->catalog, root, run->target, err))
            return -1;
        s->online = true;
    }
    return 0;
}

static int inspect_plan(struct run_copy *run, struct cc_error *err)
{
    struct cc_project *p = &run->project;
    struct cc_book *b = &run->archive;
    run->items = calloc(p->n, sizeof(*run->items));
    run->ids = calloc(p->n, sizeof(*run->ids));
    run->exists = calloc(p->n, 1);
    if (b->count > SIZE_MAX - p->n)
        return cc_fail(err, "Too many archive placements");
    const struct cc_placement **sorted = calloc(p->n + b->count, sizeof(*sorted));
    int rc = -1;
    size_t reuse = 0;
    if (!run->items || !run->ids || !run->exists || !sorted) {
        cc_fail(err, "Insufficient memory for the copy review");
        goto done;
    }
    for (size_t i = 0; i < p->n; ++i) {
        struct cc_selection *a = p->items + i;
        struct cc_placement *item = run->items + i;
        sorted[i] = item;
        item->origins = calloc(a->n_facts ? a->n_facts : 1, sizeof(*item->origins));
        if (!item->origins || cc_materialize(p, a, item, true, err) ||
            !cc_valid_placement(item) || !_stricmp(item->dest, CC_CONTROL) ||
            !_strnicmp(item->dest, CC_CONTROL "/", sizeof(CC_CONTROL))) {
            cc_fail(err, "Unsupported or reserved output. Review the plan before copying");
            goto done;
        }
        run->ids[i] = SIZE_MAX;
    }
    /* A prior relocation can leave a completed payload outside the new
     * plan. Validate both sets together before appending any intent. */
    qsort(sorted, p->n, sizeof(*sorted), cc_placement_order);
    size_t total = p->n;
    for (size_t i = 0; i < b->count; ++i) {
        const struct cc_operation *op = b->ops + i;
        const struct cc_placement *prior = &op->item;
        const struct cc_placement **hit =
            bsearch(&prior, sorted, p->n, sizeof(*sorted), cc_placement_order);
        if (!hit) {
            if (op->state != CC_COMPLETE) {
                cc_fail(err, "Reconcile the unfinished output %s first", prior->dest);
                goto done;
            }
            sorted[total++] = prior;
        } else if (!cc_same_approval(*hit, prior)) {
            cc_fail(err, "Different approval at %s. Choose another destination", prior->dest);
            goto done;
        } else {
            run->ids[*hit - run->items] = i;
        }
    }
    if (cc_check_unique(sorted, total, err) || cc_check_originals(sorted, total, err) ||
        cc_win_check_names(sorted, total, err))
        goto done;
    for (size_t i = 0; i < p->n; ++i) {
        struct cc_selection *a = p->items + i;
        const struct cc_placement *item = run->items + i;
        const struct cc_operation *hit = run->ids[i] == SIZE_MAX ? NULL : b->ops + run->ids[i];
        int state = cc_win_verify_output(run->target, item->dest, &item->origins->entry, err);
        if (state < 0)
            goto done;
        if (hit && hit->state == CC_COMPLETE) {
            if (state) {
                cc_fail(err, "Missing completed output %s. Review the archive first", item->dest);
                goto done;
            }
            ++run->done;
        } else if (!state) {
            if (!hit && a->kind != CC_DIR) {
                cc_fail(err, "Untracked output %s. Choose an unused path", item->dest);
                goto done;
            }
            if (!hit || hit->state == CC_INTENT)
                ++reuse;
        } else if (a->kind == CC_FILE) {
            if (run->bytes > UINT64_MAX - a->key.size) {
                cc_fail(err, "Copy length overflow");
                goto done;
            }
            run->bytes += a->key.size;
        }
        run->exists[i] = !state;
    }
    uint64_t extra;
    if (cc_ledger_growth(b, run->items, p->n, run->ids, reuse, &extra, err))
        goto done;
    wchar_t *path = cc_windows_path(b->path);
    ULARGE_INTEGER available;
    bool fits = path && GetDiskFreeSpaceExW(path, &available, NULL, NULL) &&
                available.QuadPart >= run->bytes && available.QuadPart - run->bytes >= extra;
    free(path);
    if (!fits) {
        cc_fail(err, "Cannot confirm free space for the payload and archive records");
        goto done;
    }
    printf("remaining_bytes\t%" PRIu64 "\nledger_allowance\t%" PRIu64 "\n", run->bytes, extra);
    rc = 0;
done:
    free(sorted);
    return rc;
}

/* Live file indices only protect this review round. No directory ID is
 * added to the catalog, project or ledger. An offline slot stays zero. */
static bool bind_directory(EVP_MD_CTX *ctx, HANDLE directory)
{
    BY_HANDLE_FILE_INFORMATION info = {0};
    if (directory && (!GetFileInformationByHandle(directory, &info) ||
                      (!info.nFileIndexLow && !info.nFileIndexHigh)))
        return false;
    uint32_t identity[] = {info.dwVolumeSerialNumber, info.nFileIndexLow, info.nFileIndexHigh,
                           info.ftCreationTime.dwLowDateTime, info.ftCreationTime.dwHighDateTime};
    return EVP_DigestUpdate(ctx, identity, sizeof(identity)) == 1;
}

static int reviewed(struct run_copy *run, int n, char **args, bool preview,
                    char token[65], struct cc_error *err)
{
    struct cc_book *b = &run->archive;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    uint8_t digest[32];
    unsigned size;
    bool ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) == 1 &&
              bind_directory(ctx, run->target) &&
              EVP_DigestUpdate(ctx, run->project.prior, 32) == 1 &&
              EVP_DigestUpdate(ctx, b->digest, 32) == 1 &&
              (!run->project.n || EVP_DigestUpdate(ctx, run->exists, run->project.n) == 1);
    for (size_t i = 0; ok && i < run->source_count; ++i)
        ok = bind_directory(ctx, run->sources[i]);
    for (int i = 0; ok && i < n; ++i)
        if (preview || i != 4)
            ok = EVP_DigestUpdate(ctx, args[i], strlen(args[i]) + 1) == 1;
    ok = ok && EVP_DigestFinal_ex(ctx, digest, &size) == 1 && size == sizeof(digest);
    EVP_MD_CTX_free(ctx);
    if (!ok)
        return cc_fail(err, "Cannot bind the review to the target, plan and mounted sources");
    cc_hex(digest, 32, token);
    return 0;
}

static int copy_one(struct run_copy *run, size_t i, struct cc_error *err)
{
    struct cc_book *b = &run->archive;
    struct cc_placement *item = run->items + i;
    const struct cc_selection *a = run->project.items + i;
    struct cc_entry *expected = &item->origins->entry;
    size_t id = run->ids[i];
    if (id != SIZE_MAX && b->ops[id].state == CC_COMPLETE)
        return 0;
    HANDLE input = INVALID_HANDLE_VALUE;
    uint32_t supplier = 0;
    bool folder = expected->kind == CC_DIR;
    if (!run->exists[i] && !folder && expected->key.size) {
        for (uint32_t j = 0; j < a->n_facts; ++j) {
            uint32_t source = run->project.stamps[a->facts[j].stamp].source;
            HANDLE root = run->sources[source];
            if (!root || !item->origins[j].eligible)
                continue;
            int eligible = cc_approved_donor(&run->project, a, j, err);
            if (eligible < 0)
                return -1;
            if (!eligible)
                continue;
            struct cc_error detail = {0};
            const char *path = item->origins[j].entry.path;
            if (cc_win_check(root, path, expected, &detail))
                continue;
            input = cc_win_open_file(root, path, &detail);
            if (input != INVALID_HANDLE_VALUE) {
                supplier = j + 1;
                break;
            }
        }
        if (!supplier) {
            cc_reader_field("waiting_for_verified_original", item->dest);
            ++run->waiting;
            return 0;
        }
    }
    int rc = 0;
    if (id == SIZE_MAX)
        rc = cc_intent(b, item, &id, err);
    if (!rc && !run->exists[i]) {
        if (b->ops[id].state == CC_READY)
            rc = cc_fail(err, "A previously published file disappeared. Inspect the archive");
        else if (folder)
            rc = cc_win_directory(run->target, item->dest, err);
        else
            rc = cc_win_copy(run->target, item->dest, input, expected, err);
    }
    if (input != INVALID_HANDLE_VALUE)
        CloseHandle(input);
    if (rc)
        return -1;
    if (cc_win_verify_output(run->target, item->dest, expected, err))
        return cc_fail(err, "Output could not be verified at %s", item->dest);
    if (b->ops[id].state == CC_INTENT) {
        char stage[37] = {0};
        if ((supplier && cc_uuid(stage, err)) || cc_ready(b, id, supplier, stage, err))
            return -1;
    }
    if (cc_complete(b, id, err))
        return -1;
    ++run->done;
    return 0;
}

int cc_windows_execute(bool review, int n, char **args, struct cc_error *err)
{
    int first = review ? 4 : 5;
    if (n < first || (n - first) % 4)
        return cc_fail(err, "Select a project, its publication, target, bound project and sources");
    struct run_copy run = {.archive = {.db = -1, .path = args[2]}};
    struct cc_project *p = &run.project;
    FILE *project = cc_open_project_image(args[0], p, err);
    if (!project)
        return -1;
    int rc = -1;
    char token[65];
    cc_hex(p->prior, 32, token);
    if (!p->approved || !p->n || strcmp(token, args[1])) {
        cc_fail(err, "Reopen the approved project and check its publication");
        goto done;
    }
    bool create = !*p->archive;
    if (create == !strcmp(args[3], "-")) {
        cc_fail(err, "Supply an unused bound project filename on first copy and - on resume");
        goto done;
    }
    run.target = cc_win_output_root(args[2], err);
    if (run.target == INVALID_HANDLE_VALUE ||
        links(&run, n - first, args + first, err))
        goto done;
    if (create) {
        struct cc_entry directory = {.kind = CC_DIR};
        if (cc_win_check(run.target, CC_CONTROL, &directory, err) != 1) {
            cc_fail(err, "Choose an unused target or reopen its bound project");
            goto done;
        }
        if (cc_windows_save_bound(p, args[3], run.target, run.sources, true, err))
            goto done;
    } else if (ledger(&run, false, !review, err)) {
        goto done;
    }
    if (inspect_plan(&run, err) || reviewed(&run, n, args, review, token, err))
        goto done;
    cc_reader_field("scope", "File bytes, modification and known creation times at 100 ns precision. "
                             "Folder times, Windows ACLs and streams excluded");
    printf("verified\t%" PRIu64 "\nplacements\t%zu\n", run.done, p->n);
    if (review) {
        cc_reader_field("review", token);
        rc = 0;
        goto done;
    }
    if (strcmp(token, args[4]) || cc_cancelled) {
        cc_fail(err, "Copy review changed or cancelled. Inspect the target again");
        goto done;
    }
    if (create) {
        if (cc_uuid(run.archive.uuid, err) || ledger(&run, true, true, err))
            goto done;
        memcpy(p->archive, run.archive.uuid, sizeof(p->archive));
        if (cc_windows_save_bound(p, args[3], run.target, run.sources, false, err))
            goto done;
        cc_reader_field("bound_project", args[3]);
    }
    for (size_t i = 0; i < p->n; ++i) {
        if (cc_cancelled || copy_one(&run, i, err))
            goto done;
    }
    printf("completed\t%" PRIu64 "\nwaiting\t%" PRIu64 "\n", run.done, run.waiting);
    rc = run.waiting ? cc_fail(err, "Reconnect a verified supplier and review the bound project") : 0;
done:
    fclose(project);
    release(&run);
    return rc;
}

/* Before a physical edit retain the old synchronized ledger. A clean
 * commit discards only this process's handle. Interrupted updates leave
 * the independent image available for review. */
static HANDLE prior_image(struct run_copy *run, struct cc_error *err)
{
    char uuid[37];
    if (cc_uuid(uuid, err))
        return INVALID_HANDLE_VALUE;
    wchar_t file[64];
    swprintf(file, 64, L"%hs.prior", uuid);
    HANDLE backup = ledger_member(run->control, file, false, true, true);
    if (backup == INVALID_HANDLE_VALUE)
        return backup;
    struct cc_book *b = &run->archive;
    for (uint64_t at = 0; at < b->end;) {
        DWORD n = (DWORD)(b->end - at > 65536 ? 65536 : b->end - at), put = 0;
        if (cc_cancelled || cc_read_at(b->db, b->block, n, at, err) ||
            !WriteFile(backup, b->block, n, &put, NULL) || put != n)
            goto failed;
        at += n;
    }
    if (FlushFileBuffers(backup)) {
        printf("recovery_image\t.ccurate/%s.prior\n", uuid);
        return backup;
    }
failed:
    {
        FILE_DISPOSITION_INFO discard = {.DeleteFile = TRUE};
        SetFileInformationByHandle(backup, FileDispositionInfo, &discard, sizeof(discard));
        CloseHandle(backup);
    }
    return INVALID_HANDLE_VALUE;
}

int cc_windows_move(bool review, int n, char **args, struct cc_error *err)
{
    if (n != (review ? 4 : 5) || cc_reader_path(args[2], err) || cc_reader_path(args[3], err))
        return cc_fail(err, "Choose an archive, its publication and two relative paths");
    const char *from = args[2], *to = args[3];
    if (!cc_safe_dest(from) || !cc_safe_dest(to) || !_stricmp(to, CC_CONTROL) ||
        !_strnicmp(to, CC_CONTROL "/", sizeof(CC_CONTROL)))
        return cc_fail(err, "The archive control directory is reserved");
    struct run_copy run = {.archive = {.db = -1, .path = args[0]}};
    struct cc_book *b = &run.archive;
    int rc = -1;
    HANDLE backup = INVALID_HANDLE_VALUE;
    run.target = cc_win_output_root(args[0], err);
    if (run.target == INVALID_HANDLE_VALUE || ledger(&run, false, !review, err))
        goto done;
    uint8_t bytes[68], digest[32];
    memcpy(bytes, b->uuid, 36);
    memcpy(bytes + 36, b->digest, 32);
    char token[65];
    if (cc_sha256(bytes, sizeof(bytes), digest))
        goto done;
    cc_hex(digest, 32, token);
    if (strcmp(args[1], token)) {
        cc_fail(err, "The archive changed. Open the current ledger and review the move");
        goto done;
    }
    const struct cc_entry *entry = NULL;
    for (size_t i = 0; i < b->count; ++i) {
        const struct cc_operation *op = b->ops + i;
        if (!strcmp(op->item.dest, from) && op->state == CC_COMPLETE)
            entry = &op->item.origins->entry;
        if (!strcmp(op->item.dest, to) || cc_under(to, op->item.dest)) {
            cc_fail(err, "A recorded placement uses the proposed path");
            goto done;
        }
    }
    if (!entry || entry->kind != CC_FILE || !entry->key.size) {
        cc_fail(err, "Select a completed nonempty regular file");
        goto done;
    }
    int old = cc_win_check(run.target, from, entry, err);
    int next = cc_win_check(run.target, to, entry, err);
    if (old < 0 || next < 0 || old == next) {
        cc_fail(err, "Exactly one path must exist and match the archived SHA-512");
        goto done;
    }
    if (!old && cc_win_rename(run.target, from, to, entry, true, err))
        goto done;
    /* Include the operation mode in the ticket as well as root identity. */
    run.project.prior[0] = (uint8_t)old;
    int bad = reviewed(&run, 4, args, true, token, err);
    if (bad || cc_map_event(b, from, to, (uint64_t)time(NULL), err))
        goto done;
    const struct cc_placement **mapped = calloc(b->count, sizeof(*mapped));
    if (!mapped) {
        cc_fail(err, "Cannot check the updated archive paths");
        goto done;
    }
    for (size_t i = 0; i < b->count; ++i)
        mapped[i] = &b->ops[i].item;
    bad = cc_win_check_names(mapped, b->count, err);
    free(mapped);
    if (bad)
        goto done;
    cc_reader_field("action", old ? "recover" : "move");
    printf("bytes\t%" PRIu64 "\n", entry->key.size);
    if (review) {
        cc_reader_field("review", token);
        rc = 0;
        goto done;
    }
    if (strcmp(token, args[4]) || cc_cancelled) {
        cc_fail(err, "Review these paths and their current state again");
        goto done;
    }
    backup = prior_image(&run, err);
    if (backup == INVALID_HANDLE_VALUE) {
        cc_fail(err, "Could not preserve a synchronized recovery image");
        goto done;
    }
    if (!old && cc_win_rename(run.target, from, to, entry, false, err))
        goto done;
    if (cc_win_check(run.target, to, entry, err) ||
        cc_win_check(run.target, from, entry, err) != 1 || cc_windows_mapping(b, err)) {
        cc_fail(err, "Inspect both names and the prior ledger before resuming the interrupted move");
        goto done;
    }
    cc_reader_field("current_path", to);
    rc = 0;
done:
    if (backup != INVALID_HANDLE_VALUE) {
        FILE_DISPOSITION_INFO discard = {.DeleteFile = TRUE};
        if (!rc && !SetFileInformationByHandle(backup, FileDispositionInfo, &discard, sizeof(discard)))
            cc_reader_field("notice", "Move committed. The prior ledger was retained");
        CloseHandle(backup);
    }
    release(&run);
    return rc;
}
#endif
