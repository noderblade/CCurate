#ifndef CC_SCAN_METER_H
#define CC_SCAN_METER_H
#include "ccurate/base.h"
#include "ui.h"

GtkWidget *cc_scan_meter(GtkWidget *parent);
void cc_scan_meter_update(GtkWidget *box, const struct cc_scan_progress *sample,
                          const char *status, gboolean stopping);
char *cc_scan_status(const struct cc_scan_progress *sample);
#endif
