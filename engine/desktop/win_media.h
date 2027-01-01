#ifndef CC_WIN_MEDIA_VIEW_H
#define CC_WIN_MEDIA_VIEW_H
#include "ui.h"

void cc_win_media_offer(GtkWidget *parent, const char *reader, const char *catalog_file,
                        const char *token, const char *path, gboolean verified,
                        void (*launch)(gpointer, const char *const *), gpointer context);
void cc_win_media_result(GtkWidget *parent, char **lines);
#endif
