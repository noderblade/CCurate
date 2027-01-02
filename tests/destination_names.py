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


def portable_names():
    from urllib.parse import unquote_to_bytes

    raw = os.fsdecode(b'raw-\xff')
    paths = ['Photos/a', 'photos/b', 'Å.dat', 'A\u030a.dat', 'aux.txt', 'Lpt².tmp',
             'ok/trailing.', 'ok/what?', 'ok/space ', 'ok/pipe|name', raw, 'existing/new',
             'controls/\titem', 'normal.txt', '.CCURATE/Data', 'other/Ö.txt', 'OTHER/ö.txt',
             '\u1fb3\u0301.txt', '\u03ac\u0345.txt']
    for i, path in enumerate(paths):
        source = Path('A', path)
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_text(f'content-{i}')
    Path('out/Existing').mkdir()
    uid = scan('p', 'A')
    for path in paths:
        run('add', 'p', uid, path, path)
    run('approve', 'p')
    run('preflight', 'p', 'out')
    args = ['--portable-names', 'p', 'out']
    result = run('preflight', *args, '--issues', expected=1)
    assert 'review\t' not in result and 'normal.txt' not in result, result
    assert 'Case or Unicode normalization conflict' in result and 'Existing' in result
    assert 'Reserved Windows device name' in result and 'non-UTF-8' in result
    fixes = {}
    for line in result.splitlines():
        if line.startswith('target-name\t'):
            _, path, original, proposed, reason = line.split('\t')
            assert path == original and reason and proposed, line
            suggestion = unquote_to_bytes(proposed).decode()
            fixes[os.fsdecode(unquote_to_bytes(path))] = suggestion
    assert set(fixes) == set(paths) - {'normal.txt'}, result
    run('execute', *args, '--interactive', expected=1, input_data=b'COPY\n')
    assert list(Path('out').iterdir()) == [Path('out/Existing')]
    # Resolving one side of each pair leaves its partner in place.
    for keep in ('Photos/a', 'Å.dat', 'other/Ö.txt', '\u1fb3\u0301.txt'):
        del fixes[keep]
    for old, new in fixes.items():
        run('move', 'p', old, new)
    run('preflight', *args, expected=1)
    run('approve', 'p')
    review = run('preflight', *args)
    token = next(line.split('\t')[1] for line in review.splitlines() if line.startswith('review\t'))
    if token != 'interactive':
        run('execute', 'p', 'out', '--review', token, expected=1)
    Path('out/.CCURATE').mkdir()
    conflict = run('preflight', *args, '--issues', expected=1)
    assert 'issue\ttarget-name\t.CCURATE\tReserved archive control name' in conflict, conflict
    run('execute', *args, '--interactive', expected=1, input_data=b'COPY\n')
    assert not Path('out/.ccurate').exists()
    Path('out/.CCURATE').rmdir()
    Path('out/NORMAL.TXT').write_text('external change')
    run('execute', *args, '--interactive', expected=1, input_data=b'COPY\n')
    assert not Path('out/.ccurate').exists()
    Path('out/NORMAL.TXT').unlink()
    run('execute', *args, '--interactive', input_data=b'COPY\n')
    for path in paths:
        assert Path('out', fixes.get(path, path)).read_bytes() == Path('A', path).read_bytes()
    report = run('restore-preview', 'out', uid, 'restore')
    assert 'raw-%FF' in report and fixes[raw] in report, report


def wrapped_tool(name, symbol, source):
    root = Path(__file__).resolve().parents[1]
    out = system.binary.parent
    flags = (out / 'configuration').read_text().split()
    compiler = shlex.split(os.environ.get('CC', 'cc'))
    compiler.extend(sorted({x for x in flags if x.startswith('-fsanitize=')}))
    glib = shlex.split(subprocess.check_output(['pkg-config', '--libs', 'glib-2.0'], text=True))
    subprocess.run([*compiler, '-I', root / 'include', '-I', root / 'engine/transfer',
                    '-x', 'c', '-', '-x', 'none', out / 'engine/cli/main.o',
                    out / 'libccurate.a', f'-Wl,--wrap={symbol}', '-lcrypto', '-lzstd', *glib,
                    '-lm', '-pthread', '-o', name], check=True, input=source)
    return Path(name).resolve()


