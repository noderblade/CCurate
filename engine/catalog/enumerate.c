#include "private.h"

/* A separate archive member lets the scale fixture supply synthetic rows
 * while retaining the real scanner's path correction and project code. */
int cc_enumerate(struct cc_builder *b, struct cc_catalog *old, bool force, struct cc_error *err)
{
    return cc_scan_inventory(b, old, force, err);
}
