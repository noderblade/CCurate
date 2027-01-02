/* Enumerate the sets that actually occur. A large number of different
 * memberships spills sorted runs to private, anonymous streams. One run
 * per merge level bounds open files and avoids repeatedly rewriting a
 * large prefix for every additional batch. */
#include "sets.h"
#include "ccurate/review_reply.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum { max_width = 4096 / 8, levels = 64 };

struct bin {
    uint64_t groups, bytes;
    size_t width;
    uint8_t bits[];
};

struct cc_sets {
    size_t width, step, slots, budget;
    uint64_t count;
    unsigned char *table;
    FILE *runs[levels], *sorted;
};

struct cc_sets *cc_sets_new(size_t sources, size_t budget)
{
    if (!sources || sources > max_width * 8)
        return NULL;
    struct cc_sets *s = calloc(1, sizeof(*s));
    if (s) {
        s->width = (sources + 7) / 8;
        s->step = (sizeof(struct bin) + s->width + 7) & ~(size_t)7;
        s->budget = budget;
    }
    return s;
}

void cc_sets_free(struct cc_sets *s)
{
    if (!s)
        return;
    if (s->sorted)
        fclose(s->sorted);
    for (size_t i = 0; i < levels; ++i)
        if (s->runs[i])
            fclose(s->runs[i]);
    free(s->table);
    free(s);
}

static struct bin *slot(const struct cc_sets *s, size_t i)
{
    return (struct bin *)(s->table + i * s->step);
}

static int order(const void *left, const void *right)
{
    const struct bin *a = left, *b = right;
    if (!a->groups || !b->groups)
        return (a->groups == 0) - (b->groups == 0);
    return memcmp(a->bits, b->bits, a->width);
}

static struct bin *bucket(const struct cc_sets *s, const uint8_t *bits)
{
    /* The hash chooses a position only. Compare every byte, including
     * membership bits above 64 and leading zeroes, on every collision. */
    size_t hash = 2166136261u;
    for (size_t i = 0; i < s->width; ++i)
        hash = (hash ^ bits[i]) * 16777619u;
    for (;;) {
        struct bin *b = slot(s, hash++ & (s->slots - 1));
        if (!b->groups || !memcmp(b->bits, bits, s->width))
            return b;
    }
}

static int extend(struct cc_sets *s, struct cc_error *err)
{
    struct cc_sets old = *s;
    size_t next = s->slots ? 2 * s->slots : 32;
    unsigned char *table = calloc(next, s->step);
    if (!table)
        return cc_fail(err, "Cannot allocate exact comparison histogram");
    s->table = table;
    s->slots = next;
    for (size_t i = 0; i < old.slots; ++i) {
        struct bin *b = slot(&old, i);
        if (b->groups)
            memcpy(bucket(s, b->bits), b, s->step);
    }
    free(old.table);
    return 0;
}

static int read_bin(const struct cc_sets *s, FILE *in, struct bin *item)
{
    size_t n = fread(item, 1, s->step, in);
    if (!n && feof(in) && !ferror(in))
        return 0;
    return n == s->step && item->groups && item->width == s->width ? 1 : -1;
}

static FILE *combine(struct cc_sets *s, FILE *a, FILE *b, struct cc_error *err)
{
    FILE *out = tmpfile();
    struct bin *x = malloc(s->step), *y = malloc(s->step);
    if (!x || !y || !out || fseeko(a, 0, SEEK_SET) || fseeko(b, 0, SEEK_SET))
        goto fail;
    int first = read_bin(s, a, x), second = read_bin(s, b, y);
    while (first || second) {
        if (cc_cancelled || first < 0 || second < 0)
            goto fail;
        int which = first && second ? order(x, y) : first ? -1 : 1;
        if (!which) {
            if (UINT64_MAX - x->groups < y->groups || UINT64_MAX - x->bytes < y->bytes)
                goto fail;
            x->groups += y->groups;
            x->bytes += y->bytes;
        }
        if (fwrite(which <= 0 ? x : y, 1, s->step, out) != s->step)
            goto fail;
        if (which <= 0)
            first = read_bin(s, a, x);
        if (which >= 0)
            second = read_bin(s, b, y);
    }
    if (fflush(out))
        goto fail;
    free(x);
    free(y);
    return out;
fail:
    if (out)
        fclose(out);
    free(x);
    free(y);
    cc_fail(err, cc_cancelled ? "Comparison cancelled" : "Cannot merge exact comparison runs");
    return NULL;
}

static int spill(struct cc_sets *s, struct cc_error *err)
{
    qsort(s->table, s->slots, s->step, order);
    FILE *run = tmpfile();
    if (!run || fwrite(s->table, s->step, s->count, run) != s->count || fflush(run)) {
        if (run)
            fclose(run);
        return cc_fail(err, "Cannot stage exact comparison sets. Check temporary storage");
    }
    memset(s->table, 0, s->slots * s->step);
    s->count = 0;
    for (size_t i = 0; i < levels; ++i) {
        if (!s->runs[i]) {
            s->runs[i] = run;
            return 0;
        }
        FILE *merged = combine(s, s->runs[i], run, err);
        fclose(run);
        if (!merged)
            return -1;
        fclose(s->runs[i]);
        s->runs[i] = NULL;
        run = merged;
    }
    fclose(run);
    return cc_fail(err, "Too many exact comparison runs");
}

