"""Opt-in Linux capability test. Run in an empty scratch directory.

    python3 /path/to/tests/closeout_scale.py /path/to/out

--reuse accepts ten previously generated, detached --repeated-volume catalogs.
Only catalog enumeration is synthetic. Each following command reopens the project.
"""
from pathlib import Path
import hashlib
import os
import resource
import shlex
import signal
import subprocess
import sys
import time

out = Path(sys.argv[1]).resolve()
binary = out / 'ccurate'
million = 1_000_000
rows = 17 * million
marked = million
placements = marked // 5
gib = 1024 ** 3


def limit():
    resource.setrlimit(resource.RLIMIT_AS, (4 * gib, 4 * gib))


def scratch(pid):
    # Include anonymous temporary storage, also when the file is unlinked.
    files = {}
    for fd in Path('/proc', str(pid), 'fd').glob('*'):
        try:
            if os.readlink(fd).endswith(' (deleted)'):
                stat = fd.stat()
                files[stat.st_dev, stat.st_ino] = stat.st_blocks * 512
        except (FileNotFoundError, ProcessLookupError):
            pass
        except PermissionError:
            # Exit can revoke readlink access just before the fd disappears.
            # A persistent denial would invalidate the scratch measurement.
            if fd.name in os.listdir(fd.parent):
                raise
    return sum(files.values())


def run(action, *args, expected=0, input_data=None, program=binary, interrupt=False):
    started = time.monotonic()
    largest = 0
    sent = False
    with open('output', 'wb') as stdout, open('diagnostic', 'wb') as stderr:
        with subprocess.Popen([program, *args], stdout=stdout, stderr=stderr, preexec_fn=limit,
                              stdin=subprocess.PIPE) as proc:
            if input_data:
                proc.stdin.write(input_data)
            proc.stdin.close()
            while True:
                pid, code, stats = os.wait4(proc.pid, os.WNOHANG)
                if pid:
                    proc.returncode = os.waitstatus_to_exitcode(code)
                    break
                largest = max(largest, scratch(proc.pid))
                if interrupt and not sent and largest:
                    proc.send_signal(signal.SIGINT)
                    sent = True
                time.sleep(0.05)
    print(action, 's=%.2f' % (time.monotonic() - started), 'rss_KiB=', stats.ru_maxrss,
          'sampled_scratch_bytes=', largest, 'exit=', proc.returncode, flush=True)
    assert largest <= 2 * gib and stats.ru_maxrss < 4 * gib // 1024
    assert proc.returncode == expected and sent == interrupt, Path('diagnostic').read_bytes()[-500:]
    with open('output', 'rb') as result:
        return result.read(8192).decode().splitlines()


def input_set():
    if '--reuse' not in sys.argv:
        Path('input').mkdir()
        for i in range(10):
            run('publish', '--repeated-volume', str(rows), str(i), program=out / 'catalog-scale')
        Path('input').rename('detached')
    assert not Path('input').exists()
    assert not Path('p').exists()
    Path('target').mkdir()
    run('init', 'init', 'p', 'Offline closeout')
    ids = [run('attach', 'attach', 'p', f'{i}.cci')[0] for i in range(10)]
    assert len(set(ids)) == 10
    status = run('open', 'status', 'p')
    assert len(status) == 11
    for line in status[1:]:
        assert line.split('\t')[5:10] == [str(rows), '3400000', str(17 * rows), '57800000', '0']
    comparison = run('compare', 'compare', 'p')
    assert 'total\t18700000\t317900000' in comparison
    assert 'bucket\t10\t1700000\t28900000' in comparison
    assert 'bucket\t1\t17000000\t289000000' in comparison
    pairs = [r.split('\t') for r in comparison if r.startswith('pair\t')]
    assert len(pairs) == 45 and all(r[3:] == ['1700000', '28900000'] for r in pairs)
    return ids[-1]


