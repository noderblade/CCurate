#include "ccurate/root.h"
#include "ccurate/volume.h"
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

int cc_root_observe(int fd, struct cc_root_hint *out)
{
    memset(out, 0, sizeof(*out));
    if (cc_volume_uuid_fd(fd, out->volume) < 0)
        return -1;
    int64_t sec = 0, ns = 0;
#if defined(__linux__) && defined(STATX_BTIME)
    struct statx st;
    if (!statx(fd, "", AT_EMPTY_PATH | AT_STATX_DONT_SYNC, STATX_BTIME, &st) &&
        (st.stx_mask & STATX_BTIME)) {
        sec = st.stx_btime.tv_sec;
        ns = st.stx_btime.tv_nsec;
    }
#elif defined(__APPLE__)
    struct stat st;
    if (!fstat(fd, &st)) {
        sec = st.st_birthtimespec.tv_sec;
        ns = st.st_birthtimespec.tv_nsec;
    }
#endif
    if (sec > 0 && ns >= 0 && ns < 1000000000 && sec <= (INT64_MAX - ns) / 1000000000)
        out->birth_ns = sec * 1000000000 + ns;
    return 0;
}

enum cc_root_state cc_root_compare(const struct cc_root_hint *saved,
                                   const struct cc_root_hint *observed)
{
    if (!saved || !observed)
        return CC_ROOT_UNKNOWN;
    if (*saved->volume && *observed->volume && strcmp(saved->volume, observed->volume))
        return CC_ROOT_CONFLICT;
    /* Several source folders may share one volume. A matching UUID alone
     * cannot authorize replacing the inventory at a reused directory. */
    if (!saved->birth_ns || !observed->birth_ns)
        return CC_ROOT_UNKNOWN;
    if (saved->birth_ns != observed->birth_ns)
        return CC_ROOT_CONFLICT;
    if ((*saved->volume && !*observed->volume) || !(saved->birth_ns % 1000000000))
        return CC_ROOT_UNKNOWN;
    return CC_ROOT_MATCH;
}
