#include "usage_model.h"
#include "ui.h"

typedef struct {
    GObject parent;
    struct cc_usage_index *index;
    GHashTable *live;
} UsageModel;
typedef GObjectClass UsageModelClass;

struct slot {
    GHashTable *live;
    guint position;
};

static GType item_type(GListModel *model)
{
    (void)model;
    return GTK_TYPE_STRING_OBJECT;
}

static guint item_count(GListModel *model)
{
    size_t count = cc_usage_index_count(((UsageModel *)model)->index);
    g_return_val_if_fail(count <= G_MAXUINT, 0);
    return (guint)count;
}

static void release_slot(gpointer data)
{
    struct slot *slot = data;
    g_hash_table_remove(slot->live, GUINT_TO_POINTER(slot->position));
    g_hash_table_unref(slot->live);
    g_free(slot);
}

/* GListModel guarantees object identity while the caller holds a reference.
 * Track just the rows GTK still owns, including during row recycling. */
static gpointer get_item(GListModel *model, guint position)
{
    UsageModel *rows = (UsageModel *)model;
    if (position >= item_count(model))
        return NULL;
    GtkStringObject *item = g_hash_table_lookup(rows->live, GUINT_TO_POINTER(position));
    if (item)
        return g_object_ref(item);
    g_autofree char *line = cc_usage_index_row(rows->index, position);
    item = gtk_string_object_new(line ? line : "");
    struct slot *slot = g_new(struct slot, 1);
    slot->live = g_hash_table_ref(rows->live);
    slot->position = position;
    g_hash_table_insert(rows->live, GUINT_TO_POINTER(position), item);
    g_object_set_data_full(G_OBJECT(item), "usage-slot", slot, release_slot);
    return item;
}

static void model_iface(GListModelInterface *iface)
{
    iface->get_item_type = item_type;
    iface->get_n_items = item_count;
    iface->get_item = get_item;
}

static GType usage_model_get_type(void);
G_DEFINE_TYPE_WITH_CODE(UsageModel, usage_model, G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(G_TYPE_LIST_MODEL, model_iface))

static void finalize_model(GObject *object)
{
    UsageModel *rows = (UsageModel *)object;
    g_hash_table_unref(rows->live);
    cc_usage_index_free(rows->index);
    G_OBJECT_CLASS(usage_model_parent_class)->finalize(object);
}

static void usage_model_class_init(UsageModelClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = finalize_model;
}

static void usage_model_init(UsageModel *model)
{
    model->live = g_hash_table_new(g_direct_hash, g_direct_equal);
}

GListModel *cc_usage_model(struct cc_usage_index *index)
{
    UsageModel *rows = g_object_new(usage_model_get_type(), NULL);
    rows->index = index;
    return G_LIST_MODEL(rows);
}

GStrv cc_usage_item(GtkListItem *item, size_t minimum)
{
    GtkStringObject *row_item = gtk_list_item_get_item(item);
    return row_item ? fields(gtk_string_object_get_string(row_item), minimum) : NULL;
}
