#ifndef CC_PALETTE_H
#define CC_PALETTE_H

#include <gtk/gtk.h>

/* Presets, editor and portable files share the same ordered roles. */
enum color_role {
    role_bg,
    role_surf,
    role_line,
    role_edge,
    role_rose,
    role_fg,
    role_sub,
    role_panel,
    role_tab,
    role_blue,
    role_mint,
    role_gold,
    role_hover,
    n_colors
};

struct desk;
enum { CC_PRESET_COUNT = 14 };
struct cc_custom_palette {
    gboolean enabled;
    char colors[13][8];
};

const char *cc_palette_color(const struct desk *d, guint role);
char *cc_palette_css(const struct desk *d);
void cc_palette_buttons(const struct desk *d, GString *css);
void cc_palette_save(const struct desk *d, GKeyFile *key);
gboolean cc_palette_load(struct desk *d, GKeyFile *key);
void cc_palette_editor(GObject *form, GtkWidget *box);
void cc_palette_sync(GObject *form, const struct desk *d);
gboolean cc_palette_valid(GObject *form);

#endif
