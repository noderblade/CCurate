#ifndef CC_REPORT_TEXT_H
#define CC_REPORT_TEXT_H
#include <stdbool.h>
#include <stdio.h>
bool cc_utf8(const char *s);
void cc_json_string(FILE *out, const char *s, bool raw);
void cc_table_field(FILE *out, const char *s, bool html, bool from_user);
#endif
