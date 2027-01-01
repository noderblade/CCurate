#ifndef CC_WIN_RESTORE_H
#define CC_WIN_RESTORE_H
#include "ui.h"

typedef void (*cc_restore_launch)(gpointer owner, const char *archive_path, const char *id,
                                  const char *target, const char *scope, const char *ticket);
GtkWidget *cc_win_restore_form(GtkWidget *parent, GtkWidget *archive_path, cc_restore_launch launch,
                               gpointer owner);
void cc_win_restore_result(GtkWidget *panel, const char *response, gboolean checking,
                           gboolean success);
#endif
