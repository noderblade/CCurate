#ifndef CC_PREVIEW_H
#define CC_PREVIEW_H
#include "ui.h"

void cc_load_preview(struct desk *d, struct page *p, char **lines, const char *error);
void cc_preview_problem(GtkWidget *panel, const char *problem);
#endif
