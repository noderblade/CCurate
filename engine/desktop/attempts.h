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
gboolean cc_attempt_running(struct desk *d, const char *file);
void cc_attempt_list(struct page *p, GtkWidget *box);
char **cc_running_scan(const struct page *p);
#endif
