#ifndef CC_DESKTOP_TYPOGRAPHY_H
#define CC_DESKTOP_TYPOGRAPHY_H

#include "ui.h"

void cc_typography_load(struct desk *d, GKeyFile *key);
void cc_typography_save(const struct desk *d, GKeyFile *key);
void cc_typography_controls(GObject *form, GtkWidget *box, GtkWidget *icons_box,
                            GCallback changed_callback);
void cc_typography_sync(GObject *form, const struct desk *d);
void cc_typography_update(GObject *form);
void cc_typography_read(GObject *form, struct desk *d);
char *cc_typography_css(const struct desk *d);
double cc_file_scale(const struct desk *d);
void cc_type_icon_sample(GtkWidget *line, const char *name, gboolean folder);
void cc_file_button_icon(GtkWidget *button, const char *path, gboolean folder);

#endif
