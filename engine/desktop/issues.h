#ifndef CC_ISSUES_H
#define CC_ISSUES_H

#include <gtk/gtk.h>
#include "ccurate/diagnostics.h"

struct page;
void cc_issue_list(struct page *p, GtkWidget *parent);
gboolean cc_issue_current(struct page *p, GtkWidget *control);
void cc_issue_actions(struct page *p, GtkWidget *box, const struct cc_issue_row *item);

#endif
