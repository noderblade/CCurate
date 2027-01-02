#include "maintenance_internal.h"
#include <stdlib.h>
#include <string.h>

void cc_maintenance_clear(struct cc_maintenance_reply *reply)
{
    if (!reply)
        return;
    for (size_t i = 0; i < reply->length; ++i) {
        free(reply->names[i].leaf);
        free(reply->names[i].label);
        free(reply->names[i].destination);
    }
    free(reply->names);
    free(reply->from);
    free(reply->to);
    free(reply->target);
    free(reply->scope);
    for (size_t i = 0; i < reply->schedule.length; ++i)
        free(reply->schedule.rows[i].path);
    free(reply->schedule.rows);
    for (size_t i = 0; i < reply->restore.samples; ++i) {
        free(reply->restore.examples[i].reason);
        free(reply->restore.examples[i].path);
        free(reply->restore.examples[i].destination);
    }
    *reply = (struct cc_maintenance_reply){0};
}

void cc_management_result(const char *uuid, const char *token, size_t count)
{
    struct cc_maintenance_reply *reply = cc_maintenance();
    if (reply) {
        memcpy(reply->uuid, uuid, sizeof(reply->uuid));
        reply->placements = count;
        reply->kind = token ? CC_MAINT_REVIEW : CC_MAINT_DONE;
        if (token)
            memcpy(reply->token, token, sizeof(reply->token));
    } else if (token)
        fprintf(cc_output(), "review\t%s\t%zu\t%s\n", token, count, uuid);
    else
        fprintf(cc_output(), "completed\t%zu\n", count);
}

#ifndef _WIN32
/* Numeric fields stay native inside a job's anonymous scratch file. POSIX
 * names cannot contain NUL. No quoting, locale or delimiter conversion. */
static bool field(FILE *out, const char *text)
{
    return text && fwrite(text, strlen(text) + 1, 1, out) == 1;
}

bool cc_archive_detail_write(FILE *out, enum cc_detail_kind kind, const char *path,
                             const char *destination, const char *subject, uint64_t bytes,
                             const struct cc_entry *entry, const char *availability,
                             const char *conflict, const char *metadata)
{
    if (!out || fputc(kind, out) == EOF || !field(out, path) || !field(out, destination))
        return false;
    if (kind == CC_DETAIL_MAPPING)
        return field(out, subject);
    if (fwrite(&bytes, sizeof(bytes), 1, out) != 1)
        return false;
    if (kind == CC_DETAIL_FINDING)
        return field(out, subject);
    uint32_t fields[] = {entry->mode & 07777, entry->uid, entry->gid};
    return fwrite(fields, sizeof(fields), 1, out) == 1 &&
           fwrite(&entry->mtime_ns, sizeof(entry->mtime_ns), 1, out) == 1 &&
           field(out, availability) && field(out, conflict) && field(out, metadata);
}

void cc_archive_detail_clear(struct cc_archive_detail *row)
{
    free(row->path);
    free(row->destination);
    free(row->source);
    free(row->finding);
    free(row->availability);
    free(row->conflict);
    free(row->metadata);
    *row = (struct cc_archive_detail){0};
}

static bool read_field(FILE *stream, char **field)
{
    size_t capacity = 0;
    ssize_t n = getdelim(field, &capacity, 0, stream);
    return n > 0 && !(*field)[n - 1] && !ferror(stream);
}

bool cc_archive_detail_read(FILE *stream, struct cc_archive_detail *row)
{
    *row = (struct cc_archive_detail){0};
    int kind = stream ? fgetc(stream) : EOF;
    if (kind < CC_DETAIL_MAPPING || kind > CC_DETAIL_OMITTED)
        return false;
    row->kind = kind;
    bool ok = read_field(stream, &row->path) && read_field(stream, &row->destination);
    if (kind == CC_DETAIL_MAPPING) {
        ok = ok && read_field(stream, &row->source);
    } else {
        ok = ok && fread(&row->bytes, sizeof(row->bytes), 1, stream) == 1;
        if (kind == CC_DETAIL_FINDING)
            ok = ok && read_field(stream, &row->finding);
        else
            ok = ok && fread(&row->mode, sizeof(row->mode), 1, stream) == 1 &&
                 fread(&row->uid, sizeof(row->uid), 1, stream) == 1 &&
                 fread(&row->gid, sizeof(row->gid), 1, stream) == 1 &&
                 fread(&row->mtime_ns, sizeof(row->mtime_ns), 1, stream) == 1 &&
                 read_field(stream, &row->availability) && read_field(stream, &row->conflict) &&
                 read_field(stream, &row->metadata);
    }
    if (!ok)
        cc_archive_detail_clear(row);
    return ok;
}
#endif
