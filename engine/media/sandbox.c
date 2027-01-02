#include "sandbox.h"
#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#if defined(SYS_landlock_create_ruleset) && __has_include(<linux/landlock.h>)
#include <linux/landlock.h>
#endif

int cc_media_descriptors(bool progress)
{
    struct stat st;
    progress = progress && !fstat(3, &st) && S_ISFIFO(st.st_mode);
    unsigned first = progress ? 4 : 3;
#ifdef SYS_close_range
    if (!syscall(SYS_close_range, first, UINT_MAX, 0))
        return 0;
#endif
    struct rlimit max;
    if (getrlimit(RLIMIT_NOFILE, &max) || max.rlim_max > INT_MAX)
        return -1;
    for (unsigned fd = first; fd < max.rlim_max; ++fd)
        close((int)fd);
    return 0;
}

#ifdef LANDLOCK_ACCESS_FS_READ_FILE
static int permit(int rules, const char *path, bool required)
{
    int fd = open(path, O_PATH | O_CLOEXEC);
    if (fd < 0)
        return !required && (errno == ENOENT || errno == EACCES || errno == ENOTDIR) ? 0 : -1;
    struct stat st;
    int rc = fstat(fd, &st);
    if (!rc) {
        struct landlock_path_beneath_attr rule = {
            .parent_fd = fd,
            .allowed_access = LANDLOCK_ACCESS_FS_READ_FILE |
                              (S_ISDIR(st.st_mode) ? LANDLOCK_ACCESS_FS_READ_DIR : 0)};
        rc = syscall(SYS_landlock_add_rule, rules, LANDLOCK_RULE_PATH_BENEATH, &rule, 0);
    }
    close(fd);
    return rc;
}
#endif

/* Files are read by name in several third-party decoders. Use the kernel's
 * path rules where available, including runtime fonts, plugins and MIME data.
 * The syscall filter below independently restricts writes and networking. */
static int restrict_reads(const char *file, const struct cc_project *p)
{
#ifdef LANDLOCK_ACCESS_FS_READ_FILE
    if (syscall(SYS_landlock_create_ruleset, NULL, 0, LANDLOCK_CREATE_RULESET_VERSION) < 0)
        return errno == ENOSYS || errno == EOPNOTSUPP || errno == EPERM || errno == EACCES ? 0 : -1;
    struct landlock_ruleset_attr policy = {
        .handled_access_fs = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR};
    int rules = syscall(SYS_landlock_create_ruleset, &policy, sizeof(policy), 0);
    if (rules < 0)
        return -1;
    static const char *const runtime[] = {
        "/usr/lib", "/usr/lib64", "/usr/local/lib", "/lib", "/lib64", "/etc/ld.so.cache",
        "/etc/localtime", "/etc/fonts", "/usr/share/fonts", "/usr/local/share/fonts",
        "/usr/share/fontconfig", "/var/cache/fontconfig", "/usr/share/poppler",
        "/usr/share/mime", "/usr/share/locale", "/usr/share/glib-2.0", "/usr/share/zoneinfo"};
    int rc = 0;
    for (size_t i = 0; !rc && i < sizeof(runtime) / sizeof(*runtime); ++i)
        rc = permit(rules, runtime[i], false);
    if (!rc && file)
        rc = permit(rules, file, true);
    if (!rc && p) {
        char guards[96];
        snprintf(guards, sizeof(guards), CC_PRIVATE_DIRECTORY, (unsigned long)geteuid());
        rc = permit(rules, guards, true);
        for (size_t i = 0; !rc && i < p->count; ++i)
            if (p->sources[i].online)
                rc = permit(rules, p->sources[i].binding, false);
    }
    if (!rc)
        rc = syscall(SYS_landlock_restrict_self, rules, 0);
    close(rules);
    return rc ? -1 : 1;
#else
    (void)file;
    (void)p;
    return 0;
#endif
}

#if defined(__x86_64__)
#define NATIVE_ARCH AUDIT_ARCH_X86_64
#elif defined(__aarch64__)
#define NATIVE_ARCH AUDIT_ARCH_AARCH64
#elif defined(__i386__)
#define NATIVE_ARCH AUDIT_ARCH_I386
#elif defined(__arm__)
#define NATIVE_ARCH AUDIT_ARCH_ARM
#elif defined(__riscv) && __riscv_xlen == 64
#define NATIVE_ARCH AUDIT_ARCH_RISCV64
#elif defined(__powerpc64__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define NATIVE_ARCH AUDIT_ARCH_PPC64LE
#elif defined(__powerpc64__)
#define NATIVE_ARCH AUDIT_ARCH_PPC64
#elif defined(__s390x__)
#define NATIVE_ARCH AUDIT_ARCH_S390X
#elif defined(__loongarch64)
#define NATIVE_ARCH AUDIT_ARCH_LOONGARCH64
#endif

