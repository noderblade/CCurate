"""Plan edits run against disposable catalogs and destinations."""
import os
from pathlib import Path
import tempfile

from system import rows, run, scan


def mixed():
    for path in ('A/photos', 'B/folder'):
        Path(path).mkdir(parents=True)
    Path('A/photos/repeat').write_bytes(b'old')
    Path('A/photos/second').write_bytes(b'old')
    Path('A/photos/result').write_bytes(b'result')
    Path('B/folder/one').write_bytes(b'old')
    Path('B/folder/renamed').write_bytes(b'result')
    Path('B/folder/empty').touch()
    Path('B/folder/rejected').write_bytes(b'omit')
    run('init', 'p', 'Mixed sources')
    a, b = scan('p', 'A'), scan('p', 'B')
    run('add', 'p', b, 'folder/one', 'existing%')
    run('reject', 'p', b, 'folder/rejected', 'on')
    args = [a, 'photos', 'first', b, 'folder', 'second']
    before = Path('p').read_bytes()
    impact = rows('impact-mixed', 'p', *args)
    assert impact[:3] == [['impact', '4', '6', '4', '9'], ['skipped', '1'],
                          ['summary', '21', '9', '1', '2', '3']], impact
    assert [r[4] for r in impact[3:]] == ['existing%25', 'existing%25', 'existing%25',
                                           'rejected', 'first/result'], impact
    assert [r[5] for r in impact[3:] if r[0] == 'repeat'] == ['planned'] * 3 + ['batch']
    conflict = run('impact-mixed', 'p', a, 'photos/result', 'existing%/file',
                   b, 'folder/empty', 'first', b, 'folder/empty', 'first', expected=1)
    assert 'conflict' in conflict and 'existing%25/file' in conflict and 'first' in conflict
    for i, notice in enumerate(impact[3:]):
        assert rows('preview-mixed', 'p', str(i), '1', *args) == impact[:3] + [notice]
    assert rows('preview-mixed', 'p', '0', '0', *args) == impact[:3]
    assert Path('p').read_bytes() == before
    for bad in (args[:-1], [*args, 'unknown', 'bad', 'bad'], [*args, b, 'folder/empty', 'first']):
        run('add-mixed', 'p', *bad, expected=1)
        assert Path('p').read_bytes() == before
    run('add-mixed', 'p', *args)
    plan = rows('plan', 'p')
    assert len(plan) == 5
    reveal = rows('plan-tree', 'p', '', '0', '1', 'existing%')
    assert reveal[0] == ['folder', '3', '2'] and reveal[1][2] == 'existing%25'
    run('plan-tree', 'p', '', '0', '1', 'missing', expected=1)
    before = Path('p').read_bytes()
    impact = rows('impact-move', 'p', 'first/result', 'second/renamed')
    assert impact == [['edit', '1', '6', '0', '0', '9', '9'],
                      ['parent', 'first', '2', '1', '6', '0'],
                      ['parent', 'second', '2', '3', '0', '6']], impact
    impact = rows('impact-remove', 'p', 'first')
    assert impact[0] == ['edit', '2', '6', '0', '1', '9', '3'], impact
    run('impact-move', 'p', 'first', 'first/sub', expected=1)
    run('impact-move', 'p', 'first/result', 'second/empty', expected=1)
    assert Path('p').read_bytes() == before
    run('undo', 'p')
    assert len(rows('plan', 'p')) == 1
    run('redo', 'p')
    assert rows('plan', 'p') == plan
    run('approve', 'p')
    before = Path('p').read_bytes()
    run('add-mixed', 'p', a, 'photos/second', 'another')
    assert Path('p').read_bytes() == before
    Path('A/link').symlink_to('photos/result')
    run('refresh', 'p', a)
    args = [a, 'link', 'link', b, 'folder/rejected', 'rejected', b, 'folder/empty', 'manual']
    run('add-mixed', 'p', *args, expected=1)
    check = rows('impact-eligible', 'p', *args)
    assert check[1] == ['skipped', '2']
    assert [r[-1] for r in check[3:]] == ['special', 'rejected']
    run('add-eligible', 'p', *args)
    assert len(rows('plan', 'p')) == 6
    run('undo', 'p')
    assert len(rows('plan', 'p')) == 5
    print('Mixed catalog batches, paged omissions, eligible trees, atomic failure and undo passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        mixed()


def folders():
    import csv
    import json
    from system import first_copy

    run('init', 'p', 'New folder')
    run('mkdir', 'p', 'root/date')
    assert rows('plan-details', 'p') == [['item', 'root/date', '0', '', '', '0', 'new-folder']]
    assert rows('plan-tree', 'p', 'root/date', '0', '10') == [['folder', '0']]
    for path in ('', '/bad', 'bad/../path', '.ccurate/path', 'root/date'):
        run('mkdir', 'p', path, expected=1)
    run('undo', 'p')
    assert not rows('plan', 'p')
    run('redo', 'p')
    run('move', 'p', 'root', 'standalone')
    run('remove', 'p', 'standalone')
    assert not rows('plan', 'p')
    run('undo', 'p')
    run('approve', 'p')
    Path('out').mkdir()
    first_copy('p', 'out')
    run('archive-verify', 'out')
    run('verify-migration', 'p', 'out')
    run('execute', 'p', 'out')
    run('audit', 'out')
    folder = Path('out/standalone/date')
    assert folder.is_dir() and folder.stat().st_mode & 0o777 == 0o700
    record = json.loads(run('export', 'out'))
    assert record['status'] == 'new-folder' and record['origins'] == 0 and not record['chosen']
    assert all(record[name] is None for name in ('uuid', 'path', 'root', 'label'))
    table = list(csv.DictReader(run('export', 'out', 'csv').splitlines()))
    assert len(table) == 1 and not table[0]['uuid'] and not table[0]['path']
    assert int(table[0]['mode']) == record['mode'] == folder.stat().st_mode
    assert 'new-folder' in run('export', 'out', 'html')
    folder.chmod(0o755)
    run('audit', 'out', expected=1)
    run('verify-migration', 'p', 'out', expected=2)
    folder.chmod(0o700)
    run('audit-plan', 'state', 'out', '30')
    run('audit-run', 'state', 'out')
    Path('source').mkdir()
    Path('source/document').write_bytes(b'current')
    source = scan('p', 'source')
    run('detach', 'p', source)
    run('attach', 'p', 'source.ccs')
    run('bind', 'p', source, 'source')
    run('add', 'p', source, 'document', 'standalone/date/content')
    run('mkdir', 'p', 'new')
    run('verify', 'p')
    assert 'standalone/date' in run('report', 'p', 'jsonl')
    run('approve', 'p')
    run('execute', 'p', 'out')
    run('source-order', 'p', '1', 'out')
    run('compare-archive', 'p', 'out')
    run('verify-migration', 'p', 'out')
    run('archive-inspect', 'out')
    info = [json.loads(x) for x in run('export', 'out').splitlines()]
    assert len(info) == 3 and sum(x['uuid'] == source for x in info) == 1
    Path('restored').mkdir()
    run('restore', 'out', source, 'restored')
    assert list(Path('restored').iterdir()) == [Path('restored/document')]
    assert Path('restored/document').read_bytes() == b'current'
    print('Standalone output folders, archive audit, no invented origins and restoration passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        folders()
