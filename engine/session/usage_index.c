/* A tab owns this result independently of the project and worker lifetime.
 * Keep raw bytes in growable scratch storage, sort offsets only and create
 * escaped display rows on demand. No file, catalog or plan is reopened. */
#include "usage_index.h"
#include "ccurate/scratch.h"
#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum kind { FILE_ROW, UNKNOWN_ROW, DIRECTORY_ROW, MATCH_ROW, BUCKET_ROW, EXTENDED_ROW, DIFF_ROW };
enum { OTHER_ID = 16, ORIGINAL = 32, KIND_MASK = 15 };

struct cc_usage_index {
    struct cc_scratch offsets, records;
    size_t count, used;
    char id[37];
    char *prefix;
    size_t prefix_size;
    struct cc_usage_page page;
    struct cc_usage_entry *nodes;
    size_t allocated;
};

struct cc_usage_index *cc_usage_index_new(struct cc_error *err)
{
    struct cc_usage_index *index = calloc(1, sizeof(*index));
    if (!index)
        cc_fail(err, "Cannot allocate Disk Usage index");
    return index;
}

void cc_usage_index_free(struct cc_usage_index *index)
{
    if (!index)
        return;
    cc_scratch_clear(&index->offsets);
    cc_scratch_clear(&index->records);
    free(index->prefix);
    for (size_t i = 0; i < index->page.length; ++i) {
        const struct cc_usage_entry *node = index->nodes + i;
        free((char *)node->id);
        free((char *)node->path);
        free((char *)node->original_id);
        free((char *)node->original_path);
    }
    free(index->nodes);
    free(index);
}

struct cc_usage_page *cc_usage_begin(struct cc_usage_index *index, enum cc_usage_kind kind)
{
    index->page.kind = kind;
    return &index->page;
}

const struct cc_usage_page *cc_usage_page(const struct cc_usage_index *index)
{
    return index && index->page.kind ? &index->page : NULL;
}

int cc_usage_chart_node(struct cc_usage_index *index, const struct cc_usage_entry *row,
                        struct cc_error *err)
{
    if (index->page.length == index->allocated) {
        size_t capacity = index->allocated ? index->allocated * 2 : 32;
        struct cc_usage_entry *nodes = realloc(index->nodes, capacity * sizeof(*nodes));
        if (!nodes)
            return cc_fail(err, "Cannot retain Disk Usage hierarchy");
        index->allocated = capacity;
        index->page.nodes = index->nodes = nodes;
    }
    struct cc_usage_entry *copy = index->nodes + index->page.length++;
    *copy = *row;
    copy->id = strdup(row->id);
    copy->path = strdup(row->path);
    copy->original_id = strdup(row->original_id);
    copy->original_path = strdup(row->original_path);
    if (!copy->id || !copy->path || !copy->original_id || !copy->original_path)
        return cc_fail(err, "Cannot retain Disk Usage path");
    return 0;
}

size_t cc_usage_index_count(const struct cc_usage_index *index)
{
    return index ? index->count : 0;
}

static bool reserve(struct cc_scratch *s, size_t needed, size_t unit)
{
    size_t capacity = s->bytes / unit;
    if (capacity >= needed)
        return true;
    size_t growth = capacity / 3 + 1024;
    size_t next = capacity < SIZE_MAX / unit - growth ? capacity + growth : needed;
    return cc_scratch_grow(s, next > needed ? next : needed, unit) != NULL;
}

/* The common source and folder prefix are stored once. File rows need
 * only the sort weight, size, flags and basename. Scratch growth can move
 * both buffers, so store no interior pointers across append calls. */
