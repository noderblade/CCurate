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
        os.environ['XDG_STATE_HOME'] = str(Path(work, 'xdg-state'))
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
        os.environ['XDG_STATE_HOME'] = str(Path(work, 'xdg-state'))
        folders()


def validation():
    Path('A').mkdir()
    Path('B').mkdir()
    Path('A/one').write_bytes(b'one')
    Path('A/two').write_bytes(b'two')
    Path('A/empty').touch()
    Path('B/one').write_bytes(b'one')
    run('init', 'p', 'Offline review')
    a, b = scan('p', 'A'), scan('p', 'B')
    run('add', 'p', a, 'one', 'one%', 'two', 'folder/two', 'empty', 'empty')
    run('mkdir', 'p', 'folder')
    run('unbind', 'p', a)
    before = Path('p').read_bytes()
    checks = rows('validate', 'p')
    assert checks[0][:7] == ['validation', '4', '0', '1', '1', '1', '4'], checks
    assert checks[0][-2:] == ['1', '1']
    assert checks[1] == ['dependency', a, '3', '2', 'offline']
    assert checks[2] == ['dependency', b, '0', '1', 'bound']
    assert Path('p').read_bytes() == before
    run('bind', 'p', a, 'A')
    Path('A/one').write_bytes(b'changed-one')
    Path('A/two').write_bytes(b'changed-two')
    run('refresh', 'p', a)
    before = Path('p').read_bytes()
    blocked = run('validate', 'p', expected=1)
    assert 'invalid\tone%25' in blocked and 'invalid\tfolder/two' in blocked, blocked
    run('approve', 'p', expected=1)
    assert Path('p').read_bytes() == before
    print('Offline dependencies, alternate paths, multiple review blockers and draft safety passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        os.environ['XDG_STATE_HOME'] = str(Path(work, 'xdg-state'))
        validation()


def preflight():
    from shutil import copy2
    from system import first_copy

    Path('A').mkdir()
    Path('out').mkdir()
    Path('A/first').write_bytes(b'first')
    Path('A/second').write_bytes(b'second')
    run('init', 'p', 'Destination review')
    a = scan('p', 'A')
    run('add', 'p', a, 'first', 'first%', 'second', 'second')
    run('approve', 'p')
    before = Path('p').read_bytes()
    target = Path('out')
    (target / 'first%').write_bytes(b'wrong')
    (target / 'second').write_bytes(b'other')
    blocked = run('preflight', 'p', 'out', expected=1)
    assert 'blocked\tfirst%25' in blocked and 'blocked\tsecond' in blocked, blocked
    assert 'conflicts\t2' in blocked
    assert (target / 'first%').read_bytes() == b'wrong' and (target / 'second').read_bytes() == b'other'
    assert not (target / '.ccurate').exists()
    (target / 'first%').unlink()
    (target / 'second').unlink()
    review = run('preflight', 'p', 'out')
    assert 'Payload bytes to write    11' in review and 'Rounded payload' in review, review
    assert not list(target.iterdir()) and Path('p').read_bytes() == before
    assert 'Estimated ledger growth' in review
    alternate = target / 'existing%file'
    copy2('A/first', alternate)
    inode = alternate.stat().st_ino
    proposal = run('preflight', 'p', 'out', expected=1)
    assert 'propose-location\tfirst%25\texisting%25file' in proposal, proposal
    assert Path('p').read_bytes() == before and not (target / '.ccurate').exists()
    assert alternate.stat().st_ino == inode and not (target / 'first%').exists()
    alternate.rename(target / 'second')
    occupied = run('preflight', 'p', 'out', '--issues', expected=1)
    assert 'propose-location' not in occupied and 'conflicts with another output' in occupied
    (target / 'second').rename(alternate)
    copy2('A/first', target / 'duplicate')
    ambiguous = run('preflight', 'p', 'out', expected=1)
    assert 'propose-location' not in ambiguous and 'Multiple existing files match' in ambiguous
    (target / 'duplicate').unlink()
    alternate.chmod(alternate.stat().st_mode ^ 0o100)
    incompatible = run('preflight', 'p', 'out', expected=1)
    assert 'propose-location' not in incompatible and 'selected metadata' in incompatible
    alternate.chmod(alternate.stat().st_mode ^ 0o100)
    run('impact-move', 'p', 'first%', alternate.name)
    assert Path('p').read_bytes() == before
    run('move', 'p', 'first%', alternate.name)
    run('preflight', 'p', 'out', expected=1)
    run('approve', 'p')
    preview = run('preflight', 'p', 'out')
    assert 'reuse\texisting%25file' in preview and 'Payload bytes to write    6' in preview
    assert not (target / '.ccurate').exists()
    growth = int(next(line.split()[-2] for line in preview.splitlines()
                      if line.startswith('Estimated ledger growth')))
    first_copy('p', 'out')
    assert alternate.stat().st_ino == inode and not (target / 'first%').exists()
    assert growth == (target / '.ccurate/archive.ccr').stat().st_size
    review = run('preflight', 'p', 'out')
    assert 'Estimated ledger growth    0 bytes' in review, review
    assert 'Payload bytes to write    0' in review
    print('Independent conflict details, read-only preflight and ledger allocation estimates passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        os.environ['XDG_STATE_HOME'] = str(Path(work, 'xdg-state'))
        preflight()


def issue_pages():
    from shutil import copy2
    import sys
    from urllib.parse import unquote_to_bytes

    source, target = Path('A'), Path('out')
    source.mkdir()
    target.mkdir()
    # APFS requires Unicode. On Linux keep a raw byte in the final row.
    raw = os.fsdecode(b'\xff') if sys.platform.startswith('linux') else ''
    names = [f'file-{i:03d}' for i in range(129)] + ['file-129%\t' + raw]
    for i, name in enumerate(names):
        (source / name).write_bytes(f'file-{i}'.encode())
        copy2(source / name, target / ('found-' + name))
    run('init', 'p', 'Full issue pages')
    uid = scan('p', 'A')
    run('add', 'p', uid, *(path for n in names for path in (n, 'plan-' + n)))
    run('approve', 'p')

    def check(cmd, count, detail):
        before = Path('p').read_bytes()
        result = run(*cmd, '--issues', expected=1)
        assert before == Path('p').read_bytes() and not (target / '.ccurate').exists()
        issues = [r.split('\t') for r in result.splitlines() if r.startswith('issue\t')]
        assert len(issues) == count and all(len(r) == 4 for r in issues)
        records = [r.split('\t') for r in result.splitlines() if r.startswith(detail + '\t')]
        assert len(records) == count
        return [[unquote_to_bytes(v) for v in r[1:]] for r in records]

    cmd = ('preflight', 'p', 'out')
    old, new = 'plan-' + names[-1], 'found-' + names[-1]
    assert check(cmd, 130, 'propose-location')[-1] == [os.fsencode(old), os.fsencode(new)]
    assert run(*cmd, expected=1).count('propose-location\t') == 100
    run('impact-move', 'p', old, new)
    run('move', 'p', old, new)
    run('approve', 'p')
    check(cmd, 129, 'propose-location')
    for name in names:
        (source / name).write_bytes(b'changed')
    run('refresh', 'p', uid)
    cmd = ('validate', 'p')
    invalid = check(cmd, 130, 'invalid')
    assert [os.fsencode(new), uid.encode(), os.fsencode(names[-1])] in [r[:3] for r in invalid]
    run('remove', 'p', new)
    check(cmd, 129, 'invalid')
    print('All 130 validation and destination issues carry exact paths and independent actions')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        os.environ['XDG_STATE_HOME'] = str(Path(work, 'xdg-state'))
        issue_pages()


def checkpoints():
    import shutil
    from system import first_copy

    state = Path('state').resolve()
    os.environ['XDG_STATE_HOME'] = str(state)
    for folder in ('A', 'B', 'out'):
        Path(folder).mkdir()
    Path('A/new').write_bytes(b'new')
    Path('A/reuse').write_bytes(b'used')
    Path('B/later').write_bytes(b'later')
    shutil.copy2('A/reuse', 'out/reuse')
    run('init', 'p', 'Offline history')
    a, b = scan('p', 'A'), scan('p', 'B')
    run('unbind', 'p', b)
    run('add', 'p', a, 'new', 'new', 'reuse', 'reuse')
    run('add', 'p', b, 'later', 'later')
    run('mkdir', 'p', 'standalone')
    run('approve', 'p')
    run('job-progress', 'p', expected=1)
    assert rows('job-progress', 'p', '--states', '--if-present') == []
    run('job-progress', 'p', '--states', '--states', expected=1)
    run('preflight', 'p', 'out')
    assert not state.exists()
    first_copy('p', 'out', expected=2)
    item, = (state / 'ccurate/jobs').iterdir()
    assert item.stat().st_mode & 0o777 == 0o600
    Path('out').rename('unplugged')
    Path('A.ccs').rename('offline')
    history, = rows('job-progress', 'p')
    assert history[3:] == ['same-revision', 'waiting', '4', '12', '1', '3', '1', '4', '1'], history
    # Neither the target nor all source catalogs are needed to identify the remaining file.
    state_header, remaining = rows('job-progress', 'p', '0', '100')
    assert state_header == history
    totals = ['states', '3', '7', '1', '5', '0', '0', '0', '0']
    assert rows('job-progress', 'p', '--states') == [history, totals]
    assert rows('job-progress', 'p', '--if-present', '--states') == [history, totals]
    assert rows('job-progress', 'p', '0', '100', '--states') == [history, totals, remaining]
    assert rows('job-progress', 'p', '1', '100', '--states') == [history, totals]
    assert remaining == ['unfinished', 'later', '5', 'Source offline. Reconnect and retry',
                         b, b, 'later']
    assert rows('job-progress', 'p', '1', '100') == [history]
    assert rows('job-progress', 'p', '0', '0') == [history]
    run('job-progress', 'p', '-1', '3', expected=1)
    intact = item.read_bytes()
    item.write_bytes(intact[:-1] + bytes((intact[-1] ^ 16,)))
    run('job-progress', 'p', '0', '3', expected=1)
    run('job-progress', 'p', '--if-present', expected=1)
    item.write_bytes(intact)
    Path('out').mkdir()
    run('execute', 'p', 'out', expected=1)
    assert not list(Path('out').iterdir())
    Path('out').rmdir()
    Path('offline').rename('A.ccs')
    Path('unplugged').rename('out')
    run('bind', 'p', b, 'B')
    previous, = rows('job-progress', 'p', '0', '100')
    assert previous[3] == 'older-revision'
    assert rows('job-progress', 'p', '--states') == [previous]
    run('execute', 'p', 'out')
    history, = rows('job-progress', 'p')
    assert history[3:] == ['same-revision', 'recorded', '4', '12', '2', '8', '1', '4', '1'], history
    assert rows("job-progress", "p", "0", "100") == [history]
    assert rows('job-progress', 'p', '--states') == [
        history, ['states', '4', '12', '0', '0', '0', '0', '0', '0']]
    original = item.read_bytes()
    item.write_bytes(original[:10])
    run('job-progress', 'p', expected=1)
    run('verify-migration', 'p', 'out')
    item.unlink()
    assert rows('job-progress', 'p', '--states', '--if-present') == []
    os.environ['XDG_STATE_HOME'] = str(Path('A/local').resolve())
    run('execute', 'p', 'out')
    assert not Path('A/local').exists()
    print('Offline recorded copy, reuse and waiting totals, revision change and cache isolation passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        os.environ['XDG_STATE_HOME'] = str(Path(work, 'xdg-state'))
        checkpoints()


if __name__ == '__main__':
    from system import first_copy

    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        os.environ['XDG_STATE_HOME'] = str(Path(work, 'state'))
        for folder in ('A', 'B', 'out'):
            Path(folder).mkdir()
        Path('A/original').write_bytes(b'photo')
        Path('B/alias').write_bytes(b'photo')
        run('init', 'p', 'Original and supplier')
        a, b = scan('p', 'A'), scan('p', 'B')
        run('add', 'p', a, 'original', 'planned')
        args = ('locations', 'p', b, 'alias', '0', '10', '--inspect')
        assert rows(*args)[-2:] == [
            ['project-archive', ''], ['planned', 'planned', a, 'original', 'draft', 'draft']]
        run('unbind', 'p', a)
        run('approve', 'p')
        proof = rows(*args)[-1]
        assert proof[:7] == ['planned', 'planned', a, 'original', 'approved', 'alternate', 'A']
        assert proof[-1] == 'B'
        file_proof = ('scope', 'p', '--statistics', 'audit-file', b, 'alias', 'out', '--bound')
        run(*file_proof, expected=1)
        first_copy('p', 'out')
        outcome, ledger = rows(*file_proof)
        assert outcome[2] == 'planned' and outcome[6:] == [b, 'B', 'alias']
        assert ledger[2] == 'connected' and int(ledger[-1]) > 0
        assert rows(*args)[-2:] == [
            ['project-archive', rows('archive-names', 'out')[-1][2]], proof]
        Path('other').mkdir()
        run('init', 'different', 'Wrong destination')
        second = run('scan', 'different', 'other.ccs', 'B', 'B', '')
        run('add', 'different', second, 'alias', 'planned')
        run('approve', 'different')
        first_copy('different', 'other')
        assert rows(*file_proof[:-2], 'other')[0][6] == second
        assert run(*file_proof[:-2], 'other', '--bound', expected=1) == ""
        print('Original, alternative byte source, planned path and archive binding passed')
