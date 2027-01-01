/* Native, read-only transport for the shared catalog decoder. */
#include "input.h"
#include "../catalog/private.h"

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

char *cc_windows_utf8(const wchar_t *arg)
{
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arg, -1, NULL, 0, NULL, NULL);
    if (!n)
        return NULL;
    char *text = malloc((size_t)n);
    if (!text ||
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arg, -1, text, n, NULL, NULL) != n) {
        free(text);
        return NULL;
    }
    return text;
}

int wmain(int argc, wchar_t **wide)
{
    char **args = calloc((size_t)argc + 1, sizeof(*args));
    if (!args)
        return EXIT_FAILURE;
    int rc = EXIT_FAILURE;
    for (int i = 0; i < argc; ++i) {
        args[i] = cc_windows_utf8(wide[i]);
        if (!args[i]) {
            fputs("Unable to read a UTF-16 argument.\n", stderr);
            goto done;
        }
    }
    /* Each request is an isolated reader. A second desktop or CLI must
     * not start analysis while a scan is already reading the source. */
    int pos = argc > 3 && !strcmp(args[1], "--publication") ? 3 : 1;
    const char *verb = pos < argc ? args[pos] : "";
    HANDLE admission = NULL;
    if (!strcmp(verb, "scan") || !strcmp(verb, "refresh") ||
        !strcmp(verb, "media-quality") || !strcmp(verb, "media-similarity")) {
        admission = CreateMutexW(NULL, FALSE, L"Local\\CCurateScanAndAnalysis");
        DWORD state = admission ? WaitForSingleObject(admission, 0) : WAIT_FAILED;
        if (state != WAIT_OBJECT_0 && state != WAIT_ABANDONED) {
            if (admission)
                CloseHandle(admission);
            fputs("Scan or manual analysis is busy. Finish or cancel it first.\n", stderr);
            goto done;
        }
    }
    rc = cc_reader_main(argc, args);
    if (admission) {
        ReleaseMutex(admission);
        CloseHandle(admission);
    }
done:
    for (int i = 0; i < argc; ++i)
        free(args[i]);
    free(args);
    return rc;
}

/* This only applies to two explicit filesystem inputs. Paths inside an
 * offline catalog are data. A Linux filename containing ':' stays intact. */
static bool primary_stream(const wchar_t *path)
{
    if (!wcsncmp(path, L"\\\\?\\", 4))
        path += 4;
    if (((*path >= L'a' && *path <= L'z') || (*path >= L'A' && *path <= L'Z')) && path[1] == L':')
        path += 2;
    return *path && !wcschr(path, L':');
}

wchar_t *cc_windows_path(const char *file)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, file, -1, NULL, 0);
    wchar_t *path = n > 0 ? calloc((size_t)n, sizeof(*path)) : NULL;
    if (!path || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, file, -1, path, n) != n ||
        !primary_stream(path)) {
        free(path);
        return NULL;
    }
    return path;
}

int cc_windows_open(const char *file, struct cc_error *err)
{
    wchar_t *path = cc_windows_path(file);
    if (!path) {
        return cc_fail(err, "Expected a file path without alternate streams");
    }
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    DWORD code = GetLastError();
    free(path);
    if (h == INVALID_HANDLE_VALUE)
        return cc_fail(err, "Unable to open the file for stable reading (Windows error %lu)",
                       (unsigned long)code);
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(h);
        return cc_fail(err, "Expected a regular file, without a reparse point");
    }
    int fd = _open_osfhandle((intptr_t)h, _O_BINARY | _O_RDONLY | _O_NOINHERIT);
    if (fd < 0) {
        CloseHandle(h);
        return cc_fail(err, "Unable to allocate a file descriptor");
    }
    return fd;
}

int cc_windows_size(int fd, uint64_t *size, struct cc_error *err)
{
    LARGE_INTEGER length;
    if (fd < 0 || !GetFileSizeEx((HANDLE)_get_osfhandle(fd), &length) || length.QuadPart < 0)
        return cc_fail(err, "Unable to determine the length of the open file");
    *size = (uint64_t)length.QuadPart;
    return 0;
}

/* Each worker owns one catalog handle. Verification uses a duplicate
 * serially. Position explicitly before every block, including after dup. */
int cc_read_at(int fd, void *data, size_t n, uint64_t off, struct cc_error *err)
{
    if (off > INT64_MAX || n > INT64_MAX - off || _lseeki64(fd, (int64_t)off, SEEK_SET) < 0)
        return cc_fail(err, "Invalid catalog offset %llu", (unsigned long long)off);
    uint8_t *p = data;
    while (n) {
        if (cc_cancelled)
            return cc_fail(err, "Catalog read cancelled");
        int got = _read(fd, p, n > INT_MAX ? INT_MAX : (unsigned)n);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            return cc_fail(err, "Catalog read at %llu: %s", (unsigned long long)off,
                           got ? strerror(errno) : "unexpected EOF");
        n -= (size_t)got;
        off += (uint64_t)got;
        p += got;
    }
    return 0;
}
