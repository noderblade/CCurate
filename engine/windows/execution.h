#ifndef CC_WINDOWS_EXECUTION_H
#define CC_WINDOWS_EXECUTION_H
#ifdef _WIN32
#include "../transfer/internal.h"

int cc_windows_execute(bool review, int n, char **args, struct cc_error *err);
int cc_windows_initialize(struct cc_book *book, struct cc_error *err);
int cc_windows_mapping(struct cc_book *book, struct cc_error *err);
int cc_windows_move(bool review, int n, char **args, struct cc_error *err);
int cc_book_check(const struct cc_book *book, struct cc_error *err);
int cc_intent(struct cc_book *book, const struct cc_placement *p, size_t *id, struct cc_error *err);
int cc_ready(struct cc_book *book, size_t id, uint32_t donor, const char *stage, struct cc_error *err);
int cc_complete(struct cc_book *book, size_t id, struct cc_error *err);
int cc_ledger_growth(const struct cc_book *book, const struct cc_placement *items, size_t n,
                     const size_t *ids, size_t reuse, uint64_t *growth, struct cc_error *err);
#endif
#endif
