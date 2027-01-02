#ifndef CC_EXPOSURE_H
#define CC_EXPOSURE_H
#include "ui.h"
#include "ccurate/loss.h"

void cc_loss_picker(struct page *p, GtkWidget *box);
void cc_loss_groups(struct page *p, GtkWidget *box, const struct cc_loss_review *loss);
gboolean cc_loss_population(struct page *p, GPtrArray *args);

#endif
