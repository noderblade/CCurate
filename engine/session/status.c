#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void cc_status_clear(struct cc_status *status)
{
    if (!status)
        return;
    for (size_t i = 0; i < status->count; i++) {
        struct cc_source_status *row = &status->sources[i];
        free(row->label);
        free(row->note);
        free(row->file);
        free(row->saved);
        free(row->live);
        free(row->original);
    }
    free(status->sources);
    free(status->name);
    free(status->notes);
    free(status->layout);
    *status = (struct cc_status){0};
}

static int describe(const struct cc_source *s, struct cc_source_status *row)
{
    const struct cc_info *info = s->info;
    memcpy(row->uuid, s->uuid, sizeof(row->uuid));
    row->label = strdup(info ? info->label : s->label);
    row->note = strdup(info ? info->note : "Missing catalog");
    row->file = strdup(s->file);
    row->saved = strdup(s->saved_binding ? s->saved_binding : s->binding);
    row->live = strdup(s->online ? s->binding : "");
    row->original = strdup(info ? info->root : "");
    if (!row->label || !row->note || !row->file || !row->saved || !row->live || !row->original)
        return -1;
    row->connection = s->connection;
    memcpy(row->expected.volume, s->volume, sizeof(row->expected.volume));
    row->expected.birth_ns = s->root_birth_ns;
    row->observed = s->observed;
    if (!info) {
        row->missing = true;
        return 0;
    }
    struct stat st;
    if (!stat(s->file, &st) && st.st_size > 0)
        row->bytes = st.st_size;
    memcpy(row->token, info->token, sizeof(row->token));
    row->changed = strcmp(s->token, info->token) != 0;
    row->files = info->files;
    row->groups = info->groups;
    row->logical = info->logical_bytes;
    row->distinct = info->unique_bytes;
    row->pending = info->unverified;
    row->dirs = info->dirs;
    row->scanned = info->scanned;
    row->empty = info->empty;
    row->incomplete = info->metadata_partial;
    return 0;
}

static void print_status(const struct cc_status *state)
{
    fprintf(cc_output(), "project\t");
    escaped(state->name);
    fprintf(cc_output(), "\t%d\t%zu\t%" PRIu64 "\t%s\n", state->approved, state->placements,
            state->planned, state->snapshot);
    for (size_t i = 0; i < state->count; i++) {
        const struct cc_source_status *row = &state->sources[i];
        fprintf(cc_output(), "source\t%s\t", row->uuid);
        escaped(row->label);
        fputc('\t', cc_output());
        escaped(row->live);
        fputc('\t', cc_output());
        escaped(row->file);
        fprintf(cc_output(),
                "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t",
                row->files, row->groups, row->logical, row->distinct, row->pending, row->bytes);
        escaped(row->note);
        if (row->missing) {
            fputs("\t0\tmissing\n", cc_output());
            continue;
        }
        fprintf(cc_output(), "\t%" PRIu64 "\t%s\t%" PRId64 "\t%" PRIu64, row->dirs,
                row->changed ? "changed" : "current", row->scanned, row->empty);
        fprintf(cc_output(), "\t%s\t%s\t%s\t", cc_connection_name(row->connection),
                row->expected.volume, row->observed.volume);
        escaped(row->saved);
        fprintf(cc_output(), "\t%s\t", row->token);
        escaped(row->original);
        fprintf(cc_output(), "\t%" PRIu64 "\t%" PRId64 "\t%" PRId64 "\n",
                row->incomplete, row->expected.birth_ns, row->observed.birth_ns);
    }
}

int cc_query_status(const struct cc_project *p, struct cc_error *err)
{
    struct cc_status out = {.name = strdup(p->name),
                            .sources = calloc(p->count, sizeof(*out.sources)),
                            .placements = p->n,
                            .planned = p->planned_bytes,
                            .approved = p->approved};
    memcpy(out.snapshot, p->snapshot, sizeof(out.snapshot));
    memcpy(out.revision, p->revision, sizeof(out.revision));
    if (!out.name || (p->count && !out.sources))
        goto fail;
    for (size_t i = 0; i < p->count; i++)
        if (describe(&p->sources[i], &out.sources[out.count++]))
            goto fail;
    /* Compare like-for-like path evidence, even offline. Equal UUIDs are
     * rejected on attach. Separate catalog IDs never imply separate disks. */
    for (size_t i = 0; i < out.count; ++i) {
        struct cc_source_status *a = out.sources + i;
        for (size_t j = 0; j < i; ++j) {
            struct cc_source_status *b = out.sources + j;
            if (cc_under(a->original, b->original) || cc_under(b->original, a->original) ||
                cc_under(a->live, b->live) || cc_under(b->live, a->live)) {
                if (!a->overlap)
                    a->overlap = j + 1;
                if (!b->overlap)
                    b->overlap = i + 1;
            }
        }
        if (a->overlap && !(cc_active_job && cc_active_job->status))
            cc_progress("Overlapping source roots %s and %s. These may share physical files.\n",
                        a->uuid, out.sources[a->overlap - 1].uuid);
    }
    if (cc_active_job && cc_active_job->status) {
        *cc_active_job->status = out;
    } else {
        print_status(&out);
        cc_status_clear(&out);
    }
    return 0;
fail:
    cc_status_clear(&out);
    return cc_fail(err, "Could not allocate project status");
}
