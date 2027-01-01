"""Check destination byte limits on real and simulated directory hierarchies."""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

import system
from system import first_copy, run, scan


def boundary():
    limit = os.pathconf('out', 'PC_NAME_MAX')
    assert limit > 0
    Path('A/f').write_text('payload')
    uid = scan('p', 'A')
    current = None
    Path('out/existing').mkdir()
    for prefix in ('existing/', 'new/missing/'):
        for name in ('x' * (limit + 1), 'é' * ((limit + 1) // 2) + 'x' * ((limit + 1) % 2)):
            for suffix in ('', '/leaf'):
                path = prefix + name + suffix
                if current is None:
                    run('add', 'p', uid, 'f', path)
                else:
                    run('move', 'p', current, 'staging')
                    run('move', 'p', 'staging', path)
                current = path
                run('approve', 'p')
                output = run('preflight', 'p', 'out', '--issues', expected=1)
                assert f'at byte {len(prefix)} uses {limit+1} bytes, destination limit {limit}' in output, output
                assert 'review\t' not in output
                first_copy('p', 'out', expected=1)
                assert list(Path('out').rglob('*')) == [Path('out/existing')]
    valid = 'new/' + 'a' * limit
    run('move', 'p', current, valid)
    run('approve', 'p')
    first_copy('p', 'out')
    assert Path('out', valid).read_text() == 'payload'
    preview = run('restore-preview', 'out', uid, 'restore')
    assert f'restore-path\tfile\tf\t{valid}\t' in preview, preview


def smaller_target():
    # The source and target can have different limits. Link the production
    # objects to a test-only name limit provider on Linux.
    out = system.binary.parent
    flags = (out / 'configuration').read_text().split()
    compiler = shlex.split(os.environ.get('CC', 'cc'))
    compiler.extend(sorted({x for x in flags if x.startswith('-fsanitize=')}))
    subprocess.run([*compiler, '-x', 'c', '-', '-x', 'none', out / 'engine/cli/main.o',
                    out / 'libccurate.a', '-Wl,--wrap=fpathconf', '-lcrypto', '-lzstd',
                    '-lm', '-pthread', '-o', 'small'], check=True, input=b"""
#include <stdlib.h>
#include <unistd.h>
long __real_fpathconf(int, int);
long __wrap_fpathconf(int fd, int key) {
    return key == _PC_NAME_MAX ? (getenv("UNKNOWN_LIMIT") ? -1 : 8) : __real_fpathconf(fd, key);
}
""")
    Path('A/dir').mkdir()
    Path('A/dir/over-limit').write_text('payload')
    Path('A/good').write_text('ok')
    uid = scan('p', 'A')
    run('add', 'p', uid, 'dir/over-limit', 'short')
    run('add', 'p', uid, 'good', 'good')
    run('approve', 'p')
    first_copy('p', 'out')
    system.binary = Path('small').resolve()
    args = ['out', uid, 'restore']
    os.environ['UNKNOWN_LIMIT'] = '1'
    assert 'limit unknown' in run('restore-preview', *args, expected=1)
    del os.environ['UNKNOWN_LIMIT']
    data = run('restore-preview', *args, expected=1)
    assert 'at byte 4 uses 10 bytes, destination limit 8' in data and 'review\t' not in data, data
    partial = run('restore-preview', '--available-only', *args)
    assert 'restore-policy\t1\t1' in partial and 'dir/over-limit' in partial, partial
    assert not list(Path('restore').iterdir())
    tokens = [line.split('\t')[1] for line in partial.splitlines() if line.startswith('review\t')]
    if tokens:
        run('restore', *args, '--review', tokens[0], expected=1)
        run('restore', '--available-only', *args, '--review', tokens[0])
        assert list(Path('restore').rglob('*')) == [Path('restore/good')]


if __name__ == '__main__':
    for test in (boundary, smaller_target):
        if test == smaller_target and not sys.platform.startswith('linux'):
            continue
        with tempfile.TemporaryDirectory() as work:
            os.chdir(work)
            for name in ('A', 'out', 'restore'):
                Path(name).mkdir()
            run('init', 'p', 'Names')
            test()
    print('Destination byte limits, correction, partial restore and unknown limit passed')
