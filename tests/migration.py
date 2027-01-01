"""Migration oracles. All storage is inside fresh temporary directories."""
import fcntl
import json
import os
from pathlib import Path
import tempfile
from urllib.parse import unquote_to_bytes

from system import first_copy, rows, run, scan


def check(target='out', expected=0, **values):
    values['expected'] = values.pop('planned')
    lines = run('verify-migration', 'p', target, expected=expected).splitlines()
    report = {}
    for line in lines:
        label, count, size = line.split('\t')
        report[label] = (int(count), int(size))
    assert set(report) == {'expected', 'verified', 'missing', 'pending', 'unexpected', 'mismatch'}
    for key in report:
        assert report[key] == values.get(key, (0, 0)), (key, report, values)
    for i in [0, 1]:
        assert sum(report[key][i] for key in ('verified', 'missing', 'pending', 'mismatch')) == report['expected'][i]


def reviewed():
    lines = [line for line in run('preflight', 'p', 'out').splitlines() if line.startswith('review')]
    assert len(lines) == 1 and lines[0].startswith('review\t'), lines
    token = lines[0].split('\t')[1]
    assert token == 'interactive' or len(token) == 64
    return token


def destination():
    Path('A/f').write_bytes(b'data')
    Path('A/f').chmod(0o600)
    a = scan('p', 'A')
    run('add', 'p', a, 'f', 'folder/result')
    before = Path('p').read_bytes()
    run('validate', 'p')
    assert before == Path('p').read_bytes()
    run('approve', 'p', '--local-owner')
    assert 'Local ownership for 1 outputs' in run('preflight', 'p', 'out')
    run('approve', 'p')
    assert 'Local ownership for 1 outputs' in run('preflight', 'p', 'out')
    token = reviewed()
    Path('out').rename('original')
    Path('out').mkdir()
    run('execute', 'p', 'out', expected=1)
    run('execute', 'p', 'out', '--review', token, expected=1)
    run('execute', 'p', 'out', '--interactive', expected=1, input_data=b'NO\n')
    assert not list(Path('out').iterdir()) and not list(Path('original').iterdir())
    token = reviewed()
    run('move', 'p', 'folder/result', 'folder/new')
    run('approve', 'p')
    run('execute', 'p', 'out', '--review', token, expected=1)
    assert not list(Path('out').iterdir())
    token = reviewed()
    Path('A/f').chmod(0o644)
    if token == 'interactive':
        first_copy('p', 'out')
    else:
        run('execute', 'p', 'out', '--review', token)
    result = Path('out/folder/new')
    assert result.read_bytes() == b'data' and result.stat().st_mode & 0o777 == 0o600
    assert rows('directory', 'p', a, '', 'name', '', '0', '10')[1][12] == '0644'
    assert rows('plan-details', 'p')[0][8] == '0600'
    assert rows('status', 'p')[0][2] == '1'
    run('verify', 'A.ccs')
    run('verify-migration', 'p', 'original', expected=1)
    Path('A').rename('offline')
    Path('A.ccs').rename('offline.ccs')
    check(planned=(1, 4), verified=(1, 4))
    Path('out/extra').write_bytes(b'extra')
    check(expected=2, planned=(1, 4), verified=(1, 4), unexpected=(1, 5))
    extra = [Path(f'out/broken-{i}\t%') for i in range(129)]
    for file in extra:
        file.touch()
    issues = [line.split('\t') for line in run('verify-migration', 'p', 'out', '--issues',
                                              expected=2).splitlines() if line.startswith('issue\t')]
    assert len(issues) == 130 and all(len(row) == 4 for row in issues)
    assert {unquote_to_bytes(row[2]) for row in issues} == {
        os.fsencode(file.name) for file in extra + [Path('extra')]}
    for file in extra:
        file.unlink()
    Path('out/extra').unlink()
    result.write_bytes(b'fake')
    check(expected=2, planned=(1, 4), mismatch=(1, 4))
    result.unlink()
    check(expected=2, planned=(1, 4), missing=(1, 4))
    print('Independent review, destination swap, mode-only correction and archive findings passed')


def waiting():
    Path('A/tree').mkdir()
    Path('A/tree/f').write_bytes(b'test')
    Path('A/tree').chmod(0o555)
    a = scan('p', 'A')
    run('add', 'p', a, 'tree', 'tree')
    run('approve', 'p')
    Path('A').rename('unplugged')
    first_copy('p', 'out', expected=2)
    assert not Path('out/tree/f').exists()
    check(expected=2, planned=(2, 4), pending=(2, 4))
    pending = rows('job-status', 'p', 'out')
    assert pending[0] == ['job', '2', '4', '0', '0', '2', '4', '0', '0', '0', '0'], pending
    assert ['supplier', a, '1', '4'] in pending
    assert len([item for item in pending if item[0] == 'pending']) == 2
    assert rows('job-status', 'p', 'out', '1', '1')[-1] == pending[-1]
    assert len(rows('job-status', 'p', 'out', '0', '0')) == 2
    Path('unplugged').rename('A')
    run('preflight', 'p', 'out')
    run('execute', 'p', 'out')
    assert Path('out/tree/f').read_bytes() == b'test'
    assert Path('out/tree').stat().st_mode & 0o777 == 0o555
    run('audit', 'out')
    check(planned=(2, 4), verified=(2, 4))
    assert rows('job-status', 'p', 'out') == [['job', '2', '4', '2', '4', '0', '0', '0', '0', '0', '0']]
    Path('out/tree').chmod(0o755)
    run('audit', 'out', expected=1)
    check(expected=2, planned=(2, 4), verified=(1, 4), mismatch=(1, 0))
    Path('A/tree').chmod(0o755)
    print('Waiting parents, resume, directory mode verification and counts passed')


