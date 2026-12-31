#ifndef CC_DESKTOP_LINKS_H
#define CC_DESKTOP_LINKS_H
#include "ui.h"

void cc_remember_catalog_links(struct desk *d);
void cc_link_review(struct page *p, GtkWidget *box, const char *path, GtkWidget *confirm);
#endif