static int append(struct cc_usage_index *index, enum kind kind, const char *id, const char *name,
                  const uint64_t *metrics, size_t count, const char *origin, const char *path,
                  struct cc_error *err)
{
    if (cc_cancelled)
        return cc_fail(err, "Measurement cancelled");
    /* GListModel represents the complete row count as an unsigned int.
     * Reject a wider measurement rather than exposing a truncated result. */
    if (index->count >= UINT_MAX)
        return cc_fail(err, "Too many rows for one list. Narrow the scope.");
    if (strlen(id) >= sizeof(index->id) || strlen(origin) >= sizeof(index->id))
        return cc_fail(err, "Invalid source identifier");
    if (!index->count)
        strcpy(index->id, id);
    bool different = strcmp(index->id, id) != 0;
    size_t values = count * sizeof(*metrics);
    size_t length = 1 + values + (different ? strlen(id) + 1 : 0);
    size_t n = strlen(name) + 1;
    size_t extra = *origin ? strlen(origin) + 1 + strlen(path) + 1 : 0;
    if (n > SIZE_MAX - length || extra > SIZE_MAX - length - n ||
        index->used > SIZE_MAX - length - n - extra ||
        !reserve(&index->offsets, index->count + 1, sizeof(size_t)) ||
        !reserve(&index->records, index->used + length + n + extra, 1))
        return cc_fail(err, "Cannot index Disk Usage rows. Check temporary space or narrow the scope");
    size_t *positions = index->offsets.data;
    positions[index->count++] = index->used;
    char *p = (char *)index->records.data + index->used;
    *p++ = kind | (different ? OTHER_ID : 0) | (*origin ? ORIGINAL : 0);
    if (different) {
        strcpy(p, id);
        p += strlen(id) + 1;
    }
    memcpy(p, name, n);
    p += n;
    memcpy(p, metrics, values);
    if (*origin) {
        p += values;
        strcpy(p, origin);
        strcpy(p + strlen(origin) + 1, path);
    }
    index->used += length + n + extra;
    return 0;
}

int cc_usage_index_match(struct cc_usage_index *index, const char *uuid, const char *path,
                         uint64_t bytes, struct cc_error *err)
{
    return append(index, MATCH_ROW, uuid, path, &bytes, 1, "", "", err);
}

const char *cc_archive_category_key(enum cc_archive_category category)
{
    static const char *const labels[CC_DIFF_CATEGORIES] = {
        "covered", "new-content", "archive-only", "new-name", "metadata", "new-marker",
        "archive-marker", "unknown", "pending", "unconfirmed", "live-ok", "live-access",
        "live-bytes", "live-metadata", "live-unstable"
    };
    return (unsigned)category < CC_DIFF_CATEGORIES ? labels[category] : "invalid";
}

int cc_usage_index_diff(struct cc_usage_index *index, enum cc_archive_category category,
                        const char *uuid,
                        const char *source, const char *dest, uint64_t bytes, struct cc_error *err)
{
    /* The optional pair in the scratch record is a nonzero category
     * byte followed by the raw destination, not a second source ID. */
    _Static_assert(CC_DIFF_CATEGORIES < 128, "Category must fit in one byte");
    if ((unsigned)category >= CC_DIFF_CATEGORIES)
        return cc_fail(err, "Invalid archive difference category");
    char tag[] = {(char)(category + 1), 0};
    return append(index, DIFF_ROW, uuid, source ? source : "", &bytes, 1, tag,
                  dest ? dest : "", err);
}

int cc_usage_index_bucket(struct cc_usage_index *index, const struct cc_usage_bucket *bucket,
                          bool extended, struct cc_error *err)
{
    uint64_t values[] = {bucket->bytes, bucket->files, bucket->distinct, bucket->pending,
                         bucket->growth};
    return append(index, extended ? EXTENDED_ROW : BUCKET_ROW, "", bucket->name, values,
                  extended ? 5 : 3, "", "", err);
}

int cc_usage_index_node(struct cc_usage_index *index, const struct cc_usage_node *node,
                        uint64_t weight, struct cc_error *err)
{
    if (!index->count) {
        const char *end = strrchr(node->path, '/');
        if (end) {
            index->prefix_size = (size_t)(end + 1 - node->path);
            index->prefix = malloc(index->prefix_size + 1);
            if (!index->prefix)
                return cc_fail(err, "Cannot copy the Disk Usage folder path");
            memcpy(index->prefix, node->path, index->prefix_size);
            index->prefix[index->prefix_size] = 0;
        }
    }
    if (index->prefix && strncmp(node->path, index->prefix, index->prefix_size))
        return cc_fail(err, "Inconsistent Disk Usage folder");
    enum kind kind = node->directory ? DIRECTORY_ROW : node->unverified ? UNKNOWN_ROW : FILE_ROW;
    uint64_t values[] = {weight, node->bytes, node->files, node->distinct, node->unverified,
                         node->children};
    return append(index, kind, node->id, node->path + index->prefix_size, values,
                  node->directory ? 6 : 2, node->original_id, node->original_path, err);
}

