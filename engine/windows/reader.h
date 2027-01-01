#ifndef CC_WINDOWS_READER_H
#define CC_WINDOWS_READER_H

#include "ccurate/catalog.h"

void cc_reader_escape(const char *text);
void cc_reader_field(const char *name, const char *value);
int cc_reader_path(char *path, struct cc_error *err);
int cc_reader_decimal(const char *text, uint64_t *value);
struct cc_project;
struct cc_selection;
int cc_reviewed_catalog(struct cc_project *p, const char *file, const char *token,
                         char **active, struct cc_error *err);
int cc_reader_matches(struct cc_project *p, const struct cc_key *key, const struct cc_selection *a,
                      uint64_t offset, uint64_t limit, struct cc_error *err);
int cc_reader_compare(const char *op, int n, char **args, struct cc_error *err);
FILE *cc_open_project_image(const char *file, struct cc_project *p, struct cc_error *err);
int cc_draft_image(struct cc_project *p, FILE *file, struct cc_error *err);
int cc_new_draft(bool preview, int n, char **args, struct cc_error *err);
int cc_draft_origins(int n, char **args, struct cc_error *err);
int cc_change_draft_catalog(bool preview, int n, char **args, struct cc_error *err);
int cc_replace_draft(bool preview, int n, char **args, struct cc_error *err);
int cc_review_approval(bool preview, int n, char **args, struct cc_error *err);
struct cc_book;
typedef int (*cc_live_member)(void *context, const char *path, enum cc_kind kind, int fd,
                              uint64_t bytes, struct cc_error *err);
int cc_archive_inventory(const struct cc_book *book, const char *root, cc_live_member visit,
                         void *context, struct cc_error *err);
int cc_archive_reconcile(const struct cc_book *book, int n, char **args, struct cc_error *err);
struct cc_payload_scope {
    const char *file, *folder;
    bool times, details;
};
int cc_read_payloads(const struct cc_book *book, const char *root,
                     const struct cc_payload_scope *scope, struct cc_error *err);
#ifdef _WIN32
int cc_windows_restore(const struct cc_book *book, const char *publication, bool preview,
                       int n, char **args, struct cc_error *err);
#endif
int cc_read_archive(const char *file, const char *publication, const char *op, int n,
                    char **args, struct cc_error *err);
int cc_read_project(const char *file, const char *publication, const char *op, int n,
                    char **args, struct cc_error *err);

#endif
