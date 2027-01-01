#ifndef CC_WIN_RELOCATE_H
#define CC_WIN_RELOCATE_H
#include "ui.h"

typedef void (*cc_relocate_launch)(gpointer owner, const char *archive_path, const char *from,
                                   const char *to, const char *ticket);
GtkWidget *cc_win_relocate_form(GtkWidget *parent, GtkWidget *archive_root,
                                cc_relocate_launch launch, gpointer owner);
void cc_win_relocate_prefill(GtkWidget *panel, const char *recorded);
gboolean cc_win_relocate_result(GtkWidget *panel, const char *response, gboolean checking,
                                gboolean success);
#endif