struct key {
    const char *id, *name, *values;
};

static struct key get_key(const struct cc_usage_index *index, const char *record)
{
    const char *id = *record & OTHER_ID ? record + 1 : index->id;
    const char *name = *record & OTHER_ID ? id + strlen(id) + 1 : record + 1;
    return (struct key){id, name, name + strlen(name) + 1};
}

/* Exactly the chart's key: descending weight, then raw UUID and raw
 * relative path ascending. Reversal affects all three components. */
static bool before(const struct cc_usage_index *index, size_t a, size_t b, bool reverse)
{
    const char *records = index->records.data;
    struct key x = get_key(index, records + a), y = get_key(index, records + b);
    uint64_t left, right;
    memcpy(&left, x.values, sizeof(left));
    memcpy(&right, y.values, sizeof(right));
    if (left != right)
        return reverse ? left < right : left > right;
    int order = strcmp(x.id, y.id);
    if (!order)
        order = strcmp(x.name, y.name);
    return reverse ? order > 0 : order < 0;
}

int cc_usage_index_sort(struct cc_usage_index *index, bool reverse, struct cc_error *err)
{
    size_t n = index->count;
    if (n < 2)
        return 0;
    struct cc_scratch temporary = {0};
    size_t *from = index->offsets.data;
    size_t *to = cc_scratch_grow(&temporary, n, sizeof(*to));
    if (!to)
        return cc_fail(err, "Cannot sort Disk Usage rows. Check temporary space");
    for (size_t width = 1; width < n; width *= 2) {
        for (size_t start = 0; start < n; start += 2 * width) {
            size_t middle = start + width < n ? start + width : n;
            size_t end = middle + width < n ? middle + width : n;
            size_t left = start, right = middle;
            for (size_t k = start; k < end; ++k) {
                if (!(k % 4096) && cc_cancelled) {
                    cc_scratch_clear(&temporary);
                    return cc_fail(err, "Disk usage cancelled");
                }
                if (right == end || (left < middle &&
                    before(index, from[left], from[right], reverse)))
                    to[k] = from[left++];
                else
                    to[k] = from[right++];
            }
        }
        size_t *swap = from;
        from = to;
        to = swap;
    }
    if (from != index->offsets.data) {
        struct cc_scratch swap = index->offsets;
        index->offsets = temporary;
        temporary = swap;
    }
    cc_scratch_clear(&temporary);
    return 0;
}

static char *encode(char *out, const char *s)
{
    static const char digits[] = "0123456789ABCDEF";
    while (*s) {
        unsigned char c = *s++;
        if (c < 32 || c >= 127 || c == '%') {
            *out++ = '%';
            *out++ = digits[c >> 4];
            *out++ = digits[c & 15];
        } else {
            *out++ = (char)c;
        }
    }
    *out = 0;
    return out;
}

bool cc_usage_entry(const struct cc_usage_index *index, size_t position,
                    struct cc_usage_entry *row)
{
    *row = (struct cc_usage_entry){0};
    if (!cc_usage_page(index) || position >= index->count)
        return false;
    const size_t *offsets = index->offsets.data;
    const char *record = (const char *)index->records.data + offsets[position];
    enum kind kind = *record & KIND_MASK;
    struct key key = get_key(index, record);
    row->id = key.id;
    row->path = key.name;
    row->prefix = row->original_id = row->original_path = "";
    uint64_t v[6] = {0};
    if (kind == MATCH_ROW) {
        memcpy(&row->bytes, key.values, sizeof(row->bytes));
        row->files = 1;
    } else if (kind == BUCKET_ROW || kind == EXTENDED_ROW) {
        memcpy(v, key.values, (kind == EXTENDED_ROW ? 5 : 3) * sizeof(*v));
        row->bytes = v[0];
        row->files = v[1];
        row->distinct = v[2];
        row->unverified = v[3];
        row->growth = v[4];
    } else if (kind == FILE_ROW || kind == DIRECTORY_ROW || kind == UNKNOWN_ROW) {
        row->level = 1;
        row->directory = kind == DIRECTORY_ROW;
        size_t width = (row->directory ? 6 : 2) * sizeof(*v);
        memcpy(v, key.values, width);
        row->bytes = v[1];
        row->files = row->directory ? v[2] : 1;
        row->distinct = row->directory ? v[3] : kind == FILE_ROW ? v[1] : 0;
        row->unverified = row->directory ? v[4] : kind == UNKNOWN_ROW ? v[1] : 0;
        row->children = v[5];
        row->prefix = index->prefix ? index->prefix : "";
        if (*record & ORIGINAL) {
            row->original_id = key.values + width;
            row->original_path = row->original_id + strlen(row->original_id) + 1;
        }
    } else
        return false;
    return true;
}

