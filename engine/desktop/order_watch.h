#ifndef CC_ORDER_WATCH_H
#define CC_ORDER_WATCH_H

#include "ui.h"
#include "ccurate/source_order.h"

GtkWidget *cc_source_reads(GtkWidget *box, struct page *p, const char *id, const char *title);
void cc_waiting_actions(struct page *p, GtkWidget *box, const char *source);
void cc_order_pause(struct page *p);
void cc_order_panel(struct page *p, GtkWidget *box, GtkWidget *slots);
void cc_order_event(struct desk *d, const char *verb, const char *target, gboolean starting,
                    int result);
void cc_order_mount_changed(struct page *p, const char *path);
void cc_order_observed(struct page *p, const struct cc_order_reply *reply);
void cc_checkpoint_phase(GtkWidget *box, const char *phase);

#endif
