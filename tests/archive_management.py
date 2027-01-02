"""Exercise physical management exclusively in an isolated disposable archive."""
import fcntl
import json
import os
import shutil
from pathlib import Path
import tempfile

from system import first_copy, rows, run, scan


def manage(*args, expected=0):
    return run('archive-manage', 'project', 'archive', *args, expected=expected)


def review(verb, *paths):
    prefix, token, count, uuid = manage('review-' + verb, *paths).split('\t')
    assert prefix == 'review' and len(token) == 64 and len(uuid) == 36
    return token, int(count), uuid


def export():
    return [json.loads(line) for line in run('export', 'archive').splitlines()]


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('drive/source/sub').mkdir(parents=True)
    Path('drive/source/one').write_bytes(b'one')
    Path('drive/source/sub/two').write_bytes(b'two')
    Path('drive/source/empty').touch()
    Path('drive/extra').write_bytes(b'other')
    Path('archive').mkdir()
    run('init', 'project', 'Physical management')
    uid = scan('project', 'drive')
    run('add', 'project', uid, 'source', 'old', 'extra', 'extra')
    run('approve', 'project')
    first_copy('project', 'archive')
    ledger = Path('archive/.ccurate/archive.ccr')
    original = ledger.read_bytes()
    # Restoring or removing on an archive clone at the same path requires a
    # new review, even when all stored names and the UUID match exactly.
    Path('restore-target').mkdir()
    check = rows('restore-check', 'archive', uid, 'restore-target', 'extra')
    restore = next((r[1] for r in check if r[0] == 'review'), None)
    removal, _, _ = review('remove', 'extra')
    for candidate in ('archive/extra', 'drive/extra'):
        with open(candidate, 'rb') as locked:
            fcntl.flock(locked, fcntl.LOCK_EX | fcntl.LOCK_NB)
            manage('review-remove', 'extra', expected=1)
            manage('remove', 'extra', removal, expected=1)
            assert Path('archive/extra').read_bytes() == b'other'
            assert ledger.read_bytes() == original
    Path('archive').rename('saved-archive')
    shutil.copytree('saved-archive', 'archive')
    manage('remove', 'extra', removal, expected=1)
    if restore:
        run('restore', 'archive', uid, 'restore-target', 'extra', '--review', restore, expected=1)
    assert not list(Path('restore-target').iterdir())
    assert Path('archive/extra').read_bytes() == b'other' and ledger.read_bytes() == original
    Path('archive').rename('clone')
    Path('saved-archive').rename('archive')
    # A byte-for-byte replacement of just the selected file also expires review.
    item = Path('archive/extra')
    item.rename('saved-extra')
    shutil.copy2('saved-extra', item)
    manage('remove', 'extra', removal, expected=1)
    assert item.read_bytes() == b'other' and ledger.read_bytes() == original
    item.unlink()
    Path('saved-extra').rename(item)
    # A cloned ledger invalidates both management and physical folder requests.
    folder = rows('archive-folder', 'project', 'archive', 'old/new')[0][1]
    removal, _, _ = review('remove', 'extra')
    ledger.rename('saved-ledger')
    shutil.copy2('saved-ledger', ledger)
    manage('remove', 'extra', removal, expected=1)
    run('archive-folder', 'project', 'archive', 'old/new', folder, expected=1)
    assert item.read_bytes() == b'other' and ledger.read_bytes() == original
    assert not Path('archive/old/new').exists()
    ledger.unlink()
    Path('saved-ledger').rename(ledger)
    manage('review-move', 'old', 'elsewhere', expected=1)
    manage('review-remove', 'old', expected=1)
    manage('review-remove', 'old/empty', expected=1)
    manage('review-remove', '../drive/extra', expected=1)
    run('audit-plan', 'state', 'archive', '3')
    run('audit-run', 'state', 'archive', 'all')
    Path('archive/old').rename('archive/current')
    manage('review-move', 'old', '.ccurate', expected=1)
    manage('review-move', 'old', 'extra', expected=1)
    token, count, identity = review('move', 'old', 'current')
    assert count == 5
    manage('accept-move', 'old', 'current', 'stale', expected=1)
    assert original == ledger.read_bytes()
    manage('accept-move', 'old', 'current', token)
    run('audit', 'archive')
    revised = run('audit-plan', 'state', 'archive', '3').splitlines()
    assert revised[0].split('\t')[4:] == ['6', '5', '0', '0', '1']
    assert any(line.startswith('check\textra\tverified\t') for line in revised)
    assert rows('audit-status', 'state', '0', '0', 'all')[1][13:] == ['0', '0']
    run('audit-run', 'state', 'archive', 'all')
    items = export()
    entry = next(r for r in items if r.get('destination') == 'current/sub/two')
    assert entry['executed_destination'] == 'old/sub/two'
    assert entry['path'] == 'source/sub/two' and entry['supplier']
    assert items[-1]['event'] == 'relocated'
    assert items[-1]['to'] == 'current'
    path = 'current/one'
    file = Path('archive', path)
    saved = ledger.read_bytes()
    Path('drive').rename('missing')
    manage('review-remove', path, expected=1)
    Path('missing').rename('drive')
    supplied = Path('drive/source/one')
    supplied.write_bytes(b'bad')
    manage('review-remove', path, expected=1)
    supplied.write_bytes(b'one')
    token, count, _ = review('remove', path)
    assert count == 1
    manage('remove', 'extra', token, expected=1)
    supplied.write_bytes(b'bad')
    manage('remove', path, token, expected=1)
    assert file.read_bytes() == b'one' and saved == ledger.read_bytes()
    supplied.write_bytes(b'one')
    serial = next(r['operation'] for r in items if r.get('destination') == path)
    stage = ledger.parent / f'recover-{identity}-{serial}'
    file.rename(stage)
    file.write_bytes(b'independent file')
    manage('review-recover', path, expected=1)
    manage('recover', path, expected=1)
    assert file.read_bytes() == b'independent file' and stage.read_bytes() == b'one'
    file.unlink()
    ticket, _, _ = review('recover', path)
    assert ticket != token and not file.exists() and stage.read_bytes() == b'one'
    stage.rename('saved-stage')
    shutil.copy2('saved-stage', stage)
    manage('recover', path, ticket, expected=1)
    assert not file.exists() and stage.read_bytes() == b'one'
    stage.unlink()
    Path('saved-stage').rename(stage)
    assert 'recovery\trecorded' in manage('review-recover', path, '--links').splitlines()
    manage('recover', path, token, expected=1)
    file.write_bytes(b'late collision')
    manage('recover', path, ticket, expected=1)
    assert file.read_bytes() == b'late collision' and stage.read_bytes() == b'one'
    file.unlink()
    link = Path('linked')
    os.link(stage, link)
    manage('recover', path, ticket, expected=1)
    link.unlink()
    assert not file.exists() and stage.read_bytes() == b'one'
    manage('recover', path, ticket)
    assert not stage.exists() and file.read_bytes() == b'one'
    file.rename(stage)
    manage('recover', path)
    assert not stage.exists() and file.read_bytes() == b'one'
    token, _, _ = review('remove', path)
    manage('remove', path, token)
    assert not file.exists() and supplied.read_bytes() == b'one'
    assert not stage.exists()
    assert any(r.get('status') == 'removed' and r['path'] == 'source/one' for r in export())
    run('audit', 'archive')
    revised = run('audit-plan', 'state', 'archive', '3').splitlines()
    assert revised[0].split('\t')[4:] == ['5', '0', '0', '0', '5']
    assert rows('audit-status', 'state', '0', '0', 'all')[1][13:] == ['0', '0']
    run('audit-run', 'state', 'archive', 'all')
    run('move', 'project', 'old', 'current')
    run('approve', 'project')
    run('execute', 'project', 'archive')
    assert file.read_bytes() == b'one'
    run('audit', 'archive')
    run('verify-migration', 'project', 'archive')
    print('Subtree mapping, immutable origins, source guards, collision recovery and recopy passed')

    # A physical move refuses untracked names, stale confirmations and overwrite.
    top = Path('archive/current')
    single = 'current/one'
    (top / 'foreign').write_bytes(b'outside the archive')
    manage('review-relocate', 'current', 'moved', expected=1)
    (top / 'foreign').unlink()
    stamp = Path('drive/source').stat().st_mtime_ns
    os.utime(top, ns=(stamp, stamp))
    token, count, _ = review('relocate', 'current', 'moved')
    assert count == 5
    lines = manage('review-relocate', 'current', 'moved', '--links').splitlines()
    assert len(lines) == 6 and all(item.startswith('link\t') for item in lines[1:])
    manage('relocate', 'current', 'moved', 'stale', expected=1)
    Path('archive/moved').mkdir()
    manage('relocate', 'current', 'moved', token, expected=1)
    Path('archive/moved').rmdir()
    manage('relocate', 'current', 'moved', token)
    assert not top.exists()
    assert Path('archive/moved/sub/two').read_bytes() == b'two'
    run('audit', 'archive')
    manage('relocate', 'moved', 'current', review('relocate', 'moved', 'current')[0])
    token, count, _ = review('relocate', single, 'current/sub/new')
    assert count == 1
    manage('review-relocate', single, 'current/sub/two', expected=1)
    manage('relocate', single, 'current/sub/new', token)
    run('audit', 'archive')
    manage('relocate', 'current/sub/new', single, review('relocate', 'current/sub/new', single)[0])
    run('audit', 'archive')
    run('verify-migration', 'project', 'archive')
    print('Guarded physical file and tree moves, conflicts and parent metadata passed')

    assert run('archive-file', 'archive', identity, single).strip() == str(file.resolve())
    run('archive-file', 'archive', uid, single, expected=1)
    run('archive-file', 'archive', identity, '../drive/extra', expected=1)
    run('archive-file', 'archive', identity, 'current', expected=1)
    run('archive-file', 'archive', identity, 'current/sub/new', expected=1)
    # Portable metadata has no authority until a separate live audit succeeds.
    run('archive-index', 'archive', 'portable.ccr')
    assert Path('portable.ccr').read_bytes() == ledger.read_bytes()
    run('archive-index', 'archive', 'portable.ccr', expected=1)
    run('archive-index', 'archive', 'drive/danger.ccr', expected=1)
    run('archive-index', 'archive', 'archive/danger.ccr', expected=1)
    run('archive-import', 'archive', 'portable.ccr', expected=1)
    Path('other').mkdir()
    run('archive-import', 'other', 'portable.ccr')
    run('archive-import', 'other', 'portable.ccr', expected=1)
    run('archive-verify', 'other', expected=1)
    run('archive-activate', 'other', expected=1)
    assert not Path('other/.ccurate/archive.ccr').exists()
    assert rows('archive-names', 'other')[0][1:3] == ['source', uid]
    names = rows('archive-names', 'other', uid, 'source/sub', '0', '1')
    assert names[0][3:7] == ['two', 'drive', 'current/sub/two', 'unchecked'], names
    # Browser checks are explicit and page-limited. They never activate a
    # portable index, and a detached ledger cannot supply a payload root.
    arguments = [uid, 'source/sub', '0', '1', '--verify', names[-1][2]]
    run('archive-names', 'portable.ccr', *arguments, expected=1)
    run('archive-names', 'other', *arguments[:-1], uid, expected=1)
    run('archive-names', 'other', uid, 'source/sub', '0', '101', '--verify', identity,
        expected=1)
    folder_args = [uid, '', '1', '1', '--verify', identity]
    # The explicitly mapped parent is listed once despite its descendants.
    parent, summary = run('archive-names', 'other', *folder_args, expected=2).splitlines()
    assert parent.split('\t')[1:7] == ['dir', uid, 'source', 'drive', 'current', 'unchecked']
    assert parent.endswith('\tinaccessible') and summary.split('\t')[1:] == ['2', identity, '1', '1']
    absent = run('archive-names', 'other', *arguments, expected=2).splitlines()
    assert absent[0].split('\t')[9] == 'inaccessible' and absent[1].endswith('\t1\t1')
    assert not Path('other/.ccurate/archive.ccr').exists()
    shutil.copytree('archive/current', 'other/current', copy_function=shutil.copy2)
    shutil.copy2('archive/extra', 'other/extra')
    assert rows('archive-names', 'other', *folder_args)[0][-1] == 'matched'
    checked = rows('archive-names', 'other', *arguments)
    assert checked[0][6] == 'unchecked' and checked[0][9] == 'matched'
    assert not Path('other/.ccurate/archive.ccr').exists()
    run('archive-activate', 'other')
    run('audit', 'other')
    current_dir = Path('other/current')
    original_mode = current_dir.stat().st_mode
    current_dir.chmod(original_mode ^ 0o001)
    mismatch = run('archive-names', 'other', *folder_args, expected=2)
    assert mismatch.splitlines()[0].endswith('\tmetadata')
    current_dir.chmod(original_mode)
    current_file = Path('other/current/sub/two')
    current_file.chmod(current_file.stat().st_mode ^ 0o100)
    mismatch = run('archive-names', 'other', *arguments, expected=2)
    assert mismatch.splitlines()[0].endswith('\tmetadata')
    current_file.write_bytes(b'TWO')
    mismatch = run('archive-names', 'other', *arguments, expected=2)
    assert mismatch.splitlines()[0].endswith('\tcontent')
    assert current_file.read_bytes() == b'TWO'
    assert rows('archive-names', 'other', uid, 'source/sub', '0', '1')[0][6] == 'recorded'
    run('archive-activate', 'other', expected=1)
    Path('bad.ccr').write_bytes(ledger.read_bytes()[:-1])
    Path('empty').mkdir()
    run('archive-import', 'empty', 'bad.ccr', expected=1)
    assert not list(Path('empty').iterdir())
    print('Detached index, original browsing, no overwrite and mandatory live audit passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('drive/empty/leaf').mkdir(parents=True)
    Path('drive/empty/zero').touch()
    Path('archive').mkdir()
    run('init', 'project', 'Empty physical moves')
    uid = scan('project', 'drive')
    run('add', 'project', uid, 'empty', 'first')
    run('approve', 'project')
    first_copy('project', 'archive')
    manage('review-interrupted-move', expected=1)
    for old, new, count in [('first/zero', 'first/%new', 1),
                            ('first/leaf', 'first/new leaf', 1),
                            ('first', 'second', 3)]:
        token, number, _ = review('relocate', old, new)
        assert number == count
        manage('relocate', old, new, 'stale', expected=1)
        source, target = Path('archive', old), Path('archive', new)
        assert source.exists() and not target.exists()
        attrs = os.listxattr(source) if hasattr(os, 'listxattr') else []
        manage('relocate', old, new, token)
        assert target.exists() and not source.exists()
        if hasattr(os, 'listxattr'):
            assert os.listxattr(target) == attrs
            assert 'user.ccurate.relocation' not in os.listxattr('archive/.ccurate')
        run('audit', 'archive')
    Path('archive/second').rename('archive/external')
    manage('review-move', 'second', 'external', expected=1)
    Path('archive/external').rename('archive/second')
    run('audit', 'archive')
    print('Empty files, folders and empty-only trees move only under managed review')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('drive/empty').mkdir(parents=True)
    Path('archive').mkdir()
    run('init', 'p', 'Repeated original folder')
    uid = scan('p', 'drive')
    run('add', 'p', uid, 'empty', 'first', 'empty', 'second')
    run('approve', 'p')
    first_copy('p', 'archive')
    identity = rows('archive-names', 'archive')[-1][2]
    Path('archive/second').rmdir()
    Path('archive/second').touch()
    args = [uid, '', '0', '10', '--verify', identity]
    a, b, totals = run('archive-names', 'archive', *args, expected=2).splitlines()
    assert a.split('\t')[3:6] == ['empty', 'drive', 'first'] and a.endswith('\tmatched')
    assert b.split('\t')[3:6] == ['empty', 'drive', 'second'] and b.endswith('\ttype')
    assert totals.split('\t')[1:] == ['2', identity, '2', '1']
    print('Repeated empty directory placements and wrong physical type passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    os.environ['XDG_STATE_HOME'] = str(Path(work, 'state'))
    for directory in ('drive', 'secondary', 'archive', 'restore'):
        Path(directory).mkdir()
    Path('drive/preferred').write_bytes(b'shared')
    Path('secondary/alias').write_bytes(b'shared')
    Path('drive/only').write_bytes(b'unique')
    run('init', 'project', 'Locked reads')
    primary = scan('project', 'drive')
    alternate = scan('project', 'secondary')
    run('add', 'project', primary, 'preferred', 'first', 'only', 'second')
    run('approve', 'project')
    with open('drive/preferred', 'rb') as preferred, open('drive/only', 'rb') as only:
        fcntl.flock(preferred, fcntl.LOCK_EX | fcntl.LOCK_NB)
        fcntl.flock(only, fcntl.LOCK_EX | fcntl.LOCK_NB)
        first_copy('project', 'archive', expected=2)
        assert Path('archive/first').read_bytes() == b'shared'
        assert not Path('archive/second').exists()
    run('execute', 'project', 'archive')
    supplied = {row['destination']: row['uuid'] for row in export() if row['supplier']}
    assert supplied == {'first': alternate, 'second': primary}, supplied
    identity = rows('archive-names', 'archive')[-1][2]
    with open('archive/first', 'rb') as busy:
        fcntl.flock(busy, fcntl.LOCK_EX | fcntl.LOCK_NB)
        run('archive-file', 'archive', identity, 'first', expected=1)
        run('scope', 'project', '--statistics', 'audit-file', primary, 'preferred',
            'archive', '--bound', expected=1)
        run('restore-check', 'archive', primary, 'restore', expected=1)
        run('restore', 'archive', primary, 'restore', expected=1)
        assert not list(Path('restore').iterdir())
    run('restore', 'archive', primary, 'restore')
    assert Path('restore/preferred').read_bytes() == b'shared'
    assert Path('restore/only').read_bytes() == b'unique'
    print('Locked donors, waiting, alternate origin, audit and restore retry passed')
