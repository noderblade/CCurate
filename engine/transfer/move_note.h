#ifndef CC_MOVE_NOTE_H
#define CC_MOVE_NOTE_H
#include "internal.h"

/* A temporary, archive-local receipt for an explicit empty-item rename.
 * Only the random attribute travels with the selected item. */
struct cc_move_note {
    char *data;
    size_t size;
    const char *from, *to;
    char marker[80];
    bool committed;
};

bool cc_move_outstanding(int control);
int cc_move_begin(const struct cc_book *book, int item, const char *from, const char *to,
                  struct cc_move_note *note, struct cc_error *err);
int cc_move_read(const struct cc_book *book, struct cc_move_note *note, struct cc_error *err);
int cc_move_marked(int item, const struct cc_move_note *note);
int cc_move_verify(int root, const char *path, const struct cc_entry *record,
                   const struct cc_move_note *note, struct cc_error *err);
int cc_move_finish(struct cc_book *book, int item, const struct cc_move_note *note,
                   bool marked, struct cc_error *err);
#endif