/* Classic BPF uses 32-bit loads. Test the low word of the flags argument.
 * Only analysis may request anonymous scratch files. The filter never
 * permits linking, renaming or truncating a named file. */
#define LOW_WORD(arg) (offsetof(struct seccomp_data, args[arg]) + (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ ? 4 : 0))
#define ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define DENY BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)
#define MATCH(name, skip) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_##name, 0, skip)
#define PERMIT(name) MATCH(name, 1), ALLOW
#define WRITE_FLAGS (O_ACCMODE | O_CREAT | O_TRUNC | O_APPEND)
#define READ_ONLY(name, arg)                                                                       \
    MATCH(name, 6), BPF_STMT(BPF_LD | BPF_W | BPF_ABS, LOW_WORD(arg)),                              \
    BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, WRITE_FLAGS, 0, 2),                                       \
    BPF_STMT(BPF_ALU | BPF_AND | BPF_K, WRITE_FLAGS | O_TMPFILE),                                  \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, scratch ? O_TMPFILE | O_RDWR : UINT_MAX, 0, 1), ALLOW, DENY

static int restrict_calls(bool scratch)
{
#if defined(NATIVE_ARCH) && defined(SYS_seccomp)
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, NATIVE_ARCH, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        PERMIT(read), PERMIT(write), PERMIT(pread64), PERMIT(readv), PERMIT(writev),
        PERMIT(close), PERMIT(flock), PERMIT(fcntl), PERMIT(lseek),
        READ_ONLY(openat, 2),
#ifdef SYS_open
        READ_ONLY(open, 1),
#endif
#ifdef SYS_fstat
        PERMIT(fstat),
#endif
#ifdef SYS_newfstatat
        PERMIT(newfstatat),
#endif
#ifdef SYS_stat
        PERMIT(stat), PERMIT(lstat),
#endif
#ifdef SYS_fstat64
        PERMIT(fstat64), PERMIT(fstatat64), PERMIT(fcntl64), PERMIT(_llseek),
#endif
#ifdef SYS_statx
        PERMIT(statx),
#endif
#ifdef SYS_access
        PERMIT(access),
#endif
#ifdef SYS_faccessat2
        PERMIT(faccessat2),
#endif
        PERMIT(faccessat), PERMIT(getcwd), PERMIT(getdents64), PERMIT(readlinkat),
#ifdef SYS_readlink
        PERMIT(readlink),
#endif
        MATCH(memfd_create, 1),
        BPF_STMT(BPF_RET | BPF_K, scratch ? SECCOMP_RET_ALLOW : SECCOMP_RET_ERRNO | EPERM),
        PERMIT(fallocate), PERMIT(dup), PERMIT(getrandom), PERMIT(brk),
#ifdef SYS_mmap
        PERMIT(mmap),
#endif
#ifdef SYS_mmap2
        PERMIT(mmap2),
#endif
        PERMIT(munmap), PERMIT(madvise), PERMIT(mprotect), PERMIT(mremap),
        PERMIT(getpid), PERMIT(gettid), PERMIT(getuid), PERMIT(geteuid),
        PERMIT(getgid), PERMIT(getegid), PERMIT(uname), PERMIT(sched_getaffinity),
        PERMIT(futex), PERMIT(sched_yield), PERMIT(clock_gettime), PERMIT(gettimeofday),
#ifdef SYS_time
        PERMIT(time),
#endif
#ifdef SYS_clock_gettime64
        PERMIT(clock_gettime64), PERMIT(futex_time64),
#endif
        PERMIT(rt_sigaction), PERMIT(rt_sigprocmask), PERMIT(rt_sigreturn), PERMIT(sigaltstack),
        PERMIT(exit), PERMIT(exit_group),
        DENY
    };
    struct sock_fprog filter = {.len = sizeof(code) / sizeof(*code), .filter = code};
    return syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &filter);
#else
    (void)scratch;
    errno = ENOSYS;
    return -1;
#endif
}

static int restriction_failed(struct cc_error *err, const char *stage)
{
    int saved = errno;
    return cc_fail(err, "Media sandbox / %s (%d)    %s", stage, saved, strerror(saved));
}

int cc_media_sandbox(const char *file, const struct cc_project *p, struct cc_error *err)
{
    if (!!file == !!p)
        return cc_fail(err, "Linux media sandbox requires one file or project");
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
        return restriction_failed(err, "no new privileges");
    if (p && cc_prepare_review_guards(p, err))
        return -1;
    int scoped = restrict_reads(file, p);
    if (scoped < 0)
        return restriction_failed(err, "Landlock");
    if (restrict_calls(p != NULL))
        return restriction_failed(err, "seccomp");
    return scoped;
}
#endif
