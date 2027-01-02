#include "usage_model.h"
#include "ccurate/maintenance_reply.h"
#include "ui.h"

typedef struct {
    GObject parent;
    struct cc_usage_index *index;
    gboolean differences;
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
    return G_TYPE_OBJECT;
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
    GObject *item = g_hash_table_lookup(rows->live, GUINT_TO_POINTER(position));
    if (item)
        return g_object_ref(item);
    item = g_object_new(G_TYPE_OBJECT, NULL);
    g_object_set_data_full(item, "measurement-owner", g_object_ref(model), g_object_unref);
    if (rows->differences) {
        struct cc_archive_difference difference;
        if (cc_archive_difference(rows->index, position, &difference)) {
            g_object_set_data_full(item, "difference", g_memdup2(&difference, sizeof(difference)),
                                   g_free);
        }
    } else {
        struct cc_usage_entry entry;
        if (cc_usage_entry(rows->index, position, &entry))
            g_object_set_data_full(item, "measurement", g_memdup2(&entry, sizeof(entry)), g_free);
    }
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

GListModel *cc_difference_model(struct cc_usage_index *index)
{
    GListModel *model = cc_usage_model(index);
    ((UsageModel *)model)->differences = TRUE;
    return model;
}

const struct cc_archive_difference *cc_difference_item(GtkListItem *item)
{
    GObject *record = gtk_list_item_get_item(item);
    return record ? g_object_get_data(record, "difference") : NULL;
}

const struct cc_usage_entry *cc_usage_item(GtkListItem *item)
{
    GObject *record = gtk_list_item_get_item(item);
    return record ? g_object_get_data(record, "measurement") : NULL;
}
