#include "directory.h"
#include "../transfer/unsecured.h"
#include "search.h"
#include "selection.h"
#include "internal.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum column {
    by_name,
    by_size,
    by_mtime,
    by_btime,
    by_mode,
    by_status,
    by_paths,
    by_sources,
    by_plan
};

/* Row offsets are valid only for this UUID/publication and sibling range.
 * A checked order retains the scope and summary, never a catalog or an
 * archive descriptor. It can only be reused by an explicit continuation. */
struct cc_directory_index {
    char uuid[37], token[37], snapshot[65];
    uint64_t first;
    uint32_t total, count, folders;
    uint32_t *rows;
    struct cc_folder_order *order;
    enum column column;
    bool reverse, eligible, unsecured;
    char *target, *folder;
    uint64_t hidden, uncertain;
    char proof[65];
    char filter[];
};

static int parse_order(const char *order, enum column *column, bool *reverse, struct cc_error *err)
{
    static const char *const names[] = {"name",   "size",  "mtime",   "btime", "mode",
                                        "status", "paths", "sources", "plan"};
    if (!*order)
        order = "name";
    *reverse = *order == '-';
    if (*reverse)
        ++order;
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        if (!strcmp(order, names[i])) {
            *column = (enum column)i;
            return 0;
        }
    }
    return cc_fail(err, "Unknown directory sort column");
}

static void release_index(struct cc_directory_index *index)
{
    if (index) {
        free(index->rows);
        free(index->order);
        free(index->target);
        free(index->folder);
    }
    free(index);
}

void cc_directory_clear(struct cc_directory_cache *cache)
{
    if (cache) {
        release_index(cache->last);
        cache->last = NULL;
        cc_search_index_clear(cache->results);
        cache->results = NULL;
        cc_folder_index_clear(cache->ranking);
        cc_folder_index_clear(cache->comparison);
        cache->ranking = cache->comparison = NULL;
    }
}

static int cancelled(struct cc_error *err)
{
    return cc_fail(err, "Directory query cancelled");
}

/* Stable least-significant-byte passes preserve the catalog's bytewise
 * basename order on equal numeric keys in either direction. A first pass
 * finds varying bytes, so e.g. coverage needs at most one scatter. */
static int radix(uint32_t *rows, uint32_t *work, size_t count, const uint64_t *keys,
                 const uint32_t *ordinals, struct cc_error *err)
{
    if (count < 2)
        return 0;
    uint64_t varying = 0;
    uint64_t first = ordinals ? ordinals[rows[0]] : keys[rows[0]];
    for (size_t i = 1; i < count; ++i) {
        if (!(i & 4095) && cc_cancelled)
            return cancelled(err);
        varying |= first ^ (ordinals ? ordinals[rows[i]] : keys[rows[i]]);
    }

    uint32_t *in = rows, *out = work;
    for (unsigned shift = 0; varying; varying >>= 8, shift += 8) {
        if (!(varying & 255))
            continue;
        size_t positions[256] = {0};
        for (size_t i = 0; i < count; ++i) {
            if (!(i & 4095) && cc_cancelled)
                return cancelled(err);
            uint64_t key = ordinals ? ordinals[in[i]] : keys[in[i]];
            positions[(key >> shift) & 255]++;
        }
        size_t next = 0;
        for (size_t i = 0; i < 256; ++i) {
            size_t n = positions[i];
            positions[i] = next;
            next += n;
        }
        for (size_t i = 0; i < count; ++i) {
            if (!(i & 4095) && cc_cancelled)
                return cancelled(err);
            uint64_t key = ordinals ? ordinals[in[i]] : keys[in[i]];
            out[positions[(key >> shift) & 255]++] = in[i];
        }
        uint32_t *swap = in;
        in = out;
        out = swap;
    }
    if (in != rows)
        memcpy(rows, in, count * sizeof(*rows));
    return 0;
}

/* Signed times become unsigned sort keys without subtraction or negating
 * INT64_MIN. Zero is reserved for unknown birth times, always sorted last. */
