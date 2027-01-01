"""Physical folders are separate from draft edits and require fresh consent."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

from system import binary, first_copy, run, scan


def folder(path, *args, expected=0):
    return run('archive-folder', 'project', 'archive', path, *args, expected=expected)


def preview(path):
    kind, token, count, uuid = folder(path).split('\t')
    assert kind == 'review' and len(token) == 64 and count == '1' and len(uuid) == 36
    return token


def interrupted():
    # Interrupt the test binary after the private directory marker is durable.
    if not sys.platform.startswith('linux'):
        return
    wrapper = r"""
#include <errno.h>
#include <sys/xattr.h>
int __wrap_fremovexattr(int fd, const char *name) {
    (void)fd;
    (void)name;
    errno = EIO;
    return -1;
}
"""
    out = binary.parent
    compiler = shlex.split(os.environ.get('CC', 'cc'))
    flags = (out / 'configuration').read_text().split()
    flags = sorted({flag for flag in flags if flag.startswith('-fsanitize=')})
    glib = shlex.split(subprocess.check_output(['pkg-config', '--libs', 'glib-2.0'], text=True))
    cmd = compiler + flags + ['-x', 'c', '-', '-x', 'none', str(out / 'engine/cli/main.o'),
                              str(out / 'libccurate.a'), '-Wl,--wrap=fremovexattr', '-lcrypto',
                              '-lzstd', *glib, '-lm', '-pthread', '-o', 'interrupt']
    subprocess.run(cmd, check=True, input=wrapper.encode(), timeout=60)
    old = preview('pending')
    proc = subprocess.run(['./interrupt', 'archive-folder', 'project', 'archive', 'pending', old],
                          capture_output=True, timeout=60)
    assert proc.returncode == 1, proc
    path = Path('archive/pending')
    assert any(name.startswith('user.ccurate.pending.') for name in os.listxattr(path))
    folder('pending', old, expected=1)
    path.rename('archive/away')
    path.mkdir(mode=0o700)
    folder('pending', expected=1)
    path.rmdir()
    Path('archive/away').rename(path)
    inode = path.stat().st_ino
    assert folder('pending', preview('pending')) == 'completed\t1'
    assert path.stat().st_ino == inode and not os.listxattr(path)


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    os.environ['XDG_STATE_HOME'] = str(Path(work, 'state'))
    Path('source/selected').mkdir(parents=True)
    Path('source/selected/original').write_bytes(b'Original')
    Path('archive').mkdir()
    Path('other').mkdir()
    run('init', 'project', 'Folder review')
    uid = scan('project', 'source')
    run('add', 'project', uid, 'selected', 'kept')
    run('approve', 'project')
    folder('new', expected=1)
    first_copy('project', 'archive')
    run('archive-folder', 'project', 'other', 'new', expected=1)
    saved = Path('project').read_bytes()
    ledger = Path('archive/.ccurate/archive.ccr')
    original = ledger.read_bytes()
    when = Path('archive/kept').stat().st_mtime_ns
    Path('archive/alias').symlink_to('kept')
    for bad in ('', '/bad', 'missing/new', 'alias/new', '../escape', '.ccurate/new',
                'kept', 'kept/original', 'kept/original/child'):
        folder(bad, expected=1)
    Path('archive/alias').unlink()
    invalidated = preview('untouched')
    Path('archive/other').mkdir()
    folder('untouched', invalidated, expected=1)
    Path('archive/other').rmdir()
    os.utime('archive/kept', ns=(when, when - 1000000000))
    folder('kept/test', expected=1)
    os.utime('archive/kept', ns=(when, when))
    stale = preview('later')
    token = preview('kept/new')
    folder('kept/changed', token, expected=1)
    folder('kept/new', 'wrong', expected=1)
    assert not Path('archive/kept/new').exists()
    assert not Path('archive/missing').exists()
    assert ledger.read_bytes() == original
    assert folder('kept/new', token) == 'completed\t1'
    folder('later', stale, expected=1)
    folder('kept/new', token, expected=1)
    assert Path('archive/kept').stat().st_mtime_ns == when
    assert Path('archive/kept/new').stat().st_mode & 0o777 == 0o700
    rows = [json.loads(row) for row in run('export', 'archive').splitlines()]
    new = next(row for row in rows if row['destination'] == 'kept/new')
    assert new['status'] == 'new-folder' and new['origins'] == 0 and new['uuid'] is None
    token = preview('occupied')
    Path('archive/occupied').mkdir(mode=0o700)
    folder('occupied', token, expected=1)
    Path('archive/occupied').rmdir()
    interrupted()
    run('archive-verify', 'archive')
    run('audit', 'archive')
    assert saved == Path('project').read_bytes()
    assert Path('source/selected/original').read_bytes() == b'Original'
    print('Bound physical folder preview, identity, conflicts, parent metadata and recovery passed')
