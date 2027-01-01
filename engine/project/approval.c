#include "approval.h"
#include "decisions.h"
#include <stdlib.h>
#include <string.h>

/* Shared catalogs can be edited in another project. Local edits apply
 * exclusions before recording the new publication. An external change
 * requires one pass over decisions, regardless of the number of rules. */
int cc_reconcile_approval(struct cc_project *p, struct cc_error *err)
{
    if (!p->n_stamps && !p->history.count)
        return 0;
    for (size_t i = 0; i < p->count; i++) {
        const struct cc_info *info = p->sources[i].info;
        if (!info || !info->n_exclude || !strcmp(p->sources[i].token, info->token))
            continue;
        if (cc_private_selections(p, err) || cc_apply_catalog_exclusions(p, i, err))
            return -1;
    }
    if (!p->approved)
        return 0;
    /* A blocked placement does not prevent independent work. If every
     * placement lost all donors, require review before creating a target. */
    for (size_t i = 0; i < p->n; i++) {
        int available = cc_any_donor(p, p->items + i, NULL, err);
        if (available)
            return available > 0 ? 0 : -1;
    }
    p->approved = false;
    return 0;
}