static uint64_t time_key(int64_t t, bool birth, bool reverse)
{
    if (birth && !t)
        return UINT64_MAX;
    uint64_t rank = (uint64_t)t ^ (UINT64_C(1) << 63);
    if (reverse)
        rank = ~rank;
    if (birth && ((t > 0) != reverse))
        --rank;
    return rank;
}

static uint64_t status_key(const struct cc_entry *e)
{
    unsigned state;
    if (e->kind == CC_DIR)
        state = 5;
    else if (e->kind == CC_LINK)
        state = 2;
    else if (e->kind == CC_SPECIAL)
        state = 1;
    else if (!e->verified)
        state = 0;
    else
        state = e->key.size ? 4 : 3;
    return 2 * state + !(e->meta_flags & CC_META_PARTIAL);
}

/* A sparse query seeks directly into each other catalog. When the query
 * covers a large share of its groups, advance one cursor monotonically.
 * The crossover only chooses a traversal, never the equality rule. */
struct group_cursor {
    struct cc_group current;
    uint64_t next;
};

static int occurrences(struct cc_source *s, struct group_cursor *cursor, size_t distinct,
                       const struct cc_key *key, uint64_t *paths, struct cc_error *err)
{
    if (s->info->groups > 8 * (uint64_t)distinct) {
        struct cc_group group;
        int rc = cc_find(s->catalog, key, &group, err);
        if (!rc)
            *paths += group.count;
        return rc;
    }
    for (;;) {
        if (cursor->next) {
            const struct cc_group *g = &cursor->current;
            int order = memcmp(g->key.sha512, key->sha512, sizeof(key->sha512));
            if (order > 0)
                return 1;
            if (!order) {
                if (g->key.size != key->size)
                    return cc_fail(err, "Length mismatch for the same SHA-512");
                *paths += g->count;
                return 0;
            }
        }
        if (cursor->next == s->info->groups)
            return 1;
        if (cc_cancelled)
            return cancelled(err);
        if (cc_group(s->catalog, cursor->next++, &cursor->current, err))
            return -1;
    }
}

/* Walk only the requested source's selected digest groups, in catalog
 * order. A local ordinal is never used in another catalog. Consult the
 * entire key once per distinct group and validate every referenced size. */
static int content_keys(struct cc_project *p, int id, struct cc_directory_index *index,
                        uint32_t *ordinals, uint32_t *work, uint64_t *keys, struct cc_error *err)
{
    uint32_t *ordered = malloc(index->count * sizeof(*ordered));
    if (!ordered)
        return cc_fail(err, "Cannot allocate group traversal");
    size_t count = 0;
    for (size_t i = index->folders; i < index->count; ++i) {
        uint32_t row = index->rows[i];
        if (ordinals[row] != UINT32_MAX)
            ordered[count++] = row;
    }
    int rc = radix(ordered, work, count, NULL, ordinals, err);
    struct group_cursor *cursor = NULL;
    size_t distinct = 0;
    if (!rc && count && index->column != by_plan && p->count > 1) {
        cursor = calloc(p->count, sizeof(*cursor));
        if (!cursor)
            rc = cc_fail(err, "Cannot allocate directory cursors");
        for (size_t i = 0; i < count && !rc; ++i) {
            if (!(i & 4095) && cc_cancelled)
                rc = cancelled(err);
            distinct += !i || ordinals[ordered[i]] != ordinals[ordered[i - 1]];
        }
    }
    struct cc_group group = {0};
    uint64_t value = 0;
    for (size_t i = 0; i < count && !rc; ++i) {
        if (cc_cancelled) {
            rc = cancelled(err);
            break;
        }
        if (i && !(i & 262143) && cc_active_job && cc_active_job->progress)
            cc_progress("Ranking directory %zu of %zu\n", i, count);
        uint32_t row = ordered[i];
        if (!i || ordinals[row] != group.index) {
            if (cc_group(p->sources[id].catalog, ordinals[row], &group, err)) {
                rc = cc_fail(err, "Invalid directory group reference");
                break;
            }
            if (index->column == by_plan) {
                struct cc_entry e = {.kind = CC_FILE, .verified = true, .key = group.key};
                value = cc_covered(p, &e, id);
            } else {
                uint64_t paths = group.count, sources = 1;
                for (size_t k = 0; k < p->count; ++k) {
                    if (k == (size_t)id || !p->sources[k].catalog)
                        continue;
                    int found =
                        occurrences(&p->sources[k], &cursor[k], distinct, &group.key, &paths, err);
                    if (found < 0) {
                        rc = -1;
                        break;
                    }
                    if (!found)
                        ++sources;
                }
                value = index->column == by_paths ? paths : sources;
            }
        }
        if (keys[row] != group.key.size) {
            rc = cc_fail(err, "Length mismatch in directory group");
            break;
        }
        keys[row] = index->reverse ? ~value : value;
    }
    free(cursor);
    free(ordered);
    return rc;
}

