#ifndef CC_DIAGNOSTICS_H
#define CC_DIAGNOSTICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum cc_issue_scope { CC_VALIDATION, CC_PREFLIGHT, CC_MIGRATION, CC_TARGET_NAME };
enum cc_issue_action {
    CC_ISSUE_INSPECT, CC_ISSUE_FILE, CC_ISSUE_OTHER, CC_ISSUE_RECORDED, CC_ISSUE_RENAME
};

/* Private, local to one query. A successful read owns all five strings,
 * including empty fields. Release before advancing or leaving the view. */
struct cc_issue_row {
    enum cc_issue_scope scope;
    enum cc_issue_action action;
    char *path, *reason, *source, *original, *proposal;
};
enum cc_issue_result { CC_ISSUE_ROW, CC_ISSUE_END, CC_ISSUE_ERROR };
enum cc_issue_result cc_issue_read(FILE *stream, struct cc_issue_row *row);
void cc_issue_clear(struct cc_issue_row *row);
bool cc_issue_export(FILE *stream, FILE *out);

void cc_plan_issue(enum cc_issue_scope scope, const char *path, const char *reason,
                   const char *source, const char *original, enum cc_issue_action action,
                   const char *proposal);
bool cc_issue_preview(size_t number);
void cc_issue(enum cc_issue_scope scope, const char *path, const char *reason);
#endif
