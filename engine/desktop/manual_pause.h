#ifndef CC_MANUAL_PAUSE_H
#define CC_MANUAL_PAUSE_H
#include "ccurate/manual.h"
#include "ui.h"

/* ccurate-media is a separate process. Keep its exact wire records for
 * dismissal keys and byte offsets for saved continuations. */
struct cc_manual_finding {
    char *wire, *path[2], *reason;
    char source[2][37];
    gboolean pair, skipped;
};

struct cc_manual_totals {
    guint64 examined, findings, skipped, committed;
    gboolean incomplete;
    char checkpoint[256];
};

enum cc_finding_result { CC_FINDING_ERROR, CC_FINDING_END, CC_FINDING_ROW };
enum cc_finding_result cc_manual_next(FILE *file, struct cc_manual_finding *item);
void cc_finding_clear(struct cc_manual_finding *item);
gboolean cc_manual_footer(FILE *file, const char *token, struct cc_manual_totals *result);

#ifdef G_OS_UNIX
size_t cc_manual_scope_size(const char *const *args, size_t count);
int cc_manual_scope_stream(const char *const *args, const atomic_int *cancel, struct cc_error *err);
void cc_manual_inspect(struct page *p, const struct cc_manual_progress *item);
struct cc_paused_review {
    struct cc_scratch scope; /* pairs contains pointers into this immutable copy */
    GPtrArray *pairs;
    char *checkpoint;
    FILE *prefix;
    long committed;
};

/* A pause file can restore a proposed scope for review. It cannot launch
 * a check. Only the explicit Run action may pass a token to the decoder. */
char *cc_pause_path(const char *project, const char *tool);
void cc_pause_expire(const char *project, const char *snapshot);
gboolean cc_pause_current(const char *path, const char *snapshot);
gboolean cc_pause_record(char **args, const char *snapshot, FILE *file, gboolean cancelled,
                         gboolean success);
struct cc_paused_review *cc_pause_open(const char *path, const char *snapshot,
                                       GCancellable *cancel);
void cc_pause_free(gpointer data);
#endif
#endif
