"""Read-only comparison of current catalogs against an archive or a ledger copy."""
import fcntl
import os
from pathlib import Path
import tempfile
from urllib.parse import unquote_to_bytes

from system import first_copy, rows, run, scan


def comparison(archive, *page, live=False):
    flags = ['--verify'] if live else []
    result = rows('compare-archive', 'work', archive, *page, *flags)
    header = result[0]
    assert header[0] == 'archive' and len(header[1]) == 36
    assert header[2] == ('live' if live else 'ledger-only')
    totals, page_rows = {}, []
    for row in result[1:]:
        if row[0] == 'diff':
            assert len(row) == 6
            page_rows.append((row[1], row[2], unquote_to_bytes(row[3]),
                              unquote_to_bytes(row[4]), int(row[5])))
        else:
            assert len(row) == 3 and row[0] not in totals
            totals[row[0]] = int(row[1]), int(row[2])
    expected = {'covered', 'new-content', 'archive-only', 'new-name', 'metadata',
                'new-marker', 'archive-marker', 'unknown', 'pending'}
    if live:
        expected.update(['unconfirmed', 'live-ok', 'live-access', 'live-bytes',
                         'live-metadata', 'live-unstable'])
    assert set(totals) == expected
    return header, totals, page_rows


def changed_collection():
    for path in ['A', 'B', 'target']:
        Path(path).mkdir()
    run('init', 'original', 'Original')
    Path('A/video').write_bytes(b'film')
    Path('A/video').chmod(0o600)
    Path('A/other').write_bytes(b'old')
    Path('A/empty').touch()
    Path('A/folder').mkdir()
    a = scan('original', 'A')
    run('add', 'original', a, 'video', 'selected', 'other', 'prior',
        'empty', 'one', 'empty', 'two', 'folder', 'folder')
    run('approve', 'original')
    first_copy('original', 'target')
    ledger = Path('target/.ccurate/archive.ccr')
    saved = ledger.read_bytes()
    detached = Path('detached.ccr')
    detached.write_bytes(saved)

    # A separate, unapproved project can compare a prior archive before editing.
    run('init', 'work', 'Next collection')
    run('attach', 'work', 'A.ccs')
    header, totals, entries = comparison('target')
    assert header[-1] == '0' and not entries, (totals, entries)
    assert totals['covered'] == (2, 7)
    assert comparison('detached.ccr') == (header, totals, entries)
    run('compare-archive', 'work', 'detached.ccr', '--verify', expected=1)
    run('compare-archive', 'work', 'target', '--verify', 'bad', expected=1)
    _, checked, issues = comparison('target', live=True)
    assert checked['covered'] == (2, 7) and checked['live-ok'] == (5, 7), checked
    assert checked['unconfirmed'] == (0, 0) and not issues
    Path('target/selected').chmod(0o644)
    _, checked, issues = comparison('target', live=True)
    assert checked['covered'] == (2, 7)
    assert checked['live-metadata'] == (1, 4)
    assert issues == [('live-metadata', a, b'video', b'selected', 4)]
    Path('target/selected').chmod(0o600)

    # Same path with different bytes, same bytes with new paths, changed
    # metadata, an added directory and an absent repeated empty marker.
    Path('A/other').write_bytes(b'new')
    Path('A/video').chmod(0o644)
    Path('A/empty').unlink()
    Path('A/additional').mkdir()
    run('bind', 'work', a, 'A')
    run('refresh', 'work', a)
    Path('B/alias%\t').write_bytes(b'film')
    Path('B/alias2').write_bytes(b'film')
    Path('B/new').write_bytes(b'new')
    b = scan('work', 'B')
    Path('A').rename('A.offline')
    Path('B').rename('B.offline')
    before = [Path(p).read_bytes() for p in ['work', 'A.ccs', 'B.ccs']]
    header, totals, entries = comparison('target')
    assert totals['covered'] == (1, 4)
    assert totals['new-content'] == (1, 3) and totals['archive-only'] == (1, 3)
    assert totals['metadata'] == (1, 4)
    assert totals['new-name'] == (2, 8)
    assert totals['new-marker'] == totals['archive-marker'] == (1, 0)
    assert totals['unknown'] == totals['pending'] == (0, 0)
    assert ('new-name', b, b'alias%\t', b'selected', 4) in entries
    assert ('metadata', a, b'video', b'selected', 4) in entries
    assert ('new-content', a, b'other', b'', 3) in entries
    assert ('archive-only', a, b'other', b'prior', 3) in entries
    assert len(entries) == 7 and ledger.read_bytes() == saved

    # The detached copy has no live payload access, and a damaged live file
    # never turns a historical completion into a new verification claim.
    Path('target/selected').write_bytes(b'bad!')
    run('audit', 'target', expected=1)
    assert comparison('target') == (header, totals, entries)
    _, checked, issues = comparison('target', live=True)
    assert checked['live-bytes'] == checked['unconfirmed'] == (1, 4)
    assert checked['covered'] == (0, 0) and checked['new-content'] == (1, 3)
    assert ('live-bytes', a, b'video', b'selected', 4) in issues
    assert ('new-name', b, b'alias%\t', b'selected', 4) in issues
    assert comparison('target', '1', '3', live=True)[2] == issues[1:4]
    Path('target/prior').rename('missing-prior')
    _, checked, issues = comparison('target', live=True)
    assert checked['archive-only'] == (0, 0) and checked['live-access'] == (1, 3)
    assert ('live-access', a, b'other', b'prior', 3) in issues
    Path('missing-prior').rename('target/prior')
    assert ledger.read_bytes() == saved
    Path('target').rename('offline')
    assert comparison('detached.ccr') == (header, totals, entries)
    assert comparison('detached.ccr', '0', '0') == (header, totals, [])
    for offset in range(0, len(entries) + 2, 2):
        assert comparison('detached.ccr', str(offset), '2') == (header, totals, entries[offset:offset+2])
    assert detached.read_bytes() == saved
    assert [Path(p).read_bytes() for p in ['work', 'A.ccs', 'B.ccs']] == before
    Path('A.ccs').rename('missing')
    header, totals, entries = comparison('detached.ccr')
    assert header[-1] == '1' and ('unknown', a, b'', b'', 0) in entries
    assert totals['archive-only'] == totals['archive-marker'] == (0, 0)
    assert totals['covered'] == (1, 4) and totals['unknown'][0] >= 2
    detached.write_bytes(saved[:-1])
    run('compare-archive', 'work', 'detached.ccr', expected=1)
    Path('symlink').symlink_to('offline/.ccurate/archive.ccr')
    run('compare-archive', 'work', 'symlink', expected=1)