def exercise(uid):
    scope = ['directory', uid, '', 'DSC_169', 'all']
    last = run('final-input', 'directory', 'p', uid, '', 'name', 'DSC_169', str(marked - 1), '1')
    assert last[0] == 'page\t1000000\t17000000\t999999'
    assert last[1].startswith('row\tfile\tDSC_169999999.ARW\t17\t')
    run('mark', 'scope', 'p', '--mark', *scope)
    assert Path('output').read_bytes().endswith(b'whole\n')
    impact = run('preview', 'impact-results', 'p', '--from', 'Batch', *scope)
    assert impact[:3] == ['impact\t200000\t3400000\t800000\t3400000', 'skipped\t0',
                          'summary\t17000000\t3400000\t0\t0\t0'], impact[:3]
    # The impact command emits exact totals above plus up to 100 examples.
    assert len(Path('output').read_bytes().splitlines()) == 103
    added = run('place', 'add-results', 'p', '--from', 'Batch', *scope)
    assert added == ['Added 200000 placements, 800000 already covered, 0 skipped'], added
    run('move', 'move', 'p', 'Batch', 'Moved')
    plan('Moved')
    run('undo', 'undo', 'p')
    plan('Batch')
    run('approve', 'approve', 'p')
    assert run('reopen', 'status', 'p')[0].startswith('project\tOffline closeout\t1\t200000\t3400000\t')
    plan('Batch')
    recover(uid)
    preflight = run('preflight', 'preflight', 'p', 'target')
    assert any(line.startswith('New files    200000 ') for line in preflight)
    assert not list(Path('target').iterdir())
    # Give the first and last placements real, matching target bytes.
    Path('target/Batch').mkdir()
    for serial in (169000000, 169999995):
        key = serial // 5
        target = Path(f'target/Batch/DSC_{serial:09}.ARW')
        target.write_bytes(f'DSC_{key:09}.ARW'.encode())
        target.chmod(0o644)
        stamp = 1750000000000000000 + 81937 * key
        os.utime(target, ns=(stamp, stamp))
    run('offline', 'execute', 'p', 'target', '--interactive', expected=2, input_data=b'COPY\n')
    actual = run('migration', 'verify-migration', 'p', 'target', expected=2)
    assert len(actual) == 6 and {line.split('\t')[0] for line in actual} == {
        'expected', 'verified', 'missing', 'pending', 'unexpected', 'mismatch'}
    for line in actual:
        label, count, size = line.split('\t')
        n = {'expected': placements, 'pending': placements - 2, 'verified': 2}.get(label, 0)
        assert (int(count), int(size)) == (n, 17 * n)
    print('catalog_bytes=', [Path(f'{i}.cci').stat().st_size for i in range(10)],
          'project_bytes=', Path('p').stat().st_size,
          'ledger_bytes=', Path('target/.ccurate/archive.ccr').stat().st_size)
    print('170M paths, 18.7M groups, 1M marked, 200k approved, 199998 pending, 2 verified')


def plan(folder):
    last = run('final-output', 'plan', 'p', str(placements - 1), '1')
    assert len(last) == 1 and last[0].startswith(f'item\t{folder}/DSC_169999995.ARW\t17\t')


def digest():
    with open('p', 'rb') as f:
        return hashlib.file_digest(f, 'sha256').digest()


def recover(uid):
    # Fail an allocation inside the real project edit, without filling a disk.
    flags = shlex.split(os.environ.get('CC', 'cc'))
    glib = shlex.split(subprocess.check_output(['pkg-config', '--libs', 'glib-2.0'], text=True))
    subprocess.run([*flags, '-x', 'c', '-', '-x', 'none', out / 'engine/cli/main.o',
                    out / 'libccurate.a', '-Wl,--wrap=posix_fallocate64',
                    '-Wl,--wrap=posix_fallocate', '-lcrypto', '-lzstd', *glib, '-lm', '-pthread',
                    '-o', 'limited'], check=True, input=b"""
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
int __wrap_posix_fallocate64(int fd, off64_t offset, off64_t len) {
    if (!offset)
        return fallocate64(fd, 0, offset, len) ? errno : 0;
    fprintf(stderr, "Injected scratch ENOSPC\\n");
    return ENOSPC;
}
int __wrap_posix_fallocate(int fd, off_t offset, off_t len) {
    return __wrap_posix_fallocate64(fd, offset, len);
}
""")
    previous = digest()
    edit = ['move', 'p', 'Batch', 'Changed']
    run('full-scratch', 'add', 'p', uid, 'DSC_168000000.ARW', 'Another', expected=1, program=Path('limited').resolve())
    assert b'Injected scratch ENOSPC' in Path('diagnostic').read_bytes()
    assert b'Insufficient temporary space' in Path('diagnostic').read_bytes()
    assert digest() == previous
    run('cancel', *edit, expected=1, interrupt=True)
    assert digest() == previous
    plan('Batch')


if __name__ == '__main__':
    exercise(input_set())
