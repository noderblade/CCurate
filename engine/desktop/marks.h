#ifndef CC_DESKTOP_MARKS_H
#define CC_DESKTOP_MARKS_H
#include "ui.h"

gboolean cc_visible_selection(const struct page *p);
GStrv cc_plain_scope(const struct page *p);
guint cc_whole_excluded(const struct page *p);
guint64 cc_whole_count(const struct page *p);
gboolean cc_whole_active(const struct page *p, const char *path);
void cc_whole_toggle(struct page *p, const char *path, gboolean active);
gboolean cc_whole_valid(struct page *p);
void cc_whole_save(GKeyFile *key, const char *section, const struct page *p);
gboolean cc_whole_restore(GKeyFile *key, const char *section, struct page *p);
GStrv cc_result_scope(const struct page *p);
gboolean cc_result_applied(struct page *p);
void cc_mark_matches(GtkWidget *button, gpointer data);
void cc_marks_reset(struct page *p);
void cc_validate_whole(struct page *p);
void cc_marks_validate(struct page *p);
char **cc_whole_marks(struct page *p);
guint cc_hidden_marks(const struct page *p);
gboolean cc_include_hidden(const struct page *p);
gboolean cc_marks_ready(struct page *p);
GHashTable *cc_visible_marks(struct page *p);
#endif
