#ifndef CC_WINDOWS_INPUT_H
#define CC_WINDOWS_INPUT_H

#include "ccurate/base.h"

int cc_reader_main(int argc, char **argv);
char *cc_windows_utf8(const wchar_t *text);
wchar_t *cc_windows_path(const char *file);
int cc_windows_scope(const char *root, const char *relative, const char *offset,
                     struct cc_error *err);
struct cc_catalog;
struct cc_project;
char *cc_windows_link(struct cc_catalog *catalog);
int cc_windows_save_draft(struct cc_project *p, const char *path, bool preview,
                          struct cc_error *err);
int cc_windows_refresh_mode(struct cc_catalog *catalog, struct cc_error *err);
int cc_windows_refresh(struct cc_catalog *catalog, bool review, int n, char **args,
                       struct cc_error *err);
int cc_windows_scan(int n, char **args, struct cc_error *err);
int cc_windows_open(const char *file, struct cc_error *err);
int cc_windows_size(int fd, uint64_t *size, struct cc_error *err);
#endif
