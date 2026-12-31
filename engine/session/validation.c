#include "internal.h"
#include "../project/portable.h"

int cc_validate_plan(struct cc_project *p, struct cc_error *err)
{
    return cc_check_selections(p, escaped, err);
}
