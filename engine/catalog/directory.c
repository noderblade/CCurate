/* Sibling names are already sorted on disk. A compact rank index gives
 * folder-first order without decompressing every name or retaining the
 * four-byte row number of each sibling. No catalog handle is retained. */
#include "private.h"
#include <stdlib.h>

enum { BLOCK = 512 };
struct block {
    uint32_t before;
    uint8_t folders[BLOCK / 8];
};
struct cc_folder_order {
    uint32_t count, folders;
    struct block blocks[];
};

/* A nonempty directory has a child count. An empty directory points one
 * past itself. Only a file whose local digest ordinal happens to equal
 * row + 1 can share this encoding. The entry resolves that ambiguity. */
static int is_folder(struct cc_catalog *c, uint32_t row, const uint8_t *ref, struct cc_error *err)
{
    uint32_t id = cc_get32(ref), children = cc_get32(ref + 4);
    if (children)
        return id > row && (uint64_t)id + children <= c->info.rows
                   ? 1
                   : cc_fail(err, "Invalid child range at row %u", row);
    if (id != row + 1)
        return id == CC_ROW_NONE || id < c->info.groups
                   ? 0
                   : cc_fail(err, "Invalid sibling reference at row %u", row);
    if (id >= c->info.groups)
        return 1;
    struct cc_entry entry = {0};
    uint32_t parent;
    if (cc_read_entry(c, row, &entry, &parent, err))
        return -1;
    int folder = entry.kind == CC_DIR;
    if (!folder && (entry.kind != CC_FILE || !entry.verified || !entry.key.size))
        folder = cc_fail(err, "Invalid file reference at row %u", row);
    cc_entry_clear(&entry);
    return folder;
}

int cc_folder_order(struct cc_catalog *c, uint64_t first, uint32_t count,
                    struct cc_folder_order **out, uint32_t *folders, struct cc_error *err)
{
    *out = NULL;
    *folders = 0;
    if (first > c->info.rows || count > c->info.rows - first)
        return cc_fail(err, "Sibling range outside the catalog");
    if (!count || !c->info.dirs || c->info.rows == c->info.dirs) {
        *folders = c->info.dirs ? count : 0;
        return 0;
    }
    size_t blocks = (size_t)cc_div_up(count, BLOCK);
    struct cc_folder_order *order = calloc(1, sizeof(*order) + blocks * sizeof(struct block));
    if (!order)
        return cc_fail(err, "Cannot allocate folder order");
    order->count = count;
    const unsigned slots = cc_slots(CC_REF);
    for (uint32_t i = 0; i < count;) {
        if (cc_cancelled) {
            cc_fail(err, "Directory query cancelled");
            goto failed;
        }
        if (cc_active_job && cc_active_job->progress && i && i % 262144 < slots)
            cc_progress("Reading folder references %u of %u\n", i, count);
        const uint8_t *ref = cc_page_read(c, CC_REF, first + i, err);
        if (!ref)
            goto failed;
        uint32_t left = slots - (first + i) % slots;
        if (left > count - i)
            left = count - i;
        for (; left; --left, ++i, ref += 8) {
            struct block *block = order->blocks + i / BLOCK;
            unsigned offset = i % BLOCK;
            if (!offset)
                block->before = order->folders;
            int folder = is_folder(c, (uint32_t)first + i, ref, err);
            if (folder < 0)
                goto failed;
            if (folder) {
                ++order->folders;
                block->folders[offset / 8] |= 1u << (offset % 8);
            }
        }
    }
    *folders = order->folders;
    if (!*folders || *folders == count)
        free(order);
    else
        *out = order;
    return 0;
failed:
    free(order);
    return -1;
}

/* Rank is in folder-first order. The caller has already reversed each
 * partition if needed. Find the last block not beyond the requested rank. */
uint32_t cc_sibling_row(const struct cc_folder_order *order, uint32_t rank)
{
    if (!order)
        return rank;
    if (rank >= order->count)
        return UINT32_MAX;
    bool folder = rank < order->folders;
    if (!folder)
        rank -= order->folders;
    uint32_t lo = 0, hi = (uint32_t)cc_div_up(order->count, BLOCK);
    while (lo + 1 < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        uint32_t before = order->blocks[mid].before;
        if ((folder ? before : mid * BLOCK - before) <= rank)
            lo = mid;
        else
            hi = mid;
    }
    const struct block *block = order->blocks + lo;
    uint32_t base = lo * BLOCK;
    rank -= folder ? block->before : base - block->before;
    for (uint32_t i = 0; i < BLOCK && base + i < order->count; ++i) {
        bool marked = (block->folders[i / 8] & (1u << (i % 8))) != 0;
        if (marked == folder) {
            if (!rank)
                return base + i;
            --rank;
        }
    }
    return UINT32_MAX;
}
