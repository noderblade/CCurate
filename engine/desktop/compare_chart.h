#ifndef CC_COMPARE_CHART_H
#define CC_COMPARE_CHART_H
#include "ui.h"

enum { combination_page = 24, matrix_side = 12 };

/* Windows comparisons share charts, pair filters and matrix pages with a
 * project tab. Catalogs come from the user's explicit selection. */
struct cc_compare_actions {
    void (*groups)(gpointer owner, const char *dimension, const char *value);
    void (*refresh)(gpointer owner);
    gpointer owner;
    gboolean plan;
};
void cc_compare_rows(struct desk *d, struct page *p, char **lines);
void cc_append_combinations(struct page *p, char **lines);

#endif
