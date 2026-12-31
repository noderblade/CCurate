#ifndef CC_WINDOWS_SCAN_H
#define CC_WINDOWS_SCAN_H

#include "../catalog/private.h"
#include "input.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

wchar_t *cc_windows_join(const wchar_t *base, const wchar_t *leaf);
HANDLE cc_windows_directory(const wchar_t *path);
int cc_windows_inventory(struct cc_builder *b, HANDLE root, const wchar_t *base,
                         struct cc_catalog *previous, uint64_t *reused, struct cc_error *err);

#endif