int cc_sets_add(struct cc_sets *s, const size_t *members, size_t n, uint64_t bytes,
                struct cc_error *err)
{
    if (!s->slots && extend(s, err))
        return -1;
    uint8_t bits[max_width];
    memset(bits, 0, s->width);
    for (size_t i = 0; i < n; ++i) {
        if (members[i] / 8 >= s->width)
            return cc_fail(err, "Invalid source membership");
        bits[s->width - 1 - members[i] / 8] |= 1U << (members[i] % 8);
    }
    struct bin *b = bucket(s, bits);
    if (!b->groups) {
        if (s->count >= s->slots * 3 / 4) {
            if (s->slots <= s->budget / s->step / 2 ? extend(s, err) : spill(s, err))
                return -1;
            b = bucket(s, bits);
        }
        b->width = s->width;
        memcpy(b->bits, bits, s->width);
        ++s->count;
    }
    if (UINT64_MAX - b->bytes < bytes || b->groups == UINT64_MAX)
        return cc_fail(err, "Exact set exceeds 64-bit totals");
    b->bytes += bytes;
    ++b->groups;
    return 0;
}

int cc_sets_finish(struct cc_sets *s, struct cc_error *err)
{
    size_t i = 0;
    while (i < levels && !s->runs[i])
        ++i;
    if (i == levels) {
        if (s->count)
            qsort(s->table, s->slots, s->step, order);
        return 0;
    }
    if (s->count && spill(s, err))
        return -1;
    free(s->table);
    s->table = NULL;
    for (i = 0; i < levels; ++i) {
        if (!s->runs[i])
            continue;
        if (!s->sorted) {
            s->sorted = s->runs[i];
        } else {
            FILE *merged = combine(s, s->sorted, s->runs[i], err);
            if (!merged)
                return -1;
            fclose(s->sorted);
            fclose(s->runs[i]);
            s->sorted = merged;
        }
        s->runs[i] = NULL;
    }
    off_t size = ftello(s->sorted);
    if (size < 0 || (uint64_t)size % s->step)
        return cc_fail(err, "Cannot measure exact set results");
    s->count = (uint64_t)size / s->step;
    return 0;
}

/* Preserve the decimal mask used by the original CLI even for scopes
 * wider than one machine word. Only the requested page is formatted. */
static void print_bin(const struct bin *b)
{
    uint32_t values[max_width / 3 + 1] = {0};
    size_t used = 1;
    for (size_t i = 0; i < b->width; ++i) {
        uint64_t carry = b->bits[i];
        for (size_t j = 0; j < used; ++j) {
            carry += 256ULL * values[j];
            values[j] = carry % 1000000000;
            carry /= 1000000000;
        }
        if (carry)
            values[used++] = (uint32_t)carry;
    }
    fprintf(cc_output(), "combination\t%" PRIu32, values[--used]);
    while (used)
        fprintf(cc_output(), "%09" PRIu32, values[--used]);
    fprintf(cc_output(), "\t%" PRIu64 "\t%" PRIu64 "\n", b->groups, b->bytes);
}

int cc_sets_page(struct cc_sets *s, uint64_t offset, uint64_t limit, struct cc_error *err)
{
    struct cc_review_reply *review = cc_active_job ? cc_active_job->review_reply : NULL;
    struct cc_matrix_page *page = review && review->kind == CC_REVIEW_MATRIX ? &review->matrix : NULL;
    struct bin *row = NULL;
    if (s->sorted && offset < s->count) {
        if (fseeko(s->sorted, (off_t)(offset * s->step), SEEK_SET) || !(row = malloc(s->step)))
            return cc_fail(err, "Cannot seek to requested source sets");
    }
    while (offset < s->count && limit--) {
        if (cc_cancelled || (row && read_bin(s, s->sorted, row) != 1)) {
            free(row);
            return cc_fail(err, cc_cancelled ? "Comparison cancelled" : "Cannot read source sets");
        }
        const struct bin *bin = row ? row : slot(s, (size_t)offset);
        if (page) {
            struct cc_matrix_set *set = page->sets + page->length++;
            set->groups = bin->groups;
            set->bytes = bin->bytes;
            for (size_t i = 0; i < bin->width; ++i)
                set->members[i] = bin->bits[bin->width - 1 - i];
        } else {
            print_bin(bin);
        }
        ++offset;
    }
    free(row);
    if (page)
        page->combinations = s->count;
    else
        fprintf(cc_output(), "combinations\t%" PRIu64 "\n", s->count);
    return 0;
}
