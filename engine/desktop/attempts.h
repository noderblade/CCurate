#ifndef CC_ATTEMPTS_H
#define CC_ATTEMPTS_H
#include "ui.h"

struct cc_attempt;
struct cc_attempt *cc_attempt_new(struct desk *d, char **args);
void cc_attempt_start(struct cc_attempt *attempt);
void cc_attempt_progress(struct cc_attempt *attempt, const char *line);
void cc_attempt_finish(struct cc_attempt *attempt, const char *failure, gboolean stopped);
gboolean cc_attempt_saved(struct cc_attempt *attempt);
void cc_attempt_release(struct cc_attempt *attempt);
const char *cc_attempt_file(const struct cc_attempt *attempt);
GHashTable *cc_active_attempts(struct desk *d);
void cc_attempt_list(struct page *p, GtkWidget *box);
char **cc_running_scan(const struct page *p);
GKeyFile *cc_attempt_record(struct cc_attempt *attempt);
void cc_review_attempt(struct desk *d, GtkWidget *buttons, GKeyFile *record);
void cc_scan_rows(struct desk *d);
void cc_attach_refresh(struct desk *d, const char *id, GtkWidget *source_row);
void cc_refresh_row(struct desk *d, const char *id, const char *text, gboolean failed);
void cc_clear_scan_rows(struct desk *d);
void cc_scan_started(struct desk *d, const char *tag, char **args);
void cc_scan_progress_row(struct desk *d, const char *tag, const char *text, gboolean stopping);
void cc_scan_ended(struct desk *d, const char *tag, char **args, const char *id,
                   const char *failure, gboolean stopped, GKeyFile *record);
#endif
