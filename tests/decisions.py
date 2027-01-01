"""Independent project labels, explicit review and donor rejection."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


def run(*args, expected=0, input_data=None):
    proc = subprocess.run([exe, *args], text=True, capture_output=True, timeout=30, input=input_data)
    assert proc.returncode == expected, (args, proc)
    return proc.stdout.rstrip('\n')


def coverage(*args):
    return dict((key, vals) for key, *vals in
                (line.split('\t') for line in run('coverage', 'p', *args).splitlines()))


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('a', 'b', 'a/tree', 'a/tree/sub', 'out'):
        Path(folder).mkdir()
    Path('a/tree/x').write_bytes(b'copy')
    Path('a/tree/sub/z').write_bytes(b'x')
    Path('a/tree2').write_bytes(b'ab')
    Path('a/empty').touch()
    Path('b/alias').write_bytes(b'copy')
    run('init', 'p', 'Project')
    a = run('scan', 'p', 'a.cci', 'a', 'A', '')
    b = run('scan', 'p', 'b.cci', 'b', 'B', '')
    raw = Path('a.cci').read_bytes()
    run('init', 'other', 'Other')
    run('attach', 'other', 'a.cci')
    run('attach', 'other', 'b.cci')
    Path('a').rename('offline')
    assert run('goal', 'p') == 'goal\tall'
    run('set-goal', 'p', 'decide')
    run('set-goal', 'p', 'unknown', expected=1)
    assert coverage()['goal'] == ['decide']
    assert coverage()['unreviewed'] == ['3', '7']
    unchanged = Path('p').read_bytes()
    run('review', 'p', '--batch', 'on', a, 'tree/x', b, 'missing', expected=1)
    run('review', 'p', '--batch', 'toggle', a, 'tree/x', expected=1)
    assert Path('p').read_bytes() == unchanged
    for value, flag in [('on', 1), ('off', 0)]:
        run('review', 'p', '--batch', value, a, 'tree/x', b, 'alias')
        for uid, name in [(a, 'tree/x'), (b, 'alias')]:
            assert run('decisions', 'p', uid, name) == f'state\t{flag}\t0'
        assert run('decisions', 'other', a, 'tree/x') == 'state\t0\t0'
        assert not run('plan', 'p')
    # Merge an out-of-order batch containing repeats into a nonempty
    # table. Review changes must preserve adjacent labels and rejections.
    run('review', 'p', a, 'tree/x', 'on')
    run('tag', 'p', a, 'tree2', 'path', 'keep', 'on')
    run('reject', 'p', b, 'alias', 'on')
    batch = [b, 'alias', a, 'tree2', a, 'tree/x', b, 'alias', a, 'empty', a, 'tree2']
    for value, flag in [('on', 1), ('off', 0)]:
        run('review', 'p', '--batch', value, *batch)
        assert run('decisions', 'p', a, 'tree2') == f'state\t{flag}\t0\ntag\tpath\tkeep'
        assert run('decisions', 'p', a, 'tree/x') == f'state\t{flag}\t0'
        assert run('decisions', 'p', a, 'empty') == f'state\t{flag}\t0'
        assert run('decisions', 'p', b, 'alias') == f'state\t{flag}\t1'
    run('tag', 'p', a, 'tree2', 'path', 'keep', 'off')
    run('reject', 'p', b, 'alias', 'off')
    run('review', 'p', a, 'tree/x', 'toggle')
    run('review', 'p', a, 'tree2', 'on')
    assert coverage()['reviewed'] == ['1', '2']
    run('reject', 'p', a, 'tree/x', 'on')
    assert run('decisions', 'p', a, 'tree/x') == 'state\t1\t1'
    assert coverage()['omitted'] == ['0', '0']
    scoped = ['--source', a, '--folder', 'tree']
    within = coverage(*scoped, '--list', 'omitted', '0')
    assert within['omitted'] == ['1', '4'] and within['outside'] == ['2', '5']
    assert within['item'] == [a, 'tree/x', '4']
    assert within['marker-gaps'] == ['2', '0']
    assert coverage('--source', b)['unreviewed'] == ['1', '4']
    run('coverage', 'p', '--folder', 'tree', expected=1)
    run('coverage', 'p', '--source', a, '--folder', 'tree/x', expected=1)
    run('coverage', 'p', '--list', 'missing', '0', expected=1)
    run('coverage', 'p', '--archive', 'out', expected=1)
    run('coverage', 'p', '--list', 'omitted', '-1', expected=1)
    run('reject', 'p', b, 'alias', 'on')
    assert coverage()['omitted'] == ['1', '4']
    run('reject', 'p', b, 'alias', 'off')
    run('reject', 'p', a, 'tree', 'on')
    assert run('decisions', 'p', a, 'tree/sub/z') == 'state\t0\t1'
    assert run('decisions', 'p', a, 'tree2') == 'state\t1\t0'
    run('reject', 'p', a, 'tree/x', 'off', expected=1)
    run('add', 'p', a, 'tree/x', 'bad', expected=1)
    run('reject', 'p', a, 'tree', 'off')
    run('review', 'p', a, 'tree/x', 'toggle')
    assert run('decisions', 'p', a, 'tree/x') == 'state\t0\t0'

    for path in ('tree', 'empty'):
        run('tag', 'p', a, path, 'content', 'no', 'on', expected=1)
    run('tag', 'p', a, 'tree/x', 'path', 'A only', 'on')
    run('tag', 'p', a, 'tree/x', 'content', 'Both', 'on')
    for label in ('Family', 'Trip'):
        run('collection', 'p', a, 'tree/x', 'content', label, 'on')
    run('collection', 'p', a, 'tree/x', 'path', 'Trip', 'on')
    expected_labels = ['goal\tdecide', 'tag\tA only', 'tag\tBoth',
                       'collection\tFamily', 'collection\tTrip']
    assert run('labels', 'p').splitlines() == expected_labels
    assert run('decisions', 'p', b, 'alias').splitlines() == [
        'state\t0\t0', 'tag\tcontent\tBoth', 'collection\tcontent\tFamily',
        'collection\tcontent\tTrip']
    assert run('members', 'p', 'collection', 'Trip', '0', '1') == f'match\t{a}\ttree/x\t4'
    assert run('members', 'p', 'collection', 'Trip', '1', '10') == f'match\t{b}\talias\t4'
    assert run('labels', 'other') == 'goal\tall'
    assert run('decisions', 'other', a, 'tree2') == 'state\t0\t0'
    assert raw == Path('a.cci').read_bytes()

    run('reject', 'p', a, 'tree/sub', 'on')
    run('add', 'p', a, 'tree', 'copied')
    assert 'sub' not in run('plan', 'p')
    run('approve', 'p')
    assert coverage()['planned'] == ['1', '4']
    run('reject', 'p', b, 'alias', 'on')
    assert run('status', 'p').startswith('project\tProject\t0\t')
    run('approve', 'p')
    assert 'offline' in run('plan-details', 'p')
    run('execute', 'p', 'out', '--interactive', expected=2, input_data='COPY\n')
    assert not Path('out/copied/x').exists()
    Path('offline').rename('a')
    run('execute', 'p', 'out')
    rows = [json.loads(row) for row in run('export', 'out').splitlines()]
    assert any(r['path'] == 'alias' and not r['eligible'] and not r['supplier'] for r in rows)

    # No source mounts are needed to verify archive coverage.
    Path('a').rename('offline')
    live = ['--archive', 'out']
    assert 'verified' not in coverage()
    result = coverage(*live, *scoped, '--list', 'missing', '0')
    assert result['goals'] == ['incomplete', 'met', 'met'], result
    assert result['planned'] == result['verified'] == ['1', '4'], result
    assert result['pending'] == ['0', '0'] and result['missing'] == ['1', '1']
    assert result['item'] == [a, 'tree/sub/z', '1']
    assert coverage(*live, '--source', b)['verified'] == ['1', '4']
    assert coverage(*live, '--list', 'marker-gaps', '0')['marker-gaps'] == ['2', '0']
    run('coverage', 'p', '--archive', 'out/.ccurate/archive.ccr', expected=1)
    os.chmod('out/copied/x', Path('out/copied/x').stat().st_mode ^ 0o100)
    result = coverage(*live, *scoped, '--list', 'metadata-gaps', '0')
    assert result['verified'] == ['1', '4'] and result['item'] == [a, 'tree/x', '4'], result
    Path('out/copied/x').write_bytes(b'COPY')
    result = coverage(*live, *scoped, '--list', 'pending', '0')
    assert result['verified'] == ['0', '0'] and result['pending'] == ['1', '4']
    assert result['path-gaps'] == ['2', '5'] and result['item'] == [a, 'tree/x', '4']
    Path('offline').rename('a')
    Path('a/tree/x').write_bytes(b'new bytes')
    run('refresh', 'p', a)
    assert 'tag\tcontent\tBoth' not in run('decisions', 'p', a, 'tree/x')
    assert 'tag\tpath\tA only' in run('decisions', 'p', a, 'tree/x')
    assert 'tag\tcontent\tBoth' in run('decisions', 'p', b, 'alias')
    run('exclude', 'p', a, 'tree/x')
    assert 'A only' not in run('labels', 'p')
    run('exclude', 'p', b, 'alias')
    assert run('labels', 'p') == 'goal\tdecide'
    assert coverage()['excluded'] == ['2', '0']
    run('verify', 'p')
    Path('b.cci').rename('missing')
    run('coverage', 'p', expected=1)
    assert coverage('--source', a)['excluded'] == ['1', '0']
    run('coverage', 'p', '--source', b, expected=1)
    run('members', 'p', 'tag', 'Both', '0', '1', expected=1)
    Path('many').mkdir()
    for i in range(125):
        Path(f'many/{i}').write_text(str(i))
    run('init', 'pages', 'Paged coverage')
    run('scan', 'pages', 'many.cci', 'many', 'Many files', '')
    def page(offset):
        return {r for r in run('coverage', 'pages', '--list', 'unreviewed',
                               str(offset)).splitlines() if r.startswith('item\t')}
    first, second = page(0), page(100)
    assert len(first) == 100 and len(second) == 25 and not first & second
    assert not page(125)

    # A branch occupies contiguous ranges at successive depths. Empty children
    # split neither range, and outside siblings contribute no paths or keys.
    for folder in ('a/nested', 'branch/a/deep', 'branch/empty', 'branch/z/deep', 'z/nested'):
        Path('branches', folder).mkdir(parents=True)
    for name in ('a/nested/out', 'z/nested/out'):
        Path('branches', name).write_bytes(b'outside')
    for name in ('branch/a/one', 'branch/z/two'):
        Path('branches', name).write_bytes(b'alias')
    Path('branches/branch/z/deep/three').write_bytes(b'only')
    Path('branches/branch/a/deep/zero').touch()
    source = run('scan', 'pages', 'branches.cci', 'branches', 'Branches', '')
    run('add', 'pages', source, 'branch/a/one', 'dest')
    def branch(name):
        output = run('coverage', 'pages', '--source', source, '--folder', name)
        return {key: totals for key, *totals in (r.split('\t') for r in output.splitlines())}
    result = branch('branch')
    assert result['planned'] == ['1', '5'] and result['outside'] == ['1', '4']
    assert result['marker-gaps'] == ['7', '0'] and result['path-gaps'] == ['1', '4']
    assert branch('branch/empty')['marker-gaps'] == ['1', '0']
    assert branch('branch/z')['planned'] == ['1', '5']
    os.chdir('/')
print('Project goals, review, subtree rejection, donor eligibility and scoped labels passed')