def pending_and_unknown():
    for path in ['A', 'A/d', 'B', 'target']:
        Path(path).mkdir()
    run('init', 'work', 'Waiting')
    Path('A/d/f').write_bytes(b'file')
    a = scan('work', 'A')
    Path('B/locked').write_bytes(b'hold')
    with Path('B/locked').open('rb') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        b = scan('work', 'B')
    run('add', 'work', a, 'd', 'dir')
    run('approve', 'work')
    Path('A').rename('offline')
    first_copy('work', 'target', expected=2)
    header, totals, entries = comparison('target')
    assert header[-1] == '0' and totals['covered'] == (0, 0)
    assert totals['pending'] == (1, 0) and totals['new-content'] == (1, 4)
    assert ('unknown', b, b'locked', b'', 4) in entries
    assert ('pending', a, b'd', b'dir', 0) in entries
    _, verified, details = comparison('target', live=True)
    assert verified['pending'] == (1, 0) and verified['live-ok'] == (0, 0)
    assert ('pending', a, b'd', b'dir', 0) in details


for exercise in (changed_collection, pending_and_unknown):
    start = os.getcwd()
    with tempfile.TemporaryDirectory() as work:
        try:
            os.chdir(work)
            exercise()
        finally:
            os.chdir(start)
print('Offline and verified live comparison, aliases, metadata, missing evidence and paging passed')
