#include "file_legend.h"

enum status_type { regular, zero_size, unknown, directory, symlink_entry, special };
static const struct {
    const char *name, *meaning, *style;
} statuses[] = {
    [regular] = {"Verified", "The catalog records a stable read and a SHA-512 digest.", "sub"},
    [zero_size] = {"Empty", "Zero bytes. Counted separately from nonempty content.", "sub"},
    [unknown] = {"Not scanned", "No verified digest. Retry the read in Scan.", "gold"},
    [directory] = {"Folder", "Use › to open its indexed children.", "sub"},
    [symlink_entry] = {"Link", "A symbolic link. Its target was not followed.", "sub"},
    [special] = {"Special", "An entry outside the regular file and folder plan.", "sub"},
};

void cc_file_legend(GtkWidget *box)
{
    caption(box, "small", "FILE STATUS LEGEND    /    CATALOG EVIDENCE");
    for (guint i = 0; i < G_N_ELEMENTS(statuses); ++i)
        caption(box, statuses[i].style, "%s    %s", statuses[i].name, statuses[i].meaning);
    caption(box, "gold", "*    Some original metadata could not be collected.");
    caption(box, "gold", "≥    A lower bound. Some catalogs are unavailable.");
    caption(box, "sub", "—    Unavailable or inapplicable to this entry.");
    caption(box, "link", "Paths    Matching original names, including repeats on one source.");
    caption(box, "link", "Sources    Distinct matching catalogs. A, B, … follow Explorer order.");
    caption(box, "mint", "Planned    Included in the virtual output. Verify the copy separately.");
    caption(box, "sub", "Outside    No matching placement in the plan.");
    caption(box, "mint", "Reviewed    A review decision only. The original is unchanged.");
    caption(box, "gold", "Rejected    Omit this path from planning. The original remains.");
}

static void legend_opened(GtkWidget *menu, gpointer data)
{
    (void)data;
    GtkWidget *box = column(NULL, 6);
    cc_file_legend(box);
    for (GtkWidget *w = gtk_widget_get_first_child(box); w; w = gtk_widget_get_next_sibling(w)) {
        gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_NONE);
        gtk_label_set_max_width_chars(GTK_LABEL(w), 58);
        gtk_label_set_wrap(GTK_LABEL(w), TRUE);
    }
    cc_menu_content(menu, box);
}

void cc_legend_menu(struct page *p)
{
    GtkWidget *button = put(p->actions, gtk_menu_button_new(), NULL);
    gtk_menu_button_set_label(GTK_MENU_BUTTON(button), "Legend");
    cc_control_name(button, "File status legend");
    g_object_set_data(G_OBJECT(p->actions), "legend-button", button);
    GtkWidget *popup = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), popup);
    g_signal_connect(popup, "show", G_CALLBACK(legend_opened), NULL);
}

static void status_clicked(GtkGestureClick *gesture, int count, double x, double y, gpointer data)
{
    (void)gesture;
    (void)x;
    (void)y;
    if (count == 1)
        gtk_menu_button_popup(GTK_MENU_BUTTON(data));
}

GtkWidget *cc_file_status(struct page *p, GtkWidget *line, const char *type, gboolean verified,
                          gboolean empty, gboolean partial)
{
    enum status_type state = !strcmp(type, "dir")     ? directory
                             : !strcmp(type, "link")  ? symlink_entry
                             : strcmp(type, "file")   ? special
                             : !verified              ? unknown
                             : empty                  ? zero_size
                                                      : regular;
    GtkWidget *cell = caption(line, partial ? "gold" : statuses[state].style, "%s%s",
                               partial ? "* " : "", statuses[state].name);
    g_autofree char *tip = g_strdup_printf(
        "%s\n%sClick for the file status legend.", statuses[state].meaning,
        partial ? "*    Some original metadata could not be collected.\n" : "");
    gtk_widget_set_tooltip_text(cell, tip);
    gtk_widget_set_cursor_from_name(cell, "help");
    GtkGesture *click = gtk_gesture_click_new();
    GtkWidget *button = g_object_get_data(G_OBJECT(p->actions), "legend-button");
    g_signal_connect_object(click, "released", G_CALLBACK(status_clicked), button, 0);
    gtk_widget_add_controller(cell, GTK_EVENT_CONTROLLER(click));
    return cell;
}
