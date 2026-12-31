#ifndef CC_WINDOWS_INPUT_H
#define CC_WINDOWS_INPUT_H

#include "ccurate/base.h"

int cc_reader_main(int argc, char **argv);
int cc_windows_open(const char *file, struct cc_error *err);
int cc_windows_size(int fd, uint64_t *size, struct cc_error *err);
#endif