def empty_names():
    Path('A/empty').touch()
    Path('A/another').touch()
    Path('A/payload').write_bytes(b'payload')
    a = scan('p', 'A')
    run('add', 'p', a, 'empty', 'one', 'empty', 'two', 'another', 'three', 'payload', 'four')
    run('approve', 'p')
    first_copy('p', 'out')
    check(planned=(4, 7), verified=(4, 7))
    records = [json.loads(row) for row in run('export', 'out').splitlines()]
    assert len(records) == 4
    Path('restored').mkdir()
    run('restore-check', 'out', a, 'restored')
    run('restore', 'out', a, 'restored')
    assert sorted(os.listdir('restored')) == ['another', 'empty', 'payload']
    assert Path('restored/payload').read_bytes() == b'payload'
    print('Distinct empty markers, repeated empty placements and complete restore passed')


def offline():
    ids = []
    for name in 'ABC':
        root = Path(name)
        root.mkdir(exist_ok=True)
        (root / ('file%' + name)).write_bytes(b'1234')
        (root / 'extra').write_bytes(b'1234')
        ids.append(scan('p', name))
    a, b, c = ids
    path = unquote_to_bytes(run('live-path', 'p', a, 'file%A'))
    assert path == os.fsencode(Path('A/file%A').resolve())
    Path('A/file%A').unlink()
    Path('A/file%A').symlink_to('../B/extra')
    run('live-path', 'p', a, 'file%A', expected=1)
    for name in 'ABC':
        Path(name).rename(name + '.offline')
    run('live-path', 'p', a, 'extra', expected=1)
    all_paths = rows('locations', 'p', a, 'extra')
    assert len(all_paths) == 6
    assert rows('locations', 'p', b, 'extra', '1', '3') == all_paths[1:4]
    assert not rows('locations', 'p', a, 'extra', '6', '1')
    Path('C.ccs').rename('relocated')
    assert rows('compare', 'p', a, b)[0] == ['total', '1', '4']
    assert len(rows('pair', 'p', a, b, '0', '20')) == 1
    run('pair', 'p', a, c, '0', '20', expected=1)
    run('locations', 'p', b, 'extra', expected=1)
    run('search', 'p', 'file%C', '0', '10', expected=1)
    assert rows('directory', 'p', a, '', 'name', '', '0', '10')[1][-1] == 'partial-coverage'
    print('Live file guard, paged aliases and explicit incomplete coverage passed')


def tree():
    Path('A/d/empty').mkdir(parents=True)
    Path('A/d/f').write_bytes(b'ab')
    Path('A/g').write_bytes(b'O')
    Path('A/h').write_bytes(b'x')
    a = scan('p', 'A')
    run('add', 'p', a, 'h', 'a', 'd', 'z/photo', 'g', 'z-2')
    top = rows('plan-tree', 'p', '', '0', '10')
    assert top == [
        ['folder', '3'],
        ['child', 'dir', 'z', '2', '3', '', ''],
        ['child', 'file', 'a', '1', '1', a, 'h'],
        ['child', 'file', 'z-2', '1', '1', a, 'g'],
    ], top
    assert rows('plan-tree', 'p', '', '1', '1') == [top[0], top[2]]
    assert rows('plan-tree', 'p', 'z', '0', '10')[1] == [
        'child', 'dir', 'z/photo', '2', '3', a, 'd']
    assert rows('plan-tree', 'p', 'z/photo', '0', '1')[1][2] == 'z/photo/empty'
    assert rows('plan-tree', 'p', 'z/photo', '1', '1')[1][2] == 'z/photo/f'
    assert rows('plan-tree', 'p', 'z/photo/empty', '0', '1') == [['folder', '0']]
    run('plan-tree', 'p', 'z/photo/f', '0', '20', expected=1)
    run('plan-tree', 'p', 'z/missing', '0', '20', expected=1)
    run('move', 'p', 'z', 'a+')
    run('remove', 'p', 'a+/photo/f')
    run('undo', 'p')
    run('undo', 'p')
    assert rows('plan-tree', 'p', '', '0', '10') == top
    print('Paged virtual tree, explicit and implicit folders, subtree moves and undo passed')


def locked():
    f = Path('A/locked')
    f.write_bytes(b'busy')
    with f.open('rb') as current:
        fcntl.flock(current, fcntl.LOCK_EX)
        a = scan('p', 'A')
        entry = rows('directory', 'p', a, '', 'name', '', '0', '10')[1]
        assert entry[4] == '0' and entry[10] == 'partial'
    run('incremental', 'p', a)
    entry = rows('directory', 'p', a, '', 'name', '', '0', '10')[1]
    assert entry[4] == '1' and entry[10] == 'complete'
    print('Locked metadata, incremental retry and verified status passed')


for case in [destination, waiting, empty_names, offline, tree, locked]:
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        Path('A').mkdir()
        Path('out').mkdir()
        run('init', 'p', case.__name__)
        case()
        os.chdir('/')
