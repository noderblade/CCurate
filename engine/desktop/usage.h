#ifndef CC_USAGE_H
#define CC_USAGE_H
#include "ui.h"

enum { ORDER_MASK = 7, REVERSE_ORDER = 8, ELIGIBLE = 16 };

/* Optional actions for a self-contained tree without a project workspace. */
struct cc_usage_actions {
    void (*open)(gpointer owner, char **fields);
    void (*up)(gpointer owner);
    void (*page)(gpointer owner, const char *cursor);
    void (*order)(gpointer owner, guint order);
    gpointer owner;
    gboolean plan;
};
void cc_capture_chart(struct page *tab, struct page *src);
void cc_capture_matches(struct page *tab, struct page *src);
GStrv cc_captured_matches(const struct page *p);
void cc_copy_filter(struct page *dst, const struct page *src);
void cc_filtered_report(struct desk *d, const char *path, const char **argv, GBytes *mask);
double cc_usage_scroll(struct page *p);
void cc_usage_reveal(struct page *p);
void cc_usage_reveal_at(struct page *p, const char *id, const char *selection);
gboolean cc_usage_tree_key(struct page *p, guint key, GdkModifierType state);
void cc_usage_chart_action(struct page *p, guint key);
void cc_usage_controls(struct page *p);
void cc_usage_start(struct page *p);
void cc_usage_reset(struct page *p);
void cc_usage_render_tree(struct page *p, char **lines);
void cc_usage_open(struct page *p, const char *id, const char *path);
void cc_usage_page(struct page *p, const char *cursor);
void cc_usage_order(struct page *p, guint order);
void cc_usage_navigate(struct page *p, const char *id, const char *path);
const char *cc_usage_source(struct page *p);
const char *cc_usage_dimension(struct page *p);
gboolean cc_usage_transferable(const struct page *p);
const char *cc_usage_title(const struct page *p);
gboolean cc_usage_extended(const struct page *p);
gboolean cc_usage_scope_args(struct page *p, GPtrArray *args);
gboolean cc_usage_groups_enabled(const struct page *p);
const char *cc_usage_expression(const struct page *p);
const char *cc_usage_child(const struct page *p);
gboolean cc_usage_editable(const struct page *p);

#endif
