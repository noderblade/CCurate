"""Exercise physical management exclusively in an isolated disposable archive."""
import json
import os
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
    manage('review-move', 'old', 'elsewhere', expected=1)
    manage('review-remove', 'old', expected=1)
    manage('review-remove', 'old/empty', expected=1)
    manage('review-remove', '../drive/extra', expected=1)
    run('audit-plan', 'state', 'archive', '3')
    Path('archive/old').rename('archive/current')
    manage('review-move', 'old', '.ccurate', expected=1)
    manage('review-move', 'old', 'extra', expected=1)
    token, count, identity = review('move', 'old', 'current')
    assert count == 5
    manage('accept-move', 'old', 'current', 'stale', expected=1)
    assert original == ledger.read_bytes()
    manage('accept-move', 'old', 'current', token)
    run('audit', 'archive')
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
    manage('recover', path, expected=1)
    assert file.read_bytes() == b'independent file' and stage.read_bytes() == b'one'
    file.unlink()
    manage('recover', path)
    assert not stage.exists() and file.read_bytes() == b'one'
    token, _, _ = review('remove', path)
    manage('remove', path, token)
    assert not file.exists() and supplied.read_bytes() == b'one'
    assert not stage.exists()
    assert any(r.get('status') == 'removed' and r['path'] == 'source/one' for r in export())
    run('audit', 'archive')
    run('audit-run', 'state', 'archive', 'all')
    run('move', 'project', 'old', 'current')
    run('approve', 'project')
    run('execute', 'project', 'archive')
    assert file.read_bytes() == b'one'
    run('audit', 'archive')
    run('verify-migration', 'project', 'archive')
    print('Subtree mapping, immutable origins, source guards, collision recovery and recopy passed')
