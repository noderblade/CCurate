#ifndef CC_DESKTOP_MARKS_H
#define CC_DESKTOP_MARKS_H
#include "ui.h"

void cc_mark_matches(GtkWidget *button, gpointer data);
void cc_marks_reset(struct page *p);
void cc_marks_validate(struct page *p);
char **cc_whole_marks(struct page *p);
guint cc_hidden_marks(const struct page *p);
gboolean cc_include_hidden(const struct page *p);
gboolean cc_marks_ready(struct page *p);
GHashTable *cc_visible_marks(struct page *p);
#endif