static void hide(struct cc_unsecured *view, uint64_t row)
{
    if (view && view->mask && row < view->mask->rows)
        view->mask->hidden[row / 8] |= 1u << (row % 8);
}

/* An ordinary filter stops at the first qualifying child. A live check
 * visits all matching subtrees to give the folder, charts and reports the
 * same point-in-time selection. Each frame retains just a sibling range. */
int cc_filtered_entry(struct cc_project *p, int id, const struct cc_entry *root,
                      struct cc_unsecured *view, struct cc_error *err)
{
    struct span {
        uint64_t first, remaining, row;
        bool included;
    } *stack = NULL;
    struct cc_catalog *catalog = p->sources[id].catalog;
    size_t depth = 0, capacity = 0;
    struct cc_entry child = {0};
    const struct cc_entry *entry = root;
    int result = -1;
    for (;;) {
        if (cc_cancelled) {
            cancelled(err);
            break;
        }
        bool included = false, descend = false;
        if (!cc_rejected(p, id, entry->path)) {
            if (entry->kind == CC_FILE) {
                included = view ? !cc_secured(view, entry)
                                : entry->verified && !cc_covered(p, entry, id);
            } else if (entry->kind == CC_DIR) {
                struct span children = {.row = entry->row};
                if (cc_children(catalog, entry->path, &children.first, &children.remaining, err))
                    break;
                if (!children.remaining) {
                    included = !(view ? cc_secured(view, entry) : cc_covered(p, entry, id));
                } else {
                    if (depth == capacity) {
                        size_t next = capacity ? capacity * 2 : 8;
                        struct span *grown = realloc(stack, next * sizeof(*stack));
                        if (!grown) {
                            cc_fail(err, "Cannot allocate directory traversal");
                            break;
                        }
                        stack = grown;
                        capacity = next;
                    }
                    stack[depth++] = children;
                    descend = true;
                }
            }
        }
        if (!descend) {
            if (included && (!view || !view->index)) {
                result = 1;
                break;
            }
            if (!included)
                hide(view, entry->row);
            while (depth) {
                struct span *frame = &stack[depth - 1];
                frame->included |= included;
                if (frame->remaining)
                    break;
                included = frame->included;
                if (!included)
                    hide(view, frame->row);
                --depth;
            }
            if (!depth) {
                result = included;
                break;
            }
        }
        cc_entry_clear(&child);
        struct span *frame = &stack[depth - 1];
        --frame->remaining;
        if (cc_row(catalog, frame->first++, &child, err))
            break;
        entry = &child;
    }
    cc_entry_clear(&child);
    free(stack);
    return result;
}

static int build_index(struct cc_project *p, int id, struct cc_directory_index *index,
                       struct cc_unsecured *view, struct cc_error *err)
{
    const struct cc_source *s = &p->sources[id];
    enum column column = index->column;
    const size_t n = index->total;
    if (!n)
        return 0;
    if (column == by_name && !index->eligible && !*index->filter) {
        index->count = n;
        return cc_folder_order(s->catalog, index->first, index->total, &index->order,
                               &index->folders, err);
    }

