"""Stop a disposable Linux copy at deterministic publication boundaries."""
import json
import os
from pathlib import Path
import resource
import shlex
import signal
import subprocess
import sys
import tempfile

from system import binary, rows, run, scan


# Link only this test process with wrappers around the production object files.
# No runtime switches, fault handling hooks or test paths enter the shipped CLI.
wrappers = r"""
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int __real_linkat(int oldfd, const char *old, int newfd, const char *name, int flags);
int __real_fchmod(int fd, mode_t mode);
#include "engine/transfer/internal.h"

int __real_cc_verify_fd(int fd, const struct cc_entry *entry, struct cc_error *error);
int __wrap_cc_verify_fd(int fd, const struct cc_entry *entry, struct cc_error *error)
{
    if (getenv("CC_TEST_BAD_STAGE") && entry->kind == CC_FILE)
        return cc_fail(error, "Simulated staging verification failure");
    return __real_cc_verify_fd(fd, entry, error);
}

int __real_cc_verify_observation(int, const char *, const struct cc_entry *, _Bool,
                                 enum cc_check_reason *, struct cc_error *);
int __wrap_cc_verify_observation(int root, const char *path, const struct cc_entry *entry,
                                 _Bool metadata, enum cc_check_reason *reason,
                                 struct cc_error *error)
{
    static unsigned visits;
    if (getenv("CC_TEST_STOP_CHECK") && ++visits == 2)
        raise(SIGINT);
    return __real_cc_verify_observation(root, path, entry, metadata, reason, error);
}

int __wrap_linkat(int oldfd, const char *old, int newfd, const char *name, int flags)
{
    int rc = __real_linkat(oldfd, old, newfd, name, flags);
    if (!rc && !strcmp(name, "critical-payload") && getenv("CC_TEST_INTERRUPT_LINK"))
        kill(getpid(), SIGKILL);
    return rc;
}

int __wrap_fchmod(int fd, mode_t mode)
{
    struct stat s;
    if (getenv("CC_TEST_DENY_METADATA") && !fstat(fd, &s) &&
        S_ISREG(s.st_mode) && s.st_size == 2097152) {
        errno = EPERM;
        return -1;
    }
    if (mode == 0555 && getenv("CC_TEST_FULL_METADATA") && !fstat(fd, &s) && S_ISDIR(s.st_mode)) {
        errno = ENOSPC;
        return -1;
    }
    return __real_fchmod(fd, mode);
}
"""


def wrapped_cli():
    out = binary.parent
    compiler = shlex.split(os.environ.get('CC', 'cc'))
    flags = (out / 'configuration').read_text().split()
    options = sorted({f for f in flags if f.startswith('-fsanitize=')})
    root = Path(__file__).resolve().parents[1]
    options.extend(['-I', str(root), '-I', str(root / 'include'), '-D_FILE_OFFSET_BITS=64'])
    cmd = compiler + options + ['-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', '-x',
                                'none', str(out / 'engine/cli/main.o'), str(out / 'libccurate.a'),
                                '-Wl,--wrap=cc_verify_observation', '-Wl,--wrap=cc_verify_fd',
                                '-Wl,--wrap=linkat', '-Wl,--wrap=fchmod', '-lcrypto', '-lzstd',
                                '-lm', '-pthread', '-o', 'interrupt']
    subprocess.run(cmd, check=True, input=wrappers.encode(), timeout=60)
    return Path('interrupt').resolve()


def limited_write():
    # Ask the kernel to fail the oversized write instead of delivering SIGXFSZ.
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (1024 * 1024, 1024 * 1024))


