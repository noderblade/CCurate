#ifndef CC_TRANSFER_LEDGER_H
#define CC_TRANSFER_LEDGER_H

#include "internal.h"

/* CCARCH02. One root revision per logical operation, including when its
 * payload spans blocks. Each block contains LE64 remaining payload (including
 * this block), LE32 kind, LE64 operation number, previous SHA-256, up to 64 KiB
 * of payload and a trailing SHA-256. Only the final block can be short. */
#define SLOT 128
#define HEADER (2 * SLOT)
#define PAYLOAD (64u << 10)
#define FIXED 52
#define CHECK 32
#define OVERHEAD (FIXED + CHECK)

struct stream {
    struct cc_book *book;
    /* Remaining counts unconsumed bytes on read, unflushed bytes on write. */
    uint64_t offset, remaining, id;
    unsigned kind;
    uint8_t chain[CHECK];
    size_t pos, size;
    bool bad;
};

/* Bound the entire chain before allocating from any recorded length.
 * Express ceil(n / PAYLOAD) without overflowing either sum or product. */
static inline bool cc_ledger_fits(uint64_t n, uint64_t available)
{
    return n && n <= available && (n - 1) / PAYLOAD < (available - n) / OVERHEAD;
}

struct cc_book_source *cc_ledger_source(struct cc_book *book, const char *id,
                                        char *label, char *root);
struct cc_operation *cc_ledger_operation(struct cc_book *book);
bool cc_ledger_stage(const struct cc_operation *op, uint32_t supplier, const char *stage);
#endif
