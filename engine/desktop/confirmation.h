#ifndef CC_CONFIRMATION_H
#define CC_CONFIRMATION_H

#include "ui.h"

void cc_review_choices(GtkWidget *scope, GtkWidget *cancel, GtkWidget *apply);
void cc_select_archive_item(struct page *p, const char *path, const char *candidate);
#endif
