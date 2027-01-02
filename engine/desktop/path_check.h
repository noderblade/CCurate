#ifndef CCURATE_PATH_CHECK_H
#define CCURATE_PATH_CHECK_H

#include <gtk/gtk.h>
#include <stdio.h>

struct desk;

enum cc_path_kind {
    CC_FORM_TEXT,
    CC_EXISTING_FOLDER,
    CC_EXISTING_FILE,
    CC_NEW_FILE,
    CC_NEW_CATALOG
};

struct cc_path_input {
    GtkWidget *entry;
    enum cc_path_kind kind;
    const char *problem;
};

typedef void (*cc_path_action)(GtkWidget *button, gpointer data);

void cc_check_paths(struct desk *d, GtkWidget *button, GtkWidget *status,
                    const struct cc_path_input *inputs, guint count, cc_path_action action_ready,
                    gpointer data);

/* Copy on the GTK thread. Resolve paths only in a worker. */
#ifdef G_OS_UNIX
struct cc_loss_review;
gboolean cc_export_tsv(FILE *stream, char **roots, const char *destination, const char *header,
                       const struct cc_loss_review *loss);
#endif
char **cc_source_paths(const struct desk *d);
gboolean cc_separate_destination(char **roots, const char *path, gboolean tree);

#endif
