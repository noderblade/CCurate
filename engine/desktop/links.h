#ifndef CC_DESKTOP_LINKS_H
#define CC_DESKTOP_LINKS_H
#include "ui.h"
#include "ccurate/links.h"

void cc_remember_catalog_links(struct desk *d);
void cc_link_review(struct page *p, GtkWidget *box, GtkWidget *confirm);
void cc_exclusion_links(GtkWidget *box, const struct cc_exclusion_review *reply);
#ifdef G_OS_UNIX
char **cc_exclusion_arguments(char **args, const char *catalog_file, atomic_int *cancel);
#endif
void cc_cancel_exclusion(struct page *p);
void cc_review_removal(struct page *p);
#endif
