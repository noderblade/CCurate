#ifndef CC_WIN_WRITE_H
#define CC_WIN_WRITE_H
#ifdef _WIN32
#include "ccurate/base.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* Existing local directory, opened from the drive root. Caller closes it.
 * Child paths below are validated relative names with forward slashes. */
HANDLE cc_win_output_root(const char *absolute, struct cc_error *err);
HANDLE cc_win_open_file(HANDLE root, const char *relative, struct cc_error *err);
bool cc_win_vacant(HANDLE root, const char *path, bool folder);
int cc_win_rename(HANDLE root, const char *from, const char *to,
                  const struct cc_entry *expected, bool review, struct cc_error *err);
int cc_win_directory(HANDLE root, const char *path, struct cc_error *err);
/* A borrowed input must be a regular disk file. INVALID_HANDLE_VALUE is
 * accepted only for an expected empty file. Never replaces existing data. */
int cc_win_copy(HANDLE root, const char *relative, HANDLE input, const struct cc_entry *expected,
                struct cc_error *err);
/* 0 verified, 1 absent, -1 conflicting, inaccessible or incomplete. */
/* Donors supply bytes only. Published outputs must also preserve the
 * selected original's modification and recorded creation times. */
int cc_win_check_times(HANDLE file, const struct cc_entry *expected, struct cc_error *err);
int cc_win_verify_output(HANDLE root, const char *relative, const struct cc_entry *expected,
                         struct cc_error *err);
int cc_win_check(HANDLE root, const char *relative, const struct cc_entry *expected,
                 struct cc_error *err);
#endif
#endif
