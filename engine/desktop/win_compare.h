#ifndef CC_WIN_COMPARE_H
#define CC_WIN_COMPARE_H
#include "ui.h"

struct cc_win_compare;
typedef void (*cc_compare_launch)(gpointer data, const char *const *args);
struct cc_win_compare *cc_win_compare_new(GtkWidget *parent, GtkWidget *browser, GtkWidget *status,
                                          const char *reader, cc_compare_launch launch, gpointer data);
void cc_win_browser(struct cc_win_compare *c);
void cc_win_compare_offer(struct cc_win_compare *c, GtkWidget *box, const char *file,
                          const char *token, const char *title, gboolean plan);
void cc_win_compare_result(struct cc_win_compare *c, char **lines);

#endif