    bool content = column == by_paths || column == by_sources || column == by_plan;
    uint64_t *keys = column == by_name ? NULL : malloc(n * sizeof(*keys));
    uint32_t *ordinals = content ? malloc(n * sizeof(*ordinals)) : NULL;
    uint32_t *work = NULL;
    int rc = -1;
    index->rows = malloc(n * sizeof(*index->rows));
    if (!index->rows || (column != by_name && !keys) || (content && !ordinals))
        goto oom;
    size_t files = n;
    for (size_t i = 0; i < n; ++i) {
        if (cc_cancelled) {
            cancelled(err);
            goto done;
        }
        if (i && !(i & 262143) && cc_active_job && cc_active_job->progress)
            cc_progress("Reading directory %zu of %zu\n", i, n);
        struct cc_entry e;
        if ((index->eligible ? cc_row : cc_row_meta)(s->catalog, index->first + i, &e, err)) {
            goto done;
        }
        const char *base = strrchr(e.path, '/');
        if (*index->filter && !strstr(base ? base + 1 : e.path, index->filter)) {
            cc_entry_clear(&e);
            continue;
        }
        if (index->eligible) {
            int pending = cc_filtered_entry(p, id, &e, view, err);
            if (pending <= 0) {
                cc_entry_clear(&e);
                if (pending < 0) {
                    goto done;
                }
                continue;
            }
        }
        bool folder = e.kind == CC_DIR;
        if (folder)
            index->rows[index->folders++] = i;
        else
            index->rows[--files] = i;
        if (content) {
            ordinals[i] = UINT32_MAX;
            if (e.verified && e.key.size) {
                if (cc_group_ref(s->catalog, e.row, &ordinals[i], err)) {
                    cc_entry_clear(&e);
                    goto done;
                }
                keys[i] = e.key.size;
            } else {
                uint64_t value = column == by_plan ? cc_covered(p, &e, id) : e.verified;
                keys[i] = index->reverse ? ~value : value;
            }
        } else if (column == by_size || column == by_mode || column == by_status) {
            uint64_t value = e.key.size;
            if (column == by_mode)
                value = e.mode & 07777;
            if (column == by_status)
                value = status_key(&e);
            keys[i] = index->reverse ? ~value : value;
        } else if (column == by_mtime || column == by_btime) {
            bool birth = column == by_btime;
            keys[i] = time_key(birth ? e.btime_ns : e.mtime_ns, birth, index->reverse);
        }
        cc_entry_clear(&e);
    }

    /* Directories grew from the front, other entries from the back. Restore
     * ascending names in the second partition, then remove unmatched slots. */
    for (size_t i = 0; i < (n - files) / 2; ++i) {
        uint32_t swap = index->rows[files + i];
        index->rows[files + i] = index->rows[n - 1 - i];
        index->rows[n - 1 - i] = swap;
    }
    index->count = index->folders + n - files;
    memmove(index->rows + index->folders, index->rows + files, (n - files) * sizeof(*index->rows));
    if (!index->count) {
        free(index->rows);
        index->rows = NULL;
    } else if (index->count < n) {
        uint32_t *shorter = realloc(index->rows, index->count * sizeof(*index->rows));
        if (shorter)
            index->rows = shorter;
    }
    if (keys && index->count > 1) {
        work = malloc(index->count * sizeof(*work));
        if (!work)
            goto oom;
        if (content && content_keys(p, id, index, ordinals, work, keys, err))
            goto done;
        if (radix(index->rows, work, index->folders, keys, NULL, err) ||
            radix(index->rows + index->folders, work, index->count - index->folders, keys, NULL,
                  err))
            goto done;
    }
    rc = 0;
    goto done;
oom:
    cc_fail(err, "Cannot allocate directory order");
done:
    free(keys);
    free(ordinals);
    free(work);
    return rc;
}

/* Resolve the focused path in this publication before paging. Within each
 * name partition, sibling rows are monotone even with a filter. Other sorts
 * have an explicit in-memory order so finding a rank needs no catalog walk. */
