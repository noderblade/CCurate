#ifndef CC_WIN_COPY_H
#define CC_WIN_COPY_H
#include "ui.h"

typedef void (*cc_copy_launch)(gpointer owner, const char *const *args, gboolean reviewed);
GtkWidget *cc_win_copy_form(GtkWidget *parent, const char *reader, const char *project,
                            const char *publication, gboolean unbound, cc_copy_launch launch,
                            gpointer owner);
void cc_win_copy_source(GtkWidget *panel, const char *file, const char *publication);
void cc_win_copy_result(GtkWidget *panel, const char *response, gboolean checking,
                        gboolean success);
#endif
