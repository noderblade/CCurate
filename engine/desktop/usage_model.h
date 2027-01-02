#ifndef CC_USAGE_MODEL_H
#define CC_USAGE_MODEL_H

#include "ccurate/usage_page.h"
#include <gtk/gtk.h>

/* Takes the immutable measurement. Rows keep its raw strings alive. */
GListModel *cc_usage_model(struct cc_usage_index *index);
/* The immutable model owns the index. Items retain it while their
 * borrowed difference fields might still be visible. */
GListModel *cc_difference_model(struct cc_usage_index *index);
const struct cc_archive_difference *cc_difference_item(GtkListItem *item);
const struct cc_usage_entry *cc_usage_item(GtkListItem *item);

#endif
