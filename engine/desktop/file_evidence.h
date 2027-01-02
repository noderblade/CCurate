#ifndef CC_FILE_EVIDENCE_H
#define CC_FILE_EVIDENCE_H
#include "ui.h"
#include "ccurate/statistics_page.h"

void cc_checksum_value(GtkWidget *box, const char *heading, const char *hash);
void cc_evidence_text(GtkWidget *widget);
void cc_file_checksum(GtkWidget *box, const struct cc_inspection *info, gboolean archived);
void cc_file_evidence(struct page *p, GtkWidget *box, const struct cc_inspection *info);

const struct cc_statistics_page *cc_statistics_reply(struct page *p);
gboolean cc_same_ledger(const struct cc_stat_ledger *a, const struct cc_stat_ledger *b);
typedef void (*cc_placement_rows)(GtkWidget *, const struct cc_statistics_page *);
void cc_file_placements(struct page *p, GtkWidget *proof, const struct cc_statistics_page *page,
                        cc_placement_rows display);

#endif
