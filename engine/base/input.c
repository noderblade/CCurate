#include "ccurate/input.h"
#include <limits.h>
#include <string.h>

void cc_input_clear(struct cc_input *input)
{
    cc_scratch_clear(&input->bytes);
    cc_scratch_clear(&input->pointers);
    *input = (struct cc_input){0};
}

int cc_input_read(struct cc_input *input, FILE *file, int prefix, struct cc_error *err)
{
    char block[65536];
    size_t count = 0, used = 0;
    if (prefix < 0 || input->bytes.data || input->pointers.data)
        return cc_fail(err, "Invalid input destination");
    for (;;) {
        size_t n = fread(block, 1, sizeof(block), file);
        if (cc_cancelled || ferror(file))
            return cc_fail(err, "Input cancelled or unreadable");
        if (!n)
            break;
        if (n > PTRDIFF_MAX - used)
            return cc_fail(err, "Input exceeds the system address range");
        if (used + n > input->bytes.bytes) {
            size_t capacity = input->bytes.bytes;
            size_t next = capacity && capacity <= PTRDIFF_MAX / 2 ? capacity * 2 : used + n;
            if (next < used + n)
                next = used + n;
            if (!cc_scratch_grow(&input->bytes, next, 1))
                return cc_fail(err, "Cannot reserve space for input fields");
        }
        memcpy((char *)input->bytes.data + used, block, n);
        used += n;
        for (size_t i = 0; i < n; ++i)
            count += !block[i];
        if (count > (size_t)(INT_MAX - prefix))
            return cc_fail(err, "Input exceeds the command argument range");
    }
    char *start = input->bytes.data;
    if (!used || start[used - 1])
        return cc_fail(err, "Supply complete NUL-terminated input fields");
    input->fields = cc_scratch_table(&input->pointers, count + prefix + 1, sizeof(char *));
    if (!input->fields)
        return cc_fail(err, "Cannot reserve space for the input index");
    input->length = used;
    for (size_t i = 0; i < count; ++i) {
        input->fields[prefix + i] = start;
        start += strlen(start) + 1;
    }
    return (int)count;
}
