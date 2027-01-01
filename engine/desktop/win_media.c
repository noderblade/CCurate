/* Only a named action submits work to a separate reader process. A
 * reference retains the exact catalog publication and escaped path. */
#include "win_media.h"
#include <string.h>

struct media_controls {
    GtkWidget *owner, *local, *result, *checks[3];
    char *reader, *catalog, *token, *path;
    void (*launch)(gpointer, const char *const *);
    gpointer context;
};

static void release(gpointer data)
{
    struct media_controls *m = data;
    g_free(m->reader);
    g_free(m->catalog);
    g_free(m->token);
    g_free(m->path);
    g_free(m);
}

static void clear(GtkWidget *widget, gpointer data)
{
    (void)widget;
    clear_box(data);
}

static void reference(GtkWidget *button, gpointer data)
{
    (void)button;
    struct media_controls *m = data;
    const char *local = gtk_editable_get_text(GTK_EDITABLE(m->local));
    clear_box(m->result);
    if (!g_path_is_absolute(local)) {
        caption(m->result, "gold", "Choose a local file for the reference image.");
        gtk_widget_grab_focus(m->local);
        return;
    }
    const char *fields[] = {m->catalog, m->token, m->path, local, NULL};
    g_object_set_data_full(G_OBJECT(m->owner), "media-reference", g_strdupv((char **)fields),
                           (GDestroyNotify)g_strfreev);
    caption(m->result, "sub", "Reference selected. Open another image to compare the pair.");
}

static void run(GtkWidget *button, gpointer data)
{
    struct media_controls *m = data;
    const char *verb = g_object_get_data(G_OBJECT(button), "media-action");
    const char *args[12] = {m->reader, "--publication", m->token, verb, m->catalog, m->path};
    char mask[2] = {0};
    clear_box(m->result);
    if (!strcmp(verb, "media-quality")) {
        int checks = 0;
        for (size_t i = 0; i < G_N_ELEMENTS(m->checks); ++i)
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(m->checks[i])))
                checks |= 1 << i;
        if (!checks) {
            caption(m->result, "gold", "Select at least one check.");
            return;
        }
        mask[0] = '0' + checks;
        args[6] = mask;
    } else {
        const char *local = gtk_editable_get_text(GTK_EDITABLE(m->local));
        if (!g_path_is_absolute(local)) {
            caption(m->result, "gold", "Choose a local file to verify against this entry.");
            gtk_widget_grab_focus(m->local);
            return;
        }
        args[6] = local;
        if (!strcmp(verb, "media-similarity")) {
            char **other = g_object_get_data(G_OBJECT(m->owner), "media-reference");
            if (!other || (!strcmp(other[1], m->token) && !strcmp(other[2], m->path))) {
                caption(m->result, "gold", "Select a different image as the reference.");
                return;
            }
            for (guint i = 0; i < 4; ++i)
                args[7 + i] = other[i];
        }
    }
    m->launch(m->context, args);
}

static void tool(GtkWidget *box, struct media_controls *m, const char *name, const char *verb)
{
    GtkWidget *button = action(box, name, "border", G_CALLBACK(run), m);
    g_object_set_data(G_OBJECT(button), "media-action", (gpointer)verb);
}