bool cc_archive_difference(const struct cc_usage_index *index, size_t position,
                           struct cc_archive_difference *difference)
{
    *difference = (struct cc_archive_difference){0};
    if (!index || position >= index->count)
        return false;
    const size_t *offsets = index->offsets.data;
    const char *record = (const char *)index->records.data + offsets[position];
    if ((*record & KIND_MASK) != DIFF_ROW || !(*record & ORIGINAL))
        return false;
    struct key key = get_key(index, record);
    const char *tag = key.values + sizeof(uint64_t);
    if (*tag < 1 || *tag > CC_DIFF_CATEGORIES || tag[1])
        return false;
    difference->category = *tag - 1;
    difference->uuid = key.id;
    difference->path = key.name;
    difference->destination = tag + 2;
    memcpy(&difference->bytes, key.values, sizeof(difference->bytes));
    return true;
}

char *cc_usage_index_row(const struct cc_usage_index *index, size_t position)
{
    if (!index || position >= index->count)
        return NULL;
    const size_t *offsets = index->offsets.data;
    const char *record = (const char *)index->records.data + offsets[position];
    struct key key = get_key(index, record);
    enum kind kind = *record & KIND_MASK;
    size_t count = kind == MATCH_ROW || kind == DIFF_ROW ? 1 : kind == BUCKET_ROW ? 3 : kind == EXTENDED_ROW ? 5 :
                   kind == DIRECTORY_ROW ? 6 : 2;
    uint64_t v[6] = {0};
    memcpy(v, key.values, count * sizeof(*v));
    const char *origin = *record & ORIGINAL ? key.values + count * sizeof(*v) : "";
    const char *path = *origin ? origin + strlen(origin) + 1 : "";
    /* At most six 20-digit unsigned values, two UUIDs and the fixed
     * delimiters. Each raw path byte can expand to three wire bytes. */
    size_t bytes = index->prefix_size + strlen(key.name) + strlen(path);
    if (bytes > (SIZE_MAX - 256) / 3)
        return NULL;
    char *result = malloc(256 + bytes * 3);
    if (!result)
        return NULL;
    char *p = result;
    if (kind == DIFF_ROW) {
        p += sprintf(p, "diff\t%s\t%s\t", cc_archive_category_key(*origin - 1), key.id);
        p = encode(p, key.name);
        *p++ = '\t';
        p = encode(p, path);
        sprintf(p, "\t%" PRIu64, v[0]);
    } else if (kind == MATCH_ROW) {
        p += sprintf(p, "match\t%s\t", key.id);
        p = encode(p, key.name);
        sprintf(p, "\t%" PRIu64, v[0]);
    } else if (kind == BUCKET_ROW || kind == EXTENDED_ROW) {
        p += sprintf(p, "bucket\t");
        p = encode(p, key.name);
        p += sprintf(p, "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64, v[0], v[1], v[2]);
        if (kind == EXTENDED_ROW)
            sprintf(p, "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64, v[0] - v[2] - v[3], v[4], v[3]);
    } else {
        bool dir = kind == DIRECTORY_ROW;
        p += sprintf(p, "node\t1\t%s\t%s\t", dir ? "dir" : "file", key.id);
        if (index->prefix)
            p = encode(p, index->prefix);
        p = encode(p, key.name);
        p += sprintf(p, "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%s\t",
                     v[1], dir ? v[2] : UINT64_C(1), dir ? v[3] : kind == FILE_ROW ? v[1] : 0,
                     dir ? v[4] : kind == UNKNOWN_ROW ? v[1] : 0, v[5], origin);
        encode(p, path);
    }
    return result;
}
