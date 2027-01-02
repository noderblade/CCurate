"""Stop a disposable Linux copy at deterministic publication boundaries."""
import hashlib
import json
import os
from pathlib import Path
import resource
import shlex
import signal
import subprocess
import sys
import tempfile

from system import binary, first_copy, rows, run, scan


# Link only this test process with wrappers around the production object files.
# No runtime switches, fault handling hooks or test paths enter the shipped CLI.
wrappers = r"""
#define _GNU_SOURCE
#include <dirent.h>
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
#include "engine/transfer/move_note.h"
#include "ccurate/root.h"

int __real_renameat2(int, const char *, int, const char *, unsigned);
int __wrap_renameat2(int from, const char *old, int to, const char *name, unsigned flags)
{
    const char *point = getenv("CC_TEST_MOVE_STOP");
    if (point && !strcmp(point, "cancel"))
        raise(SIGKILL);
    int rc = __real_renameat2(from, old, to, name, flags);
    if (!rc && point && !strcmp(point, "mapping"))
        raise(SIGKILL);
    if (!rc && point && !strcmp(point, "uncertain")) {
        errno = EIO;
        return -1;
    }
    return rc;
}

int __real_cc_move_finish(struct cc_book *, int, const struct cc_move_note *, bool, struct cc_error *);
int __wrap_cc_move_finish(struct cc_book *book, int item, const struct cc_move_note *note,
                          bool marked, struct cc_error *err)
{
    const char *point = getenv("CC_TEST_MOVE_STOP");
    if (point && !strcmp(point, "cleanup"))
        raise(SIGKILL);
    return __real_cc_move_finish(book, item, note, marked, err);
}

int __real_cc_root_observe(int, struct cc_root_hint *);
int __wrap_cc_root_observe(int fd, struct cc_root_hint *hint)
{
    const char *fault = getenv("CC_TEST_DONOR_ROOT");
    struct stat wanted, actual;
    static unsigned visits;
    if (fault && !stat("locked-root", &wanted) && !fstat(fd, &actual) &&
        wanted.st_dev == actual.st_dev && wanted.st_ino == actual.st_ino &&
        (!strcmp(fault, "binding") || ++visits == 2)) {
        errno = !strcmp(fault, "pin-denied") ? EPERM : EIO;
        return -1;
    }
    return __real_cc_root_observe(fd, hint);
}

static int donor_fd = -1;
ssize_t __real_read(int, void *, size_t);
ssize_t __wrap_read(int fd, void *data, size_t count)
{
    if (fd == donor_fd && fd >= 0) {
        errno = EIO;
        return -1;
    }
    return __real_read(fd, data, count);
}

/* Fortified glibc builds may emit __read_chk at -O1 with sanitizers.
 * Preserve its bounds checking for every read outside the injected fault. */
#ifdef __GLIBC__
ssize_t __real___read_chk(int, void *, size_t, size_t);
ssize_t __wrap___read_chk(int fd, void *data, size_t count, size_t capacity)
{
    if (fd == donor_fd && fd >= 0) {
        errno = EIO;
        return -1;
    }
    return __real___read_chk(fd, data, count, capacity);
}
#endif

int __real_cc_stream(int, int, const struct cc_entry *, bool *, struct cc_error *);
int __wrap_cc_stream(int src, int dst, const struct cc_entry *entry, bool *changed,
                     struct cc_error *error)
{
    if (getenv("CC_TEST_BEFORE_ALTERNATE") && !strcmp(entry->path, "alternate"))
        kill(getpid(), SIGKILL);
    if (getenv("CC_TEST_DONOR_IO") && !strcmp(entry->path, "unreadable"))
        donor_fd = src;
    int rc = __real_cc_stream(src, dst, entry, changed, error);
    donor_fd = -1;
    return rc;
}

struct dirent64 *__real_readdir64(DIR *dir);
struct dirent64 *__wrap_readdir64(DIR *dir)
{
    static unsigned seen;
    struct dirent64 *item = __real_readdir64(dir);
    const char *fault = getenv("CC_TEST_SCAN_LISTING");
    if (fault && item && item->d_name[0] != '.' && ++seen == 2) {
        if (!strcmp(fault, "cancel")) {
            raise(SIGINT);
            return item;
        }
        errno = EIO;
        return NULL;
    }
    return item;
}

ssize_t __real_fgetxattr(int fd, const char *key, void *data, size_t length);
ssize_t __wrap_fgetxattr(int fd, const char *key, void *data, size_t length)
{
    const char *fault = getenv("CC_TEST_SCAN_ATTR");
    if (fault && !strcmp(key, "user.unavailable")) {
        if (!strcmp(fault, "limit")) {
            return 16 * 1024 * 1024 - 128;
        }
        errno = EACCES;
        return -1;
    }
    if (fault && !strcmp(key, "user.available")) {
        if (length >= 3) {
            memcpy(data, "yes", 3);
        }
        return 3;
    }
    return __real_fgetxattr(fd, key, data, length);
}

ssize_t __real_flistxattr(int fd, char *keys, size_t length);
ssize_t __wrap_flistxattr(int fd, char *keys, size_t length)
{
    struct stat s;
    const char *fault = getenv("CC_TEST_SCAN_ATTR");
    if (fault && !fstat(fd, &s) && S_ISREG(s.st_mode) && s.st_size == 17) {
        if (!strcmp(fault, "stop-scan") || !strcmp(fault, "kill-scan")) {
            raise(!strcmp(fault, "stop-scan") ? SIGINT : SIGKILL);
            return 0;
        }
        if (!strcmp(fault, "partial") || !strcmp(fault, "limit")) {
            const char names[] = "user.unavailable\0user.available";
            if (length >= sizeof(names)) {
                memcpy(keys, names, sizeof(names));
            }
            return sizeof(names);
        }
        if (!strcmp(fault, "disconnect")) {
            if (rename("source", "removed") || mkdir("source", 0700)) {
                _exit(80);
            }
        } else {
            errno = !strcmp(fault, "denied") ? EACCES : ENOTSUP;
            return -1;
        }
    }
    return __real_flistxattr(fd, keys, length);
}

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

int __real_cc_sync(int fd);
int __wrap_cc_sync(int fd)
{
    int rc = __real_cc_sync(fd);
    if (!rc && getenv("CC_TEST_EARLY_REPLACE") && !access("early/tree", F_OK) &&
        access("early/saved", F_OK)) {
        if (rename("early/tree", "early/saved") || mkdir("early/tree", 0700))
            abort();
    }
    return rc;
}

int __real_cc_discard(int dir, const char *name, int owned);
int __wrap_cc_discard(int dir, const char *name, int owned)
{
    int rc = __real_cc_discard(dir, name, owned);
    if (!rc && getenv("CC_TEST_REPLACE_RESTORE")) {
        if (rename("swap/tree", "swap/saved") || mkdir("swap/tree", 0700))
            abort();
    }
    if (!rc && getenv("CC_TEST_CANCEL_RESTORE"))
        raise(SIGINT);
    return rc;
}

int __wrap_linkat(int oldfd, const char *old, int newfd, const char *name, int flags)
{
    if (getenv("CC_TEST_DENY_ANON_LINK") && !strcmp(name, "fallback.cci")) {
        errno = EPERM;
        return -1;
    }
    if (getenv("CC_TEST_RACE_CATALOG") && !strcmp(name, "concurrent.cci")) {
        int fd = openat(newfd, name, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if ((fd < 0 && errno != EEXIST) ||
            (fd >= 0 && (write(fd, "existing", 8) != 8 || close(fd))))
            _exit(80);
    }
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
    glib = shlex.split(subprocess.check_output(['pkg-config', '--libs', 'glib-2.0'], text=True))
    cmd = compiler + options + ['-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', '-x',
                                'none', str(out / 'engine/cli/main.o'), str(out / 'libccurate.a'),
                                '-Wl,--wrap=cc_verify_observation', '-Wl,--wrap=cc_verify_fd',
                                '-Wl,--wrap=renameat2', '-Wl,--wrap=cc_move_finish',
                                '-Wl,--wrap=cc_discard', '-Wl,--wrap=cc_sync', '-Wl,--wrap=cc_stream',
                                '-Wl,--wrap=cc_root_observe', '-Wl,--wrap=__read_chk',
                                '-Wl,--wrap=fgetxattr', '-Wl,--wrap=flistxattr', '-Wl,--wrap=readdir64',
                                '-Wl,--wrap=linkat', '-Wl,--wrap=read', '-Wl,--wrap=fchmod', '-lcrypto', '-lzstd', *glib,
                                '-lm', '-pthread', '-o', 'interrupt']
    subprocess.run(cmd, check=True, input=wrappers.encode(), timeout=60)
    return Path('interrupt').resolve()


def interrupted_move(tool):
    """Crash on each side of the physical rename and ledger publication."""
    for stop_at in ('cancel', 'mapping', 'uncertain', 'cleanup'):
        phase = 'mapping' if stop_at == 'uncertain' else stop_at
        root = Path('move-' + stop_at)
        root.mkdir()
        os.chdir(root)
        try:
            Path('source/dir').mkdir(parents=True)
            Path('source/dir/zero').touch()
            Path('out').mkdir()
            run('init', 'p', 'Empty move')
            uid = scan('p', 'source')
            run('add', 'p', uid, 'dir', 'old')
            run('approve', 'p')
            first_copy('p', 'out')
            verbs = ('archive-manage', 'p', 'out')
            old, new = 'old/zero', 'next%'
            token = run(*verbs, 'review-relocate', old, new).split('\t')[1]
            stop = subprocess.run([tool, *verbs, 'relocate', old, new, token],
                                  env=dict(os.environ, CC_TEST_MOVE_STOP=stop_at), timeout=15)
            expected = 1 if stop_at == 'uncertain' else -signal.SIGKILL
            assert stop.returncode == expected, (stop_at, stop.returncode)
            existing = Path('out', old if phase == 'cancel' else new)
            assert existing.is_file()
            ledger = Path('out/.ccurate/archive.ccr')
            snapshot = ledger.read_bytes()
            run('preflight', 'p', 'out', expected=1)
            run(*verbs, 'review-relocate', old, new, expected=1)
            report = rows(*verbs, 'review-interrupted-move', '--links')
            assert report[1] == ['relocation', phase, old, 'next%25'], report
            assert report[0][2] == '1' and report[2][0] == 'link'
            recovery = report[0][1]
            run(*verbs, 'finish-move', token, expected=1)
            if phase == 'mapping':
                existing.rename('moved-aside')
                existing.touch()
                run(*verbs, 'review-interrupted-move', expected=1)
                run(*verbs, 'finish-move', recovery, expected=1)
                existing.unlink()
                Path('moved-aside').rename(existing)
                Path('out', old).touch()
                run(*verbs, 'review-interrupted-move', expected=1)
                Path('out', old).unlink()
            assert ledger.read_bytes() == snapshot
            run(*verbs, 'finish-move', recovery)
            assert (ledger.read_bytes() != snapshot) == (phase == 'mapping')
            assert existing.is_file() and not os.listxattr(existing)
            run(*verbs, 'review-interrupted-move', expected=1)
            run('audit', 'out')
        finally:
            os.chdir('..')
    print('Interrupted empty move cancellation, verified mapping and marker cleanup passed')


def initial_resume(tool):
    """Stop after several reads and prove the cursor follows raw names after edits."""
    Path('resume').mkdir()
    os.chdir('resume')
    try:
        root = Path('source')
        (root / 'x').mkdir(parents=True)
        (root / 'x!').mkdir()
        for name in ('a', 'b', 'c', 'd', 'x/raw', 'x!/raw', 'skip'):
            (root / name).write_bytes(name.encode())
        (root / 'x!/stop').write_bytes(b'z' * 17)
        run('init', 'session', 'Resume checks')
        args = ['session', 'scan.cci', 'source', 'Library', 'Fresh', 'skip']
        project = Path('session').read_bytes()

        def stopped(verb, abrupt=False):
            fault = 'kill-scan' if abrupt else 'stop-scan'
            proc = subprocess.run([tool, verb, *args], env={**os.environ, 'CC_TEST_SCAN_ATTR': fault},
                                  capture_output=True, timeout=60)
            assert proc.returncode == (-signal.SIGKILL if abrupt else 1), proc
            assert b'runtime error:' not in proc.stderr, proc
            assert not Path(args[1]).exists() and project == Path('session').read_bytes()
            return proc

        first = stopped('scan')
        if b'lacks stable root evidence' in first.stderr:
            run('scan-resume', *args, expected=1)
            print('Source lacks stable birth time. Unsafe checkpoint reuse rejected')
            return
        checkpoint, = Path().glob('.ccurate-scan-*')
        before = checkpoint.read_bytes()
        assert checkpoint.stat().st_mode & 0o777 == 0o600
        run('scan-resume', *args[:-1], expected=1)
        root.rename('original')
        root.mkdir()
        run('scan-resume', *args, expected=1)
        root.rmdir()
        Path('original').rename(root)
        assert before == checkpoint.read_bytes()
        corrupt = bytearray(before)
        corrupt[-1] ^= 0x40
        checkpoint.write_bytes(corrupt)
        run('scan-resume', *args, expected=1)
        assert not Path('scan.cci').exists()
        checkpoint.write_bytes(before + b'\x02\x00')
        (root / 'a').unlink()
        (root / 'aa').write_bytes(b'added')
        (root / 'x!/second').write_bytes(b'continued')
        original = (root / 'c').stat()
        (root / 'c').write_bytes(b'C')
        os.utime(root / 'c', ns=(original.st_atime_ns, original.st_mtime_ns))
        stopped('scan-resume')
        extended = checkpoint.read_bytes()
        assert extended.startswith(before) and len(extended) > len(before)
        resumed = subprocess.run([binary, 'scan-resume', *args], capture_output=True, timeout=60)
        assert resumed.returncode == 0 and b'reused=5 ' in resumed.stderr, resumed
        assert not checkpoint.exists()
        source = resumed.stdout.decode().strip()
        names = {r[2]: r[-1] for r in rows('list', 'session', source, '', '0', '50')
                 if r[1] == 'file'}
        assert set(names) == {'aa', 'b', 'c', 'd'} and names['c'] == hashlib.sha512(b'C').hexdigest()
        run('verify', 'scan.cci')
        run('verify', 'session')
        project = Path('session').read_bytes()
        args[1] = 'second.cci'
        stopped('scan', abrupt=True)
        anonymous = False
        if hasattr(os, 'O_TMPFILE'):
            try:
                fd = os.open('.', os.O_TMPFILE | os.O_RDWR, 0o600)
            except OSError:
                pass
            else:
                os.close(fd)
                anonymous = True
                assert not list(Path().glob('second.cci.new.*'))
        recovered = subprocess.run([binary, 'scan-resume', *args], capture_output=True, timeout=60)
        assert recovered.returncode == 0 and b'reused=0 ' not in recovered.stderr, recovered
        assert not list(Path().glob('.ccurate-scan-*'))
        run('verify', 'second.cci')
        source = recovered.stdout.decode().strip()
        # A stable folder refresh need not replace the publication. Allow one
        # traversal for directory atime to settle before comparing the bytes.
        run('incremental', 'session', source, 'x')
        before = Path('second.cci').read_bytes()
        same = subprocess.run([binary, 'incremental', 'session', source, 'x'],
                              capture_output=True, timeout=60, check=True)
        assert b'Folder unchanged' in same.stderr and before == Path('second.cci').read_bytes()
        run('incremental', 'session', source)
        before = Path('second.cci').read_bytes()
        full = subprocess.run([binary, 'incremental', 'session', source],
                              capture_output=True, timeout=60, check=True)
        after = Path('second.cci').read_bytes()
        assert b'Retained all checked' in full.stderr and before[4096:] == after[4096:]
        assert before[101:138] != after[101:138]
        run('verify', 'second.cci')
        if anonymous:
            args[1] = 'fallback.cci'
            subprocess.run([tool, 'scan', *args], env={**os.environ, 'CC_TEST_DENY_ANON_LINK': '1'},
                           capture_output=True, timeout=60, check=True)
            run('verify', 'fallback.cci')
            assert not list(Path().glob('fallback.cci.new.*'))
            before = Path('session').read_bytes()
            args[1] = 'concurrent.cci'
            race = subprocess.run([tool, 'scan', *args],
                                  env={**os.environ, 'CC_TEST_RACE_CATALOG': '1'},
                                  capture_output=True, timeout=60)
            assert race.returncode == 1 and Path(args[1]).read_bytes() == b'existing', race
            assert Path('session').read_bytes() == before
    finally:
        os.chdir('..')
    print('Initial scan resumed after cancellation and crash. Altered inputs rechecked')


def interrupted_scan(tool):
    Path('scan').mkdir()
    os.chdir('scan')
    try:
        Path('source').mkdir()
        Path('source/a').write_bytes(b'a' * 17)
        Path('source/b').write_bytes(b'another file')
        run('init', 'session', 'Interrupted source')
        identifier = scan('session', 'source')
        before = [Path(file).read_bytes() for file in ('source.ccs', 'session')]

        def refresh(name, value, code):
            proc = subprocess.run([tool, 'incremental', 'session', identifier],
                                  env={**os.environ, name: value}, capture_output=True, timeout=60)
            assert proc.returncode == code and b'runtime error:' not in proc.stderr, proc
            if code:
                assert before == [Path(file).read_bytes() for file in ('source.ccs', 'session')]
            return proc.stderr

        cancelled = refresh('CC_TEST_SCAN_LISTING', 'cancel', 1)
        assert b'Scan cancelled while listing source root' in cancelled, cancelled
        failed = refresh('CC_TEST_SCAN_LISTING', 'error', 1)
        assert b'Incomplete directory listing at source root: ' in failed, failed
        assert b'cancelled' not in failed and not list(Path().glob('source.ccs.new.*'))
        refresh('CC_TEST_SCAN_ATTR', 'disconnect', 1)
        Path('source').rmdir()
        Path('removed').rename('source')
        refresh('CC_TEST_SCAN_ATTR', 'denied', 0)
        issue, = rows('unverified', 'session', identifier, '0', '--details')
        assert issue[:4] == ['metadata', '17', 'a', 'Verified'] and 'denied' in issue[4], issue
        assert rows('retry', 'session', identifier, 'a') == [['resolved', '1', '0']]
        for fault, reason in [('partial', 'denied'), ('limit', 'limit')]:
            refresh('CC_TEST_SCAN_ATTR', fault, 0)
            issue, = rows('unverified', 'session', identifier, '0', '--details')
            assert issue[3] == 'Verified' and reason in issue[4], issue
            facts = rows('locations', 'session', identifier, 'a', '0', '1', '--embedded')
            assert ['attribute', 'binary', 'user.available', '3 bytes', '796573'] in facts, facts
        refresh('CC_TEST_SCAN_ATTR', 'unsupported', 0)
        assert not rows('unverified', 'session', identifier, '0', '--details')
        details = rows('locations', 'session', identifier, 'a', '0', '1', '--embedded')
        assert details[0][4] == '1'
        assert any(row[0] == 'attribute' and 'unsupported' in row[3] for row in details)
        run('verify', 'source.ccs')
    finally:
        os.chdir('..')
    print('Interrupted source listing, replaced root and independently denied metadata passed')


def limited_write(limit=1024 * 1024):
    # Ask the kernel to fail the oversized write instead of delivering SIGXFSZ.
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (limit, limit))


def limited_refresh():
    """An incomplete catalog replacement cannot invalidate the previous approval."""
    Path('bounded/drive').mkdir(parents=True)
    os.chdir('bounded')
    try:
        for i in range(1024):
            Path(f'drive/file-{i:04d}').write_bytes(i.to_bytes(4, 'little'))
        run('init', 'session', 'Constrained catalog replacement')
        uid = scan('session', 'drive')
        run('add', 'session', uid, 'file-0000', 'chosen')
        run('approve', 'session')

        def snapshot():
            return Path('drive.ccs').read_bytes(), Path('session').read_bytes(), run('plan', 'session')

        before = snapshot()
        cap = 32768
        assert len(before[0]) > cap
        Path('drive/extra').write_bytes(b'extra')
        proc = subprocess.run([binary, 'refresh', 'session', uid], capture_output=True,
                              preexec_fn=lambda: limited_write(cap), timeout=60)
        assert proc.returncode == 1 and proc.stderr and b'runtime error:' not in proc.stderr, proc
        assert snapshot() == before and not list(Path().glob('drive.ccs.new.*'))
        run('verify', 'drive.ccs')
        run('verify', 'session')
        run('refresh', 'session', uid)
        after = snapshot()
        assert after[0] != before[0] and after[2] == before[2]
        run('verify', 'drive.ccs')
        run('verify', 'session')
    finally:
        os.chdir('..')
    print('Constrained refresh preserved the previous catalog and approval through a checked retry')


def unavailable_roots(tool):
    """Distinguish a failed binding, lost access during pinning and an unbound disk."""
    Path('root-waits').mkdir()
    os.chdir('root-waits')
    try:
        for folder in ('locked-root', 'out'):
            Path(folder).mkdir()
        Path('locked-root/original').write_bytes(b'input')
        run('init', 'session', 'Root diagnostics')
        uid = scan('session', 'locked-root')
        run('add', 'session', uid, 'original', 'placement')
        run('approve', 'session')
        for fault in ('binding', 'pin-denied', 'pin-io', 'access'):
            if fault == 'access' and not os.geteuid():
                continue
            if fault == 'access':
                Path('locked-root').chmod(0)
            env = dict(os.environ)
            if fault != 'access':
                env['CC_TEST_DONOR_ROOT'] = fault
            command = [tool, 'execute', 'session', 'out']
            if fault == 'binding':
                command.append('--interactive')
            proc = subprocess.run(command, env=env, input=b'COPY\n', capture_output=True, timeout=60)
            assert proc.returncode == 2 and b'runtime error:' not in proc.stderr, (fault, proc)
            if fault.startswith('pin-'):
                assert b'Source unavailable or replaced before copy' in proc.stderr, proc
            history, wait = rows('job-progress', 'session', '0', '1')
            reason = 'Source access denied' if fault in ('pin-denied', 'access') else 'Source I/O failure'
            assert history[3:5] == ['same-revision', 'waiting'] and wait[1] == 'placement'
            assert wait[3].startswith(reason) and wait[5:] == [uid, 'original'], (fault, wait)
            assert not Path('out/placement').exists()
        Path('locked-root').chmod(0o700)
        run('execute', 'session', 'out')
        run('verify-migration', 'session', 'out')
    finally:
        Path('locked-root').chmod(0o700)
        os.chdir('..')
    print('Binding and pinned source root diagnostics, cold reads and retry passed')


def donor_waits(tool):
    """Cold reads of the job history distinguish waits and preserve exact donor names."""
    import fcntl

    Path('donors').mkdir()
    os.chdir('donors')
    try:
        for folder in ('one', 'two', 'out'):
            Path(folder).mkdir()
        locked = os.fsdecode(b'locked%\t\xff')
        Path('one', locked).write_bytes(b'copy')
        Path('one/good').write_bytes(b'good')
        Path('two/alternate').write_bytes(b'copy')
        run('init', 'session', 'Lock and alternate')
        first, second = scan('session', 'one'), scan('session', 'two')
        run('add', 'session', first, 'good', 'A', locked, 'B%\t')
        run('unbind', 'session', second)
        run('approve', 'session')
        with Path('one', locked).open('rb') as handle:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
            from system import first_copy
            first_copy('session', 'out', expected=2)
            history, states, wait = rows('job-progress', 'session', '0', '10', '--states')
            assert history[3:5] == ['same-revision', 'waiting'], history
            assert states == ['states', '1', '4', '1', '4', '0', '0', '0', '0'], states
            assert wait[:3] == ['unfinished', 'B%25%09', '4'] and 'locked' in wait[3], wait
            assert wait[5:] == [first, 'locked%25%09%FF'], wait
            assert not Path('out/B%\t').exists()
        run('execute', 'session', 'out')
        run('verify-migration', 'session', 'out')
        assert Path('out/B%\t').read_bytes() == b'copy'

        for folder in ('primary', 'backup', 'target'):
            Path(folder).mkdir()
        for name in ('unreadable', 'changed', 'denied', 'stable'):
            Path('primary', name).write_bytes(name.encode())
        Path('backup/approved').write_bytes(b'changed')
        run('init', 'project', 'Source errors')
        a, b = scan('project', 'primary'), scan('project', 'backup')
        run('unbind', 'project', b)
        run('add', 'project', a, 'unreadable', 'one', 'changed', 'two', 'denied', 'three')
        run('approve', 'project')
        Path('primary/changed').write_bytes(b'CHANGED')
        if os.geteuid():
            Path('primary/denied').chmod(0)
        proc = subprocess.run([tool, 'execute', 'project', 'target', '--interactive'],
                              env=dict(os.environ, CC_TEST_DONOR_IO='1'), input=b'COPY\n',
                              capture_output=True, timeout=60)
        assert proc.returncode == 2, proc
        history, *waits = rows('job-progress', 'project', '0', '10')
        assert history[3:5] == ['same-revision', 'waiting'], history
        expected = {'one': ('Source I/O failure', 'unreadable'), 'two': ('Source changed', 'changed')}
        if os.geteuid():
            expected['three'] = ('Source access denied', 'denied')
            Path('primary/denied').chmod(0o644)
        assert len(waits) == len(expected), waits
        for offset, row in enumerate(waits):
            reason, path = expected[row[1]]
            assert row[3].startswith(reason) and row[5:] == [a, path], row
            assert rows('job-progress', 'project', str(offset), '1') == [history, row]
            assert not Path('target', row[1]).exists()
        run('bind', 'project', b, 'backup')
        run('execute', 'project', 'target')
        run('verify-migration', 'project', 'target')
        assert Path('target/two').read_bytes() == b'changed'
    finally:
        os.chdir('..')
    print('Durable lock, access, read and change diagnostics, retry and exact alternate passed')


def donor_changes(tool):
    """Both changed candidates must be current before the alternate is read."""
    for case in ('before-alternate', 'failed-correction', 'after-alternate'):
        Path(case).mkdir()
        os.chdir(case)
        try:
            for name in ('primary', 'backup', 'target'):
                Path(name).mkdir()
            for path in ('primary/chosen', 'primary/alias', 'backup/alternate'):
                Path(path).write_bytes(b'old!')
            Path('primary/chosen').chmod(0o640)
            Path('backup/alternate').chmod(0o600)
            Path('primary/anchor').write_bytes(b'independent source evidence')
            if case == 'failed-correction':
                for i in range(1024):
                    Path(f'primary/file-{i:04d}').write_bytes(i.to_bytes(4, 'little'))
            run('init', 'session', 'Immediate supplier correction')
            uid = scan('session', 'primary')
            alternate = scan('session', 'backup')
            run('add', 'session', uid, 'chosen', 'critical-payload')
            run('approve', 'session')
            before = Path('primary.ccs').read_bytes()
            for name, payload in [('chosen', b'new1'), ('alias', b'new2')]:
                path = Path('primary', name)
                st = path.stat()
                path.write_bytes(payload)
                os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))
            env = os.environ.copy()
            if case == 'before-alternate':
                env['CC_TEST_BEFORE_ALTERNATE'] = '1'
            elif case == 'after-alternate':
                env['CC_TEST_INTERRUPT_LINK'] = '1'
            limit = case == 'failed-correction'
            proc = subprocess.run([tool, 'execute', 'session', 'target', '--interactive'],
                                  env=env, input=b'COPY\n', capture_output=True,
                                  preexec_fn=(lambda: limited_write(32768)) if limit else None,
                                  timeout=60)
            assert b'runtime error:' not in proc.stderr, proc
            output = Path('target/critical-payload')
            if limit:
                assert len(before) > 32768 and proc.returncode == 1, proc
                assert b'Review source' in proc.stderr, proc
                assert not output.exists() and Path('primary.ccs').read_bytes() == before
                assert rows('status', 'session')[0][2] == '0'
                continue
            assert proc.returncode == -signal.SIGKILL, proc
            status = rows('status', 'session')
            assert status[0][2] == '1' and status[1][13] == 'current', status
            actual = {r[2]: r[-1] for r in rows('list', 'session', uid, '')}
            assert actual['chosen'] == hashlib.sha512(b'new1').hexdigest()
            assert actual['alias'] == hashlib.sha512(b'new2').hexdigest()
            if case == 'before-alternate':
                assert not output.exists()
            run('execute', 'session', 'target')
            run('verify-migration', 'session', 'target')
            assert output.read_bytes() == b'old!' and output.stat().st_mode & 0o777 == 0o640
            facts = [json.loads(row) for row in run('export', 'target').splitlines()]
            assert len(facts) == 3 and [r['uuid'] for r in facts if r['supplier']] == [alternate]
        finally:
            os.chdir('..')
    print('Supplier corrections precede alternate reads and survive interrupted publication')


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
            summary = rows('job-progress', 'session', '--states')
            completed = int(case == 'metadata')
            assert summary == [local[0], [
                'states', str(completed), str(completed * len(data)), '0', '0',
                str(1 - completed), '0', '1', str((1 - completed) * len(data))
            ]], summary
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
        if case == 'linked':
            # A substitute directory must never receive the child.
            Path('early').mkdir()
            early = subprocess.run([tool, 'restore', 'target', identifier, 'early'],
                                   env={**os.environ, 'CC_TEST_EARLY_REPLACE': '1'},
                                   capture_output=True, timeout=60)
            assert early.returncode == 1, early
            assert not list(Path('early/tree').iterdir())
            assert not list(Path('early/saved').iterdir())
            # A directory replaced after publishing a verified child must
            # never receive the original directory's permissions.
            for destination, fault in [('swap', 'REPLACE'), ('cancel', 'CANCEL')]:
                Path(destination).mkdir()
                switched = subprocess.run([tool, 'restore', 'target', identifier, destination],
                                          env={**os.environ, 'CC_TEST_' + fault + '_RESTORE': '1'},
                                          capture_output=True, timeout=60)
                assert switched.returncode == 1, switched
                assert Path(destination, 'tree').stat().st_mode & 0o777 == 0o700
                child = 'saved' if destination == 'swap' else 'tree'
                assert Path(destination, child, 'critical-payload').read_bytes() == data
                run('restore', 'target', identifier, destination, expected=1)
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
            interrupted_move(wrapped)
            initial_resume(wrapped)
            interrupted_scan(wrapped)
            limited_refresh()
            unavailable_roots(wrapped)
            donor_waits(wrapped)
            donor_changes(wrapped)
            for fault in ('linked', 'limited', 'metadata', 'permissions', 'bytes'):
                exercise(wrapped, fault)
        finally:
            os.chdir(cwd)
    print('Interrupted linking and audit, size limit, payload, metadata and recovery passed')
else:
    print('Skipping Linux transfer fault injection on this platform')
