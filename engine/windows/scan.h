#ifndef CC_WINDOWS_SCAN_H
#define CC_WINDOWS_SCAN_H

#include "../catalog/private.h"
#include "input.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef int (*cc_name_visitor)(void *context, const char *name,
                               const FILE_ID_BOTH_DIR_INFO *entry, struct cc_error *err);
int cc_windows_names(HANDLE folder, cc_name_visitor visit, void *context, struct cc_error *err);
wchar_t *cc_windows_join(const wchar_t *base, const wchar_t *leaf);
HANDLE cc_windows_directory(const wchar_t *path);
HANDLE cc_windows_child(HANDLE parent, const char *name, bool directory, bool inventory);

int cc_windows_match_source(struct cc_catalog *catalog, HANDLE root, HANDLE target,
                            struct cc_error *err);
int cc_windows_offline_target(struct cc_catalog *catalog, HANDLE target, struct cc_error *err);
int cc_windows_save_bound(struct cc_project *p, const char *path, HANDLE archive,
                          const HANDLE *sources, bool preview, struct cc_error *err);
struct cc_win_retry;
int cc_windows_retry_open(struct cc_win_retry **out, HANDLE root, const struct cc_entry *prior,
                          uint8_t digest[32], struct cc_error *err);
int cc_windows_retry_read(struct cc_win_retry *file, struct cc_builder *b, struct cc_catalog *prior,
                          uint64_t *retained, struct cc_error *err);
bool cc_windows_retry_stable(const struct cc_win_retry *file);
void cc_windows_retry_close(struct cc_win_retry *file);

int cc_windows_inventory(struct cc_builder *b, HANDLE root, const wchar_t *base,
                         struct cc_catalog *previous, uint64_t *reused, struct cc_error *err);

#endif
