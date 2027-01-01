#ifndef CC_FILE_EVIDENCE_H
#define CC_FILE_EVIDENCE_H
#include "ui.h"

void cc_file_evidence(struct page *p, GtkWidget *box, const struct cc_inspection *info);

void cc_file_placements(struct page *p, GtkWidget *proof, char **lines,
                        void (*display)(GtkWidget *, char **));

#endif
