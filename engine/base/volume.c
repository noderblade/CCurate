#include "ccurate/volume.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __linux__
#include <dirent.h>
#include <linux/fs.h>
#include <sys/ioctl.h>

/* Build with older userspace headers on a kernel that supports the ioctl. */
#ifndef FS_IOC_GETFSUUID
struct fsuuid2 {
    uint8_t len;
    uint8_t uuid[16];
};
#define FS_IOC_GETFSUUID _IOR(0x15, 0, struct fsuuid2)
#endif
#elif defined(__APPLE__)
#include <sys/attr.h>
#include <sys/mount.h>
#endif

#if defined(__linux__) || defined(__APPLE__)
static int format_uuid(const uint8_t uuid[16], char out[64])
{
    static const char digits[] = "0123456789abcdef";
    if (!memcmp(uuid, (const uint8_t[16]){0}, 16))
        return 1;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            *out++ = '-';
        *out++ = digits[uuid[i] >> 4];
        *out++ = digits[uuid[i] & 15];
    }
    *out = 0;
    return 0;
}
#endif

#ifdef __linux__
/* udev also indexes shorter serial numbers. Only accept full UUIDs. */
static int parse_name(const char *name, char uuid[64])
{
    if (strlen(name) != 36)
        return 1;
    for (int i = 0; i < 36; ++i) {
        char c = name[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-')
                return 1;
        } else if (c >= 'A' && c <= 'F') {
            c += 'a' - 'A';
        } else if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) {
            return 1;
        }
        uuid[i] = c;
    }
    uuid[36] = 0;
    return !strcmp(uuid, "00000000-0000-0000-0000-000000000000");
}

/* Older kernels: use the transient device number solely to resolve the
 * current udev symlink. Never return it or open a block device. */
static int udev_uuid(dev_t device, char out[64])
{
    struct stat target;
    DIR *dir = opendir("/dev/disk/by-uuid");
    if (!dir)
        return 1;
    char match[64] = {0};
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno)
                match[0] = 0;
            break;
        }
        char uuid[64];
        if (parse_name(entry->d_name, uuid) || fstatat(dirfd(dir), entry->d_name, &target, 0) ||
            !S_ISBLK(target.st_mode) || target.st_rdev != device)
            continue;
        if (*match && strcmp(uuid, match)) {
            match[0] = 0;
            break;
        }
        memcpy(match, uuid, 37);
    }
    closedir(dir);
    if (!*match)
        return 1;
    memcpy(out, match, 37);
    return 0;
}

static int probe_uuid(int fd, dev_t device, char out[64])
{
    struct fsuuid2 value = {0};
    if (!ioctl(fd, FS_IOC_GETFSUUID, &value))
        return value.len == sizeof(value.uuid) ? format_uuid(value.uuid, out) : 1;
    if (errno == ENOTTY || errno == EOPNOTSUPP || errno == ENOSYS)
        return udev_uuid(device, out);
    return 1;
}
#elif defined(__APPLE__)
static int probe_uuid(int fd, char out[64])
{
    struct statfs source, mount;
    if (fstatfs(fd, &source))
        return -1;
    /* Volume attributes require the mount root even for a nested source.
     * Check that the opened mount still belongs to the same live volume. */
    int base = open(source.f_mntonname, O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (base < 0)
        return 1;
    struct attrlist attrs = {
        .bitmapcount = ATTR_BIT_MAP_COUNT,
        .commonattr = ATTR_CMN_RETURNED_ATTRS,
        .volattr = ATTR_VOL_INFO | ATTR_VOL_UUID,
    };
    struct {
        uint32_t length;
        attribute_set_t returned;
        uint8_t uuid[16];
    } result = {0};
    int rc = 1;
    if (!fstatfs(base, &mount) && !memcmp(&source.f_fsid, &mount.f_fsid, sizeof(source.f_fsid)) &&
        !fgetattrlist(base, &attrs, &result, sizeof(result), 0) &&
        result.length == sizeof(result) && (result.returned.volattr & ATTR_VOL_UUID))
        rc = format_uuid(result.uuid, out);
    close(base);
    return rc;
}
#endif

int cc_volume_uuid_fd(int fd, char out[64])
{
    if (!out) {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, 64);
    struct stat st;
    if (fstat(fd, &st))
        return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
#ifdef __linux__
    return probe_uuid(fd, st.st_dev, out);
#elif defined(__APPLE__)
    return probe_uuid(fd, out);
#else
    return 1;
#endif
}

int cc_volume_uuid(const char *root, char out[64])
{
    if (out)
        memset(out, 0, 64);
    if (!root || !*root || !out) {
        errno = EINVAL;
        return -1;
    }
#ifndef _WIN32
    int fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return -1;
    int rc = cc_volume_uuid_fd(fd, out);
    int saved = errno;
    close(fd);
    errno = saved;
    return rc;
#else
    struct stat st;
    if (stat(root, &st))
        return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    return 1;
#endif
}
