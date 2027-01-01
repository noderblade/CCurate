/* Files can be planned, recorded and even complete in a job checkpoint
 * without being verified at the destination. Only a current observation
 * of a settled placement with the matching original can hide that path. */
#include "unsecured.h"
#include "internal.h"

#ifndef _WIN32
struct original {
    const struct cc_entry *entry;
    size_t operation;
};

struct cc_proof_index {
    struct cc_book book;
    struct original *origins;
    size_t n;
    uint8_t *observations;
};

static int compare_path(const void *a, const void *b)
{
    const struct original *x = a, *y = b;
    return strcmp(x->entry->path, y->entry->path);
}

static void release(struct cc_proof_index *index)
{
    cc_book_close(&index->book);
    free(index->origins);
    free(index->observations);
    free(index);
}

/* Index just the selected source's original paths. A byte match alone
 * cannot establish that an empty file, folder or a particular alias has
 * a verified output with a provenance record. */
static bool load(struct cc_proof_index *index, const char *uuid)
{
    struct cc_book *book = &index->book;
    size_t n = 0;
    for (size_t i = 0; i < book->count; ++i) {
        const struct cc_placement *item = &book->ops[i].item;
        for (size_t j = 0; j < item->count; ++j) {
            if (!strcmp(item->origins[j].uuid, uuid))
                ++n;
        }
    }
    if (cc_cancelled || n == SIZE_MAX || book->count > SIZE_MAX - 32)
        return false;
    index->origins = calloc(n + 1, sizeof(*index->origins));
    index->observations = calloc(book->count + 32, 1);
    if (!index->origins || !index->observations)
        return false;
    memcpy(index->observations, book->digest, 32);
    for (size_t i = 0; i < book->count; ++i) {
        const struct cc_placement *item = &book->ops[i].item;
        for (size_t j = 0; j < item->count; ++j) {
            const struct cc_origin *origin = &item->origins[j];
            if (!strcmp(origin->uuid, uuid))
                index->origins[index->n++] = (struct original){&origin->entry, i};
        }
    }
    qsort(index->origins, n, sizeof(*index->origins), compare_path);
    return !cc_cancelled;
}

void cc_unsecured_open(struct cc_unsecured *view, const struct cc_project *p, int id,
                       const char *target)
{
    *view = (struct cc_unsecured){.state = "not-checked"};
    if (!target || !*target)
        return;
    view->state = "unavailable";
    if (!*p->archive || p->stale || strcmp(p->sources[id].token, p->sources[id].info->token))
        return;
    struct cc_proof_index *index = calloc(1, sizeof(*index));
    if (!index)
        return;
    struct cc_error ignored = {0};
    if (cc_open_archive(&index->book, target, &ignored) || strcmp(index->book.uuid, p->archive) ||
        !load(index, p->sources[id].uuid)) {
        release(index);
        return;
    }
    if (cc_active_job && cc_active_job->save_mask) {
        const struct cc_info *info = p->sources[id].info;
        uint64_t bytes = info->rows / 8 + 1;
        if (bytes > SIZE_MAX - sizeof(*view->mask) ||
            !(view->mask = calloc(1, sizeof(*view->mask) + (size_t)bytes))) {
            release(index);
            return;
        }
        view->mask->rows = info->rows;
        memcpy(view->mask->uuid, info->uuid, sizeof(info->uuid));
        memcpy(view->mask->token, info->token, sizeof(info->token));
        memcpy(view->mask->snapshot, p->snapshot, sizeof(p->snapshot));
    }
    view->state = "checked";
    view->index = index;
}

bool cc_secured(struct cc_unsecured *view, const struct cc_entry *row)
{
    struct cc_proof_index *index = view->index;
    if (!index || (row->kind == CC_FILE && !row->verified))
        return false;
    struct original key = {.entry = row};
    const struct original *at = bsearch(&key, index->origins, index->n, sizeof(key), compare_path);
    if (!at)
        return false;
    const struct cc_operation *op = &index->book.ops[at->operation];
    if ((at > index->origins && !compare_path(at, at - 1)) ||
        (at + 1 < index->origins + index->n && !compare_path(at, at + 1)) ||
        op->state != CC_COMPLETE || !cc_same_record(at->entry, row)) {
        ++view->uncertain;
        return false;
    }
    uint8_t *state = index->observations + 32 + at->operation;
    if (!*state) {
        struct cc_error ignored = {0};
        if (!((view->verified + view->uncertain) % 100))
            cc_progress("Checking destination    /    %" PRIu64 " verified\n", view->verified);
        *state = cc_verify_path(index->book.root, op->item.dest, &op->item.origins->entry, true,
                                &ignored)
                     ? 1
                     : 2;
    }
    if (*state != 2) {
        ++view->uncertain;
        return false;
    }
    ++view->verified;
    return true;
}

bool cc_unsecured_close(struct cc_unsecured *view)
{
    if (!view || !view->index)
        return true;
    struct cc_proof_index *index = view->index;
    struct cc_error ignored = {0};
    uint8_t stamp[32];
    bool ok = !cc_cancelled && !cc_book_check(&index->book, &ignored) &&
              !cc_sha256(index->observations, index->book.count + 32, stamp);
    if (ok)
        cc_hex(stamp, 32, view->token);
    if (ok && view->mask && cc_active_job && cc_active_job->save_mask)
        *cc_active_job->save_mask = view->mask;
    else
        free(view->mask);
    view->mask = NULL;
    release(index);
    view->index = NULL;
    return ok;
}
#endif