static int focus_page(struct cc_catalog *catalog, const struct cc_directory_index *index,
                      const char *path, bool reverse, uint64_t limit, uint64_t *offset,
                      struct cc_error *err)
{
    struct cc_entry entry;
    int rc = cc_lookup(catalog, path, &entry, err);
    if (rc)
        return rc < 0 ? rc : 0;
    uint64_t row = entry.row - index->first;
    uint32_t first = entry.kind == CC_DIR ? 0 : index->folders;
    uint32_t end = entry.kind == CC_DIR ? index->folders : index->count;
    cc_entry_clear(&entry);
    if (row >= index->total)
        return 0;
    uint32_t lo = first, hi = end;
    while (lo < hi) {
        if (cc_cancelled)
            return cancelled(err);
        uint32_t at = index->column == by_name ? lo + (hi - lo) / 2 : lo;
        uint32_t found = index->rows ? index->rows[at] : cc_sibling_row(index->order, at);
        if (found == row) {
            if (index->column == by_name && reverse)
                at = first + (end - 1 - at);
            *offset = at - at % limit;
            break;
        }
        if (index->column == by_name && found > row)
            hi = at;
        else
            lo = at + 1;
    }
    return 0;
}

int cc_directory_scope(struct cc_project *p, int id, bool eligible, const char *target,
                       const char *path, const char *order, const char *filter, uint64_t offset,
                       uint64_t limit, struct cc_error *err)
{
    enum column column = by_name;
    bool reverse = false;
    if (id < 0 || (size_t)id >= p->count || !p->sources[id].catalog)
        return cc_fail(err, "Locate the source catalog before browsing");
    if (cc_cancelled)
        return cancelled(err);
    if (parse_order(order, &column, &reverse, err))
        return -1;

    const struct cc_source *source = &p->sources[id];
    uint64_t first, total;
    int rc = cc_children(source->catalog, path, &first, &total, err);
    if (rc)
        return rc < 0 ? rc : cc_fail(err, "Cannot read directory");
    if (total > UINT32_MAX || total > SIZE_MAX / sizeof(uint64_t))
        return cc_fail(err, "Directory exceeds addressable row count");
    bool live = target && *target;
    struct cc_unsecured check = {.state = "not-checked"};
    if (target)
        eligible = true;
    struct cc_directory_cache *cache = cc_active_job ? cc_active_job->directory : NULL;
    const struct cc_directory_cache *checked = cc_active_job ? cc_active_job->checked_directory : NULL;
    struct cc_directory_index *index = checked ? checked->last : cache ? cache->last : NULL;
    bool ordered_reverse = (live || column != by_name) && reverse;
    /* Scrolling a checked view must never mix observations even when two
     * independent destination checks would return the same row count. */
    bool match = index && index->first == first && index->total == total &&
                 index->column == column && index->eligible == eligible &&
                 index->unsecured == (target != NULL) && index->reverse == ordered_reverse &&
                 !strcmp(index->filter, filter) && !strcmp(index->uuid, source->uuid) &&
                 !strcmp(index->token, source->info->token) &&
                 ((!eligible && column < by_paths) || !strcmp(index->snapshot, p->snapshot));
    if (checked) {
        if (!live || !match || !index->target || strcmp(index->target, target) ||
            strcmp(index->folder, path) || !cc_active_job->listing)
            return cc_fail(err, "Checked folder changed. Refresh Files to check again.");
        check.state = *index->proof ? "checked" : "unavailable";
        check.verified = index->hidden;
        check.uncertain = index->uncertain;
        memcpy(check.token, index->proof, sizeof(check.token));
    } else if (match && !live && !index->target) {
        cache->hits++;
    } else {
        index = calloc(1, sizeof(*index) + strlen(filter) + 1);
        if (!index)
            return cc_fail(err, "Cannot allocate directory view");
        memcpy(index->uuid, source->uuid, 37);
        memcpy(index->token, source->info->token, 37);
        memcpy(index->snapshot, p->snapshot, sizeof(index->snapshot));
        strcpy(index->filter, filter);
        index->first = first;
        index->total = total;
        index->column = column;
        index->reverse = ordered_reverse;
        index->eligible = eligible;
        index->unsecured = target != NULL;
        if (live) {
            if (cache) {
                index->target = strdup(target);
                index->folder = strdup(path);
                if (!index->target || !index->folder) {
                    release_index(index);
                    return cc_fail(err, "Cannot retain checked folder");
                }
            }
            cc_unsecured_open(&check, p, id, target);
        }
        int failed = build_index(p, id, index, target ? &check : NULL, err);
        if (!cc_unsecured_close(&check) && !cc_cancelled && !failed) {
            /* The target disappeared or changed. Remove all prior hints. */
            free(index->rows);
            index->rows = NULL;
            index->count = index->folders = 0;
            check = (struct cc_unsecured){.state = "unavailable"};
            failed = build_index(p, id, index, &check, err);
        }
        if (failed || cc_cancelled) {
            release_index(index);
            return cc_cancelled ? cancelled(err) : -1;
        }
        if (cache) {
            index->hidden = check.verified;
            index->uncertain = check.uncertain;
            memcpy(index->proof, check.token, sizeof(index->proof));
            cc_directory_clear(cache);
            cache->last = index;
            cache->builds++;
        }
    }
    const char *focus = cc_active_job ? cc_active_job->focus : NULL;
    if (limit && focus && cc_valid_path(focus) && index->count &&
        focus_page(source->catalog, index, focus, reverse, limit, &offset, err)) {
        if (!cache && !checked)
            release_index(index);
        return -1;
    }
    if (limit && offset >= index->count)
        offset = index->count ? (index->count - 1) / limit * limit : 0;
    if (cc_active_job && cc_active_job->listing) {
        struct cc_listing *list = cc_active_job->listing;
        list->matches = index->count;
        list->total = index->total;
        list->offset = offset;
        list->partial = p->missing != 0;
        list->ready = true;
        if (target) {
            list->proof = !strcmp(check.state, "checked")       ? CC_LIST_CHECKED
                          : !strcmp(check.state, "unavailable") ? CC_LIST_UNAVAILABLE
                                                               : CC_LIST_UNCHECKED;
            list->hidden = check.verified;
            list->uncertain = check.uncertain;
            memcpy(list->token, check.token, sizeof(list->token));
        }
    } else {
        fprintf(cc_output(), "page\t%u\t%u\t%" PRIu64, index->count, index->total, offset);
        if (target)
            fprintf(cc_output(), "\tunsecured\t%s\t%" PRIu64 "\t%" PRIu64 "\t%s", check.state,
                    check.verified, check.uncertain, *check.token ? check.token : "none");
        fputc('\n', cc_output());
    }
    for (uint64_t i = offset; i < index->count && i - offset < limit; ++i) {
        if (cc_cancelled) {
            rc = cancelled(err);
            break;
        }
        uint64_t at = i;
        if (column == by_name && reverse)
            at = i < index->folders ? index->folders - 1 - i
                                    : index->folders + (uint64_t)index->count - 1 - i;
        struct cc_entry entry;
        uint32_t row = index->rows ? index->rows[at] : cc_sibling_row(index->order, (uint32_t)at);
        if (row >= index->total) {
            rc = cc_fail(err, "Invalid sibling rank in directory");
            break;
        }
        rc = cc_row(source->catalog, first + row, &entry, err);
        if (rc) {
            if (rc > 0)
                rc = cc_fail(err, "Invalid directory row");
            break;
        }
        if ((entry.kind == CC_DIR) != (at < index->folders)) {
            cc_entry_clear(&entry);
            rc = cc_fail(err, "Directory index disagrees with visible row");
            break;
        }
        rc = print_row(p, id, &entry, err);
        cc_entry_clear(&entry);
        if (rc)
            break;
    }
    if (!cache && !checked)
        release_index(index);
    return rc;
}

int cc_directory(struct cc_project *p, int id, const char *path, const char *order,
                 const char *filter, uint64_t offset, uint64_t limit, struct cc_error *err)
{
    return cc_directory_scope(p, id, false, NULL, path, order, filter, offset, limit, err);
}