def exercise(tool, case):
    Path(case).mkdir()
    os.chdir(case)
    try:
        for folder in ('source/tree', 'target', 'restore'):
            Path(folder).mkdir(parents=True)
        data = bytes(range(256)) * 8192
        origin = Path('source/tree/critical-payload')
        origin.write_bytes(data)
        os.setxattr(origin, 'user.original', b'preserved')
        origin.parent.chmod(0o555)
        run('init', 'session', 'Transaction recovery')
        identifier = scan('session', 'source')
        run('add', 'session', identifier, 'tree', 'tree')
        run('approve', 'session')
        env = os.environ.copy()
        env.pop('CC_TEST_INTERRUPT_LINK', None)
        env.pop('CC_TEST_FULL_METADATA', None)
        env.pop('CC_TEST_DENY_METADATA', None)
        env.pop('CC_TEST_BAD_STAGE', None)
        needs_read = case in ('limited', 'permissions', 'bytes')
        if case == 'linked':
            env['CC_TEST_INTERRUPT_LINK'] = '1'
        elif case == 'metadata':
            env['CC_TEST_FULL_METADATA'] = '1'
        elif case == 'permissions':
            env['CC_TEST_DENY_METADATA'] = '1'
        elif case == 'bytes':
            env['CC_TEST_BAD_STAGE'] = '1'
        command = [binary if case == 'limited' else tool,
                   'execute', 'session', 'target', '--interactive']
        proc = subprocess.run(command, env=env, input=b'COPY\n', capture_output=True,
                              preexec_fn=limited_write if case == 'limited' else None, timeout=60)
        assert proc.returncode == (-signal.SIGKILL if case == 'linked' else 1), proc
        assert b'runtime error:' not in proc.stderr, proc.stderr
        if case == 'limited':
            assert b'stage output' in proc.stderr, proc.stderr
        output = Path('target/tree/critical-payload')
        if case != 'linked':
            local = rows('job-progress', 'session', '0', '10')
            assert local[0][3:5] == ['same-revision', 'attention'], local
            expected = {'limited': 'Staging incomplete', 'permissions': 'Bytes checked. Metadata',
                        'bytes': 'Payload verification failed',
                        'metadata': 'Directory metadata incomplete'}[case]
            path = 'tree' if case == 'metadata' else 'tree/critical-payload'
            assert any(r[1] == path and r[3].startswith(expected) for r in local[1:]), local
        if case == 'permissions':
            assert b'Payload checked for tree/critical-payload. Metadata incomplete' in proc.stderr
        if needs_read:
            assert not output.exists()
            assert os.listdir('target/.ccurate') == ['archive.ccr']
        else:
            assert output.read_bytes() == data
            published = output.stat()
            assert published.st_nlink == (2 if case == 'linked' else 1)
            Path('source').rename('offline')
        # A safely replayable operation still prevents a clean migration.
        run('archive-verify', 'target')
        run('audit', 'target', expected=1)
        state = rows('job-status', 'session', 'target')
        assert state[0][5] == ('1' if case == 'metadata' else '2'), (state, proc)
        # A synchronized recovery link needs publication, not another donor
        # read. An incomplete staging write still needs its only source.
        order = rows('source-order', 'session', '1', 'target')
        stage = 'remaining' if needs_read else {'linked': 'ready', 'metadata': 'recorded'}[case]
        assert [stage, '1', str(len(data))] in order, order
        remaining = '1' if needs_read else '0'
        assert ['order', '1', remaining, remaining] in order, order
        assert output.parent.stat().st_mode & 0o777 == 0o700
        assert any(k.startswith('user.ccurate.pending.') for k in os.listxattr(output.parent)), proc
        run('verify-migration', 'session', 'target', expected=2)
        run('preflight', 'session', 'target')
        run('execute', 'session', 'target')
        run('verify-migration', 'session', 'target')
        run('audit', 'target')
        # Interrupt the second read. Only a completed observation can be
        # published and the remaining entry must be retried by a due run.
        run('audit-plan', 'local.checks', 'target', '7')
        env['CC_TEST_STOP_CHECK'] = '1'
        stopped = subprocess.run([tool, 'audit-run', 'local.checks', 'target'],
                                 env=env, capture_output=True, timeout=60)
        assert stopped.returncode == 2 and b'interrupted after 1 of 2' in stopped.stderr, stopped
        status = rows('audit-status', 'local.checks', '0', '2', 'all')
        assert status[1][4:9] == ['2', '1', '0', '0', '1']
        assert status[2][2] == 'verified' and status[3][2:5] == ['due', '0', '0']
        assert rows('audit-run', 'local.checks', 'target')[0][4:] == ['2', '0', '0', '0', '2']
        assert output.read_bytes() == data and output.stat().st_nlink == 1
        if not needs_read:
            assert output.stat().st_ino == published.st_ino
        assert output.parent.stat().st_mode & 0o777 == 0o555
        assert not any(k.startswith('user.ccurate.pending.') for k in os.listxattr(output.parent))
        assert os.listdir('target/.ccurate') == ['archive.ccr']
        facts = [json.loads(row) for row in run('export', 'target').splitlines()]
        assert len(facts) == 2 and sum(bool(fact['supplier']) for fact in facts) == 1
        run('restore', 'target', identifier, 'restore')
        restored = Path('restore/tree/critical-payload')
        assert restored.read_bytes() == data and os.getxattr(restored, 'user.original') == b'preserved'
    finally:
        for name in ('source', 'offline', 'target', 'restore'):
            folder = Path(name, 'tree')
            if folder.exists():
                folder.chmod(0o700)
        os.chdir('..')


if sys.platform == 'linux':
    cwd = os.getcwd()
    with tempfile.TemporaryDirectory() as work:
        try:
            os.chdir(work)
            os.environ['XDG_STATE_HOME'] = str(Path(work, 'state'))
            wrapped = wrapped_cli()
            for fault in ('linked', 'limited', 'metadata', 'permissions', 'bytes'):
                exercise(wrapped, fault)
        finally:
            os.chdir(cwd)
    print('Interrupted linking and audit, size limit, payload, metadata and recovery passed')
else:
    print('Skipping Linux transfer fault injection on this platform')
