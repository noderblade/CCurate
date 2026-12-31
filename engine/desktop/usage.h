#ifndef CC_USAGE_H
#define CC_USAGE_H
#include "ui.h"

void cc_usage_controls(struct page *p);
void cc_usage_start(struct page *p);
void cc_usage_reset(struct page *p);
void cc_usage_render_tree(struct page *p, char **lines);
void cc_usage_open(struct page *p, const char *id, const char *path);
void cc_usage_page(struct page *p, const char *cursor);
void cc_usage_order(struct page *p, guint order);
void cc_usage_navigate(struct page *p, const char *id, const char *path);
const char *cc_usage_source(struct page *p);

#endif
