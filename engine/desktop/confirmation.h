#ifndef CC_CONFIRMATION_H
#define CC_CONFIRMATION_H

#include "ui.h"

gboolean cc_restore_mappings(struct page *p, GtkWidget *panel, guint64 count);
void cc_review_choices(GtkWidget *scope, GtkWidget *cancel, GtkWidget *apply);
void cc_select_archive_item(struct page *p, const char *path, const char *candidate);
void cc_clear_archive_index(struct page *p);
void cc_close_archive(struct page *p);
void cc_release_restore(struct page *p, const char *reason);
#endif
