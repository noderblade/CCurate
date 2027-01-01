#ifndef CC_COMPARE_CHART_H
#define CC_COMPARE_CHART_H
#include "ui.h"

enum { combination_page = 24, matrix_side = 12 };

/* The offline reader uses the same charts, pair filters and matrix pages
 * as a project tab, but never opens the project's recorded catalog links. */
struct cc_compare_actions {
    void (*groups)(gpointer owner, const char *dimension, const char *value);
    void (*refresh)(gpointer owner);
    gpointer owner;
    gboolean plan;
};
void cc_compare_rows(struct desk *d, struct page *p, char **lines);

#endif
