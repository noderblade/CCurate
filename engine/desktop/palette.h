#ifndef CC_PALETTE_H
#define CC_PALETTE_H

#include <gtk/gtk.h>

struct desk;
struct cc_custom_palette {
    gboolean enabled;
    char colors[13][8];
};

char *cc_palette_css(const struct desk *d);
void cc_palette_buttons(const struct desk *d, GString *css);
void cc_palette_save(const struct desk *d, GKeyFile *key);
gboolean cc_palette_load(struct desk *d, GKeyFile *key);
void cc_palette_editor(GObject *form, GtkWidget *box);
void cc_palette_sync(GObject *form, const struct desk *d);
gboolean cc_palette_valid(GObject *form);

#endif
