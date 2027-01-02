#ifndef CC_SHORTCUTS_H
#define CC_SHORTCUTS_H
#include <gtk/gtk.h>

struct desk;
struct page;

struct cc_shortcut_spec {
    const char *id, *group, *name, *label;
    guint key;
    GdkModifierType mods;
};
const struct cc_shortcut_spec *cc_shortcut_defaults(gsize *length);

/* An empty entry uses the built-in binding. VoidSymbol explicitly clears it. */
struct cc_binding {
    guint key;
    GdkModifierType modifiers;
    char label[64];
};
enum { CC_BINDING_LIMIT = 128 };

gboolean cc_shortcuts_load(struct desk *d, GKeyFile *key);
void cc_shortcuts_save(const struct desk *d, GKeyFile *key);
GtkWidget *cc_shortcuts_editor(GtkWidget *box, struct page *p);
void cc_shortcuts_sync(struct page *p);
void cc_shortcuts_refresh(struct desk *d);
const char *cc_shortcut_label(const struct desk *d, const char *standard);
/* Keep an existing control in sync without re-rendering its whole tab. */
enum cc_hint_mode { CC_HINT_PREFIX, CC_HINT_SUFFIX, CC_HINT_TOOLTIP, CC_HINT_TEXT };
GtkWidget *cc_shortcut_hint(struct desk *d, GtkWidget *widget, const char *title,
                            const char *standard, enum cc_hint_mode mode);
gboolean cc_shortcut_record(GtkWidget *focus, guint key, GdkModifierType state);
gboolean cc_shortcut_custom(const struct desk *d, guint key, GdkModifierType state);
/* Resolve a physical chord once, at the edge of the existing command router.
 * Programmatic action invocations must never be remapped. */
gboolean cc_shortcut_resolve(const struct desk *d, guint *key, GdkModifierType *state,
                             gboolean editing, const char **command);
gboolean cc_shortcut_command(struct desk *d, struct page *origin, const char *command);
#endif
