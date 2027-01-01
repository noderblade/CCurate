#ifndef CC_APPEARANCE_IO_H
#define CC_APPEARANCE_IO_H

#include <gtk/gtk.h>

enum {
    CC_SCROLL_MIN_WIDTH = 8,
    CC_SCROLL_MAX_WIDTH = 36,
    CC_FILE_SCROLL_WIDTH = 16,
    CC_UI_SCROLL_WIDTH = 12
};

static inline guint cc_scroll_width(guint width, guint fallback)
{
    return width >= CC_SCROLL_MIN_WIDTH && width <= CC_SCROLL_MAX_WIDTH ? width : fallback;
}

void cc_appearance_files(GtkWidget *box, GObject *form);
GKeyFile *cc_appearance_snapshot(GObject *form);
gboolean cc_appearance_preview(GObject *form, GKeyFile *key);

#endif