def nested_target():
    # Simulate a folded subtree, an exact island and case-sensitive APFS
    # without requiring new mounts or filesystem-specific host settings.
    from urllib.parse import unquote
    tool = wrapped_tool('policy', 'cc_restricted_names', b"""
#include "target_names.h"
#include <sys/stat.h>
enum cc_target_policy __wrap_cc_restricted_names(int fd) {
    struct stat s, other;
    if (!fstat(fd, &s)) {
        if (!stat("out/fold", &other) && s.st_ino == other.st_ino)
            return CC_FOLDED_NAMES;
        if (!stat("out/canon", &other) && s.st_ino == other.st_ino)
            return CC_NORMALIZED_NAMES;
    }
    return CC_EXACT_NAMES;
}
""")
    for folder in ('fold/native', 'fold/EXIST', 'canon'):
        Path('out', folder).mkdir(parents=True)
    affected = ['fold/new/One', 'fold/new/one', 'fold/exist/file', 'canon/Å', 'canon/A\u030a']
    exact = ['fold/native/a', 'fold/native/A', 'a', 'A', 'canon/a', 'canon/A', 'fold/aux.txt']
    paths = affected + exact
    for i, path in enumerate(paths):
        Path('A', str(i)).write_text(path)
    uid = scan('p', 'A')
    for i, path in enumerate(paths):
        run('add', 'p', uid, str(i), path)
    run('approve', 'p')
    original, system.binary = system.binary, tool
    try:
        result = run('preflight', 'p', 'out', '--issues', expected=1)
        reported = {unquote(row.split('\t')[1]) for row in result.splitlines()
                    if row.startswith('target-name\t')}
        assert reported == set(affected), result
        assert 'review\t' not in result and not Path('out/.ccurate').exists()
    finally:
        system.binary = original


def target_capabilities():
    """Negative evidence blocks before any stage, directory or ledger is created."""
    path = Path('A/item')
    path.write_text('payload')
    os.setxattr(path, 'user.archive-test', b'preserve this')
    uid = scan('p', 'A')
    run('add', 'p', uid, 'item', 'missing/parent/item')
    run('approve', 'p')
    approved = Path('p').read_bytes()
    normal = run('preflight', 'p', 'out')
    assert 'Read-only inspection' in normal and 'Reported limit' in normal
    assert 'Extended attributes    /    Read interface available' in normal
    limits = wrapped_tool('no-links', 'fpathconf', b"""
#include <unistd.h>
long __real_fpathconf(int, int);
long __wrap_fpathconf(int fd, int key) {
    return key == _PC_LINK_MAX ? 1 : __real_fpathconf(fd, key);
}
""")
    attrs = wrapped_tool('no-attributes', 'fgetxattr', b"""
#include <errno.h>
#include <string.h>
#include <unistd.h>
ssize_t __real_fgetxattr(int, const char *, void *, size_t);
ssize_t __wrap_fgetxattr(int fd, const char *name, void *data, size_t size) {
    if (!strcmp(name, "user.ccurate.preflight")) {
        errno = ENOTSUP;
        return -1;
    }
    return __real_fgetxattr(fd, name, data, size);
}
""")
    original = system.binary
    try:
        for tool, reason in [(limits, 'Hard links    /    Unsupported'),
                             (attrs, 'lacks required extended attributes')]:
            system.binary = tool
            result = run('preflight', 'p', 'out', expected=1)
            assert reason in result and 'review\t' not in result, result
            first_copy('p', 'out', expected=1)
            assert not list(Path('out').iterdir())
            assert Path('p').read_bytes() == approved
    finally:
        system.binary = original


def smaller_target():
    # The source and target can have different limits.
    tool = wrapped_tool('small', 'fpathconf', b"""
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
    system.binary = tool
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
    for test in (boundary, portable_names, nested_target, target_capabilities, smaller_target):
        if test != boundary and not sys.platform.startswith('linux'):
            continue
        with tempfile.TemporaryDirectory() as work:
            os.chdir(work)
            for name in ('A', 'out', 'restore'):
                Path(name).mkdir()
            run('init', 'p', 'Names')
            test()
    print('Destination limits, portable and nested naming rules, correction and partial restore passed')
