#ifndef CC_DESKTOP_STATISTICS_H
#define CC_DESKTOP_STATISTICS_H
#include "ui.h"
#include "ccurate/base.h"

enum subject {
    PROJECT,
    SOURCE,
    FOLDER,
    ENTRY,
    MARKS,
    RESULTS,
    SOURCES,
    PLAN,
    ARCHIVE,
    COMPARED,
    N_SUBJECTS
};

void cc_statistics_units(struct desk *d, GtkWidget *line);
void cc_statistics_overlap(struct desk *d, char **source, const struct cc_overlap_row *shared);
void cc_statistics_display(struct desk *d, struct page *p, char **lines, const char *error);
void cc_statistics_entry(GtkWidget *button, gpointer data);
void cc_statistics_drill(GtkWidget *button, gpointer data);
void cc_statistics_stop(GtkWidget *parent, struct page *p, const char *text);
const char *cc_statistics_metric(const char *key);
const char *cc_statistics_key(guint index);
guint cc_statistics_index(const char *key);
#endif
