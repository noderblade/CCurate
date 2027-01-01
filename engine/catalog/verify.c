#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "private.h"
#include "ccurate/embedded.h"

#include <stdlib.h>

/* Scan each page in order. A row -> group table replaces a random seek per
 * occurrence while preserving a strict bijection in both directions. */
static int verify_groups(struct cc_catalog *c, uint32_t *seen, uint64_t *sizes,
                         struct cc_error *err)
{
    struct cc_group prior = {0};
    uint64_t bytes = 0, posts = 0;
    for (uint32_t i = 0; i < c->info.groups; ++i) {
        struct cc_group g;
        if (cc_cancelled || cc_group(c, i, &g, err)) {
            return cc_fail(err, "Cannot verify content group %u", i);
        }
        if ((i && memcmp(prior.key.sha512, g.key.sha512, 64) >= 0) ||
            (!(i % 56) && memcmp(c->fences + 8 * (i / 56), g.key.sha512, 8)) ||
            g.key.size > UINT64_MAX - bytes) {
            return cc_fail(err, "Digest order, length or fence mismatch at %u", i);
        }
        bytes += g.key.size;
        sizes[i] = g.key.size;
        prior = g;
        bool posted = g.count > 1 || g.key.size > UINT32_MAX;
        if (posted) {
            posts += g.key.size > UINT32_MAX ? 3 : g.count > 2 ? 1 : 0;
            if (g.locator != (1ull << 32) + posts) {
                return cc_fail(err, "Invalid posting offset at %u", i);
            }
        } else if (g.locator >> 32) {
            return cc_fail(err, "Invalid singleton at %u", i);
        }
        uint32_t last = 0;
        for (uint64_t nth = 0; nth < g.count; ++nth) {
            uint32_t id = (uint32_t)g.locator;
            if (posted) {
                const uint8_t *p = cc_page_read(c, CC_POST, posts++, err);
                if (!p) {
                    return -1;
                }
                id = cc_get32(p);
            }
            if (id >= c->info.rows || seen[id] != CC_ROW_NONE || (nth && id <= last)) {
                return cc_fail(err, "Invalid occurrence %u in group %u", id, i);
            }
            seen[id] = i;
            last = id;
        }
    }
    if (bytes != c->info.unique_bytes || posts != c->disk.section[CC_POST].count) {
        return cc_fail(err, "Unique bytes or posting count mismatch");
    }
    return 0;
}

static int verify_rows(struct cc_catalog *c, const uint32_t *seen, const uint64_t *sizes,
                       struct cc_error *err)
{
    uint64_t files = 0, dirs = 0, empty = 0, unverified = 0, bytes = 0;
    uint64_t partial = 0, issues = 0;
    uint64_t cursor = c->disk.root_count;
    uint32_t last = CC_ROW_NONE, parent_end = c->disk.root_count;
    char *name = NULL;
    int rc = -1;
    for (uint32_t i = 0; i < c->info.rows; ++i) {
        struct cc_entry e;
        uint32_t parent;
        if (cc_cancelled) {
            cc_fail(err, "Verification cancelled");
            goto done;
        }
        if (cc_read_entry(c, i, &e, &parent, err)) {
            goto done;
        }
        partial += !!(e.meta_flags & CC_META_INCOMPLETE);
        issues += (e.meta_flags & CC_META_INCOMPLETE) || (e.kind == CC_FILE && !e.verified);
        bool valid = (i < c->disk.root_count) == (parent == CC_ROW_NONE) &&
                     (last == CC_ROW_NONE || parent >= last) &&
                     (last != parent || !name || strcmp(name, e.path) < 0);
        if (!(i % CC_FRAME)) {
            uint8_t prefix[CC_PREFIX];
            cc_prefix(prefix, e.path, strlen(e.path));
            valid = valid && !memcmp(c->names + i / CC_FRAME * CC_PREFIX, prefix, CC_PREFIX);
        }
        free(name);
        name = e.path;
        free(e.metadata);
        if (parent != last) {
            valid = valid && i == parent_end;
            const uint8_t *p = cc_page_read(c, CC_REF, parent, err);
            if (!p) {
                goto done;
            }
            uint32_t start = cc_get32(p), count = cc_get32(p + 4);
            valid = valid && i == start && count > 0;
            parent_end = start + count;
            last = parent;
        }
        valid = valid && i < parent_end;
        const uint8_t *ref = cc_page_read(c, CC_REF, i, err);
        if (!ref) {
            goto done;
        }
        uint32_t id = cc_get32(ref), n = cc_get32(ref + 4);
        if (e.kind == CC_DIR) {
            dirs++;
            /* Empty folders keep the builder's canonical row + 1 marker.
             * The bounded folder-first index relies on this invariant. */
            valid = valid && id > i && (uint64_t)id + n <= c->info.rows &&
                    id == (n ? cursor : i + 1) && seen[i] == CC_ROW_NONE;
            cursor += n;
        } else {
            valid = valid && !n && seen[i] == id;
            if (e.kind == CC_FILE) {
                files++;
                empty += e.verified && !e.key.size;
                unverified += !e.verified;
                valid = valid && e.key.size <= UINT64_MAX - bytes;
                bytes += e.key.size;
            }
            if (e.verified && e.key.size) {
                valid = valid && id < c->info.groups && sizes[id] == e.key.size;
            } else {
                valid = valid && id == CC_ROW_NONE;
            }
        }
        if (!valid) {
            cc_fail(err, "Invalid directory range or group link at row %u", i);
            goto done;
        }
    }
    if (files != c->info.files || dirs != c->info.dirs || bytes != c->info.logical_bytes ||
        partial != c->info.metadata_partial || issues != c->info.issues ||
        empty != c->info.empty || unverified != c->info.unverified || cursor != c->info.rows) {
        cc_fail(err, "Catalog aggregate mismatch");
        goto done;
    }
    rc = 0;
done:
    free(name);
    return rc;
}

int cc_verify_body(struct cc_catalog *c, struct cc_error *err)
{
    uint64_t pos = CC_PAGE + c->disk.strings;
    for (uint64_t i = 0; i < c->disk.section[CC_DATA].count; i++) {
        const uint8_t *p = cc_page_read(c, CC_DATA, i, err);
        if (!p || cc_get64(p) != pos) {
            return cc_fail(err, "Noncontiguous catalog frame %llu", (unsigned long long)i);
        }
        pos += cc_get32(p + 12);
    }
    uint8_t padding[CC_PAGE] = {0}, zero[CC_PAGE] = {0};
    size_t n = (CC_PAGE - pos % CC_PAGE) % CC_PAGE;
    if (pos != c->disk.end_frames || cc_read_at(c->fd, padding, n, pos, err) ||
        memcmp(padding, zero, n)) {
        return cc_fail(err, "Invalid frame length or alignment padding");
    }
    uint32_t *seen = malloc((c->info.rows + 1) * sizeof(*seen));
    uint64_t *sizes = malloc((c->info.groups + 1) * sizeof(*sizes));
    int rc = -1;
    if (!seen || !sizes) {
        cc_fail(err, "Cannot allocate catalog verification tables");
    } else {
        memset(seen, 0xff, c->info.rows * sizeof(*seen));
        if (!verify_groups(c, seen, sizes, err)) {
            rc = verify_rows(c, seen, sizes, err);
        }
    }
    free(seen);
    free(sizes);
    return rc;
}
