#ifndef CC_TOOLBAR_H
#define CC_TOOLBAR_H

#include <gtk/gtk.h>

struct desk;
struct page;

/* Values are stored by stable command name, never by ordinal. */
struct cc_toolbar_config {
    guint8 order[20];
    guint count;
    gboolean labels, integrated;
};

gboolean cc_toolbar_load(struct desk *d, GKeyFile *key);
void cc_toolbar_save(const struct desk *d, GKeyFile *key);
void cc_toolbar_sync(struct page *p);
void cc_toolbar_editor(GtkWidget *box, struct page *p);
void cc_toolbar_attach(struct desk *d, GtkWidget *strip);
void cc_toolbar_popup(GtkMenuButton *menu);

#endif
