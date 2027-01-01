#ifndef CC_CATALOG_CHECKPOINT_H
#define CC_CATALOG_CHECKPOINT_H

#include "ccurate/root.h"

struct cc_checkpoint;

int cc_checkpoint_open(struct cc_checkpoint **out, int dir, const char *catalog,
                       const uint8_t manifest[32], const struct cc_root_hint *root, bool resume,
                       struct cc_error *err);
int cc_checkpoint_match(struct cc_checkpoint *c, const struct cc_entry *current,
                        struct cc_entry *prior, struct cc_error *err);
int cc_checkpoint_save(struct cc_checkpoint *c, const struct cc_entry *entry, struct cc_error *err);
void cc_checkpoint_close(struct cc_checkpoint *c, bool published);

#endif
