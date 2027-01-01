#ifndef CC_USAGE_MODEL_H
#define CC_USAGE_MODEL_H

#include "ccurate/base.h"
#include <gtk/gtk.h>

/* Takes the immutable measurement. Rows are escaped GtkStringObjects. */
GListModel *cc_usage_model(struct cc_usage_index *index);
/* Caller owns the decoded fields. Also accepts rows from GtkStringList. */
GStrv cc_usage_item(GtkListItem *item, size_t minimum);

#endif