void cc_win_media_offer(GtkWidget *parent, const char *reader, const char *catalog_file,
                        const char *token, const char *path, gboolean verified,
                        void (*launch)(gpointer, const char *const *), gpointer context)
{
    struct media_controls *m = g_new0(struct media_controls, 1);
    m->reader = g_strdup(reader);
    m->catalog = g_strdup(catalog_file);
    m->token = g_strdup(token);
    m->path = g_strdup(path);
    m->owner = parent;
    m->launch = launch;
    m->context = context;
    GtkWidget *box = column(parent, 5);
    g_object_set_data_full(G_OBJECT(box), "media-controls", m, release);
    if (verified) {
        caption(box, "strong", "Local file    /    SHA-512 required");
        GtkWidget *line = row(box, 6);
        m->local = input(line, "Local copy of this file", "");
        choose(line, m->local, GTK_FILE_CHOOSER_ACTION_OPEN);
        caption(box, "sub", "Preview reads one file. Similarity reads two images. Limit 64 MiB each.");
        tool(box, m, "Preview image or text", "media-preview");
        action(box, "Use as reference image", "border", G_CALLBACK(reference), m);
        char **other = g_object_get_data(G_OBJECT(parent), "media-reference");
        if (other) {
            g_autofree char *display = cc_display_path(other[3]);
            caption(box, "mono", "Reference    /    %s", display);
            tool(box, m, "Run similarity", "media-similarity");
        }
    }
    caption(box, "strong", "Metadata quality    /    One catalog entry, no live reads");
    const char *labels[] = {"Dates", "Recorded fields", "File extension"};
    for (guint i = 0; i < G_N_ELEMENTS(labels); ++i) {
        m->checks[i] = put(box, gtk_check_button_new_with_label(labels[i]), NULL);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(m->checks[i]), TRUE);
    }
    tool(box, m, "Run metadata quality", "media-quality");
    m->result = column(box, 5);
    g_object_set_data(G_OBJECT(parent), "media-result", m->result);
    if (m->local)
        g_signal_connect(m->local, "changed", G_CALLBACK(clear), m->result);
    for (guint i = 0; i < G_N_ELEMENTS(labels); ++i)
        g_signal_connect(m->checks[i], "toggled", G_CALLBACK(clear), m->result);
}

static void pixels(GtkWidget *box, char **f)
{
    if (g_strv_length(f) != 5)
        return;
    guint64 width = g_ascii_strtoull(f[1], NULL, 10), height = g_ascii_strtoull(f[2], NULL, 10);
    guint64 channels = g_ascii_strtoull(f[3], NULL, 10);
    if (!width || !height || width > 640 || height > 640 || (channels != 3 && channels != 4) ||
        strlen(f[4]) > 640 * 640 * 6)
        return;
    gsize n = 0;
    g_autofree guchar *data = g_base64_decode(f[4], &n);
    if (!data || n != width * height * channels)
        return;
    g_autoptr(GBytes) bytes = g_bytes_new_take(g_steal_pointer(&data), n);
    GdkMemoryFormat format = channels == 4 ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8;
    g_autoptr(GdkTexture) image = gdk_memory_texture_new((int)width, (int)height, format, bytes,
                                                         (gsize)(width * channels));
    GtkWidget *view = put(box, gtk_picture_new_for_paintable(GDK_PAINTABLE(image)), NULL);
    gtk_widget_set_size_request(view, 100, 160);
}

void cc_win_media_result(GtkWidget *parent, char **lines)
{
    GtkWidget *box = g_object_get_data(G_OBJECT(parent), "media-result");
    if (!box)
        return;
    clear_box(box);
    for (guint i = 0; lines[i]; ++i) {
        g_auto(GStrv) f = fields(lines[i], 2);
        if (!f)
            continue;
        if (!strcmp(f[0], "pixels")) {
            pixels(box, f);
        } else if (!strcmp(f[0], "text")) {
            GtkWidget *text = caption(box, "mono", "%s", f[1]);
            gtk_label_set_selectable(GTK_LABEL(text), TRUE);
            gtk_label_set_ellipsize(GTK_LABEL(text), PANGO_ELLIPSIZE_NONE);
            gtk_label_set_wrap(GTK_LABEL(text), TRUE);
            gtk_label_set_wrap_mode(GTK_LABEL(text), PANGO_WRAP_WORD_CHAR);
        } else if (!strcmp(f[0], "note")) {
            caption(box, "sub", "%s", f[1]);
        } else {
            caption(box, "gold", "%s    /    %s", f[0], f[1]);
        }
    }
    action(box, "Dismiss results", "border", G_CALLBACK(clear), box);
}
