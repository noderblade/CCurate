"""Partial refresh preserves offline siblings, exact identities and approved bytes."""
from collections import Counter
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

from system import binary, first_copy, rows, run, scan


def check_inventory(source, files, directories):
    run('verify', 'A.ccs')
    run('verify', 'p')
    wanted = set(files.values()) - {b''}
    assert rows('compare', 'p')[0] == ['total', str(len(wanted)), str(sum(map(len, wanted)))]
    counts = Counter(files.values())
    observed = {}
    seen_dirs = set()
    for folder in directories | {''}:
        for record in rows('list', 'p', source, folder, '0', '1000'):
            name = record[2]
            assert name.rpartition('/')[0] == folder
            if record[1] == 'dir':
                seen_dirs.add(name)
            else:
                assert record[1] == 'file' and name not in observed, record
                data = files[name]
                assert record[3:5] == [str(len(data)), '1'], record
                if data:
                    assert record[5:7] == [str(counts[data]), '1'], record
                    assert record[-1] == hashlib.sha512(data).hexdigest(), record
                observed[name] = data
    assert files == observed and seen_dirs == directories


def reject(source, folder, verb='incremental'):
    before = [Path(f).read_bytes() for f in ('p', 'A.ccs')]
    run(verb, 'p', source, folder, expected=1)
    assert before == [Path(f).read_bytes() for f in ('p', 'A.ccs')], (folder, verb)


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    # Singleton, pair and longer postings span multiple digest pages.
    # All indexed files precede the added metadata-only rows.
    files = {f'item-{i:03d}': str(i).encode() for i in range(120)}
    files.update({'pair': b'1', 'third': b'2', 'second': b'2', 'folder/old': b''})
    dirs = {'folder', 'sibling'}
    for path in dirs:
        Path('A', path).mkdir(parents=True)
    for name, data in files.items():
        Path('A', name).write_bytes(data)
    run('init', 'p', 'Metadata refresh')
    source = scan('p', 'A')

    def refresh(reuse):
        before = Path('A.ccs').read_bytes()
        cp = subprocess.run([binary, 'incremental', 'p', source], capture_output=True,
                            timeout=60, check=True)
        assert (b'Retained checked digest' in cp.stderr) == reuse, cp.stderr
        after = Path('A.ccs').read_bytes()
        assert before[101:138] != after[101:138]
        check_inventory(source, files, dirs)

    # Both root count and child spans must be rewritten despite page reuse.
    for name in ('zz-empty', 'folder/new', 'sibling/empty'):
        Path('A', name).touch()
        files[name] = b''
    refresh(True)
    Path('A/folder').chmod(Path('A/folder').stat().st_mode ^ 0o040)
    refresh(True)
    # Insertion shifts every digest occurrence without changing any bytes.
    Path('A/first').touch()
    files['first'] = b''
    refresh(False)
    # The number of indexed files alone cannot prove their checksums match.
    files['second'] = b'9'
    Path('A/second').write_bytes(files['second'])
    refresh(False)
    # Losing one member of a pair preserves the number of unique digests.
    files['pair'] = b''
    Path('A/pair').write_bytes(b'')
    refresh(False)
    print('Retained digest pages with new hierarchy and safe shifted, edited and lost rows passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    selected = 'P/focus'
    dirs = {'A', 'A/early', 'P', 'P/first', selected, 'P/focus/deep',
            'P/focus2', 'P/focus2/kept', 'Z', 'Z/end', 'Z/end/last'}
    files = {'A/early/x': b'was', 'P/first/a': b'other', 'P/focus/change': b'was',
             'P/focus/deep/anchor': b'anchor', 'P/focus/drop': b'drop',
             'P/focus2/kept/copy': b'new', 'Z/end/last/zero': b''}
    # One retained posting spans more than one merge batch. The remaining
    # singleton digests are split across multiple batches and index pages.
    for i in range(310):
        files[f'P/focus2/equal-{i}'] = b'anchor'
    for i in range(550):
        files[f'Z/end/distinct-{i}'] = str(i).encode()
    for path in dirs | {'P/focus/hidden'}:
        (Path('A') / path).mkdir(parents=True, exist_ok=True)
    for path, data in files.items():
        (Path('A') / path).write_bytes(data)
    Path('A/P/focus/hidden/secret').write_bytes(b'excluded')
    run('init', 'p', 'Partial refresh')
    a = scan('p', 'A', 'P/focus/hidden')
    run('add', 'p', a, 'P/focus/change', 'saved')
    run('approve', 'p')
    original = rows('status', 'p')[1]
    # An entire previously indexed branch disappears, another is replaced
    # by a link, and a similar prefix changes. None belongs to this refresh.
    os.rename('A/Z', 'offline')
    os.rename('A/A', 'earlier')
    os.symlink('../earlier', 'A/A')
    Path('A/P/focus2/kept/copy').write_bytes(b'wrong')
    Path('A/unseen').write_bytes(b'wrong')
    old_mtime = Path('A/P/focus/change').stat().st_mtime_ns
    del files['P/focus/drop']
    Path('A/P/focus/drop').unlink()
    Path('A/P/focus/new/empty').mkdir(parents=True)
    dirs.update({'P/focus/new', 'P/focus/new/empty'})
    for path, data in [('P/focus/change', b'new'), ('P/focus/new/b', b'anchor'),
                       ('P/focus/deep/duplicate', b'39')]:
        files[path] = data
        (Path('A') / path).write_bytes(data)
    Path('A/P/focus/change').chmod(0o600)
    os.utime('A/P/focus/change', ns=(old_mtime, old_mtime))
    run('incremental', 'p', a, selected)
    check_inventory(a, files, dirs)
    status = rows('status', 'p')
    assert status[1][14] == original[14] and status[1][20] != original[20]
    assert status[0][2] == '1'
    assert rows('plan-details', 'p')[0][6] == 'alternate'
    assert run('exclusions', 'p', a) == 'exclude\tP/focus/hidden'
    origins = ('locations', 'p', a, 'P/focus/new/b')
    members = rows(*origins)
    assert len(members) == 312
    for order, key, reverse in [('name', lambda r: r[2], False), ('-name', lambda r: r[2], True),
                                ('source', lambda r: r[1], False),
                                ('-mtime', lambda r: (Path('A') / r[2]).stat().st_mtime_ns, True)]:
        expected = sorted(members, key=key, reverse=reverse)
        assert rows(*origins, '98', '104', order) == expected[98:202]
        inspected = rows(*origins, '301', '100', '--inspect', order)
        assert [r for r in inspected if r[0] == 'match'] == expected[301:]
    run(*origins, '0', '50', 'unknown', expected=1)
    files['P/focus/new/b'] = b'changed'
    Path('A/P/focus/new/b').write_bytes(b'changed')
    os.rename('A/P/focus/new/empty', 'A/P/focus/new/empty2')
    dirs.remove('P/focus/new/empty')
    dirs.add('P/focus/new/empty2')
    run('refresh', 'p', a, selected)
    check_inventory(a, files, dirs)
    # Invalid selections cannot fall through to a full scan.
    for bad in ('', '.', '..', '/P', 'P/', 'P//focus', 'P/../P', 'P/./focus',
                'P/focus/change', 'P/focus/hidden', 'P/missing', 'Z', 'A/early'):
        reject(a, bad)
    reject(a, selected, 'refresh-confirmed')
    os.rename('A/P/focus', 'absent')
    reject(a, selected, 'refresh')
    os.symlink('../../absent', 'A/P/focus')
    reject(a, selected)
    os.unlink('A/P/focus')
    os.rename('absent', 'A/P/focus')
    # Losing half this folder is suspicious, even with 860 surviving paths
    # outside the selection and an exact content witness inside it.
    Path('A/P/focus/change').unlink()
    Path('A/P/focus/new/b').unlink()
    reject(a, selected, 'refresh')
    run('unbind', 'p', a)
    reject(a, selected)
    os.rename('A', 'remounted')
    run('bind', 'p', a, 'remounted')
    reject(a, 'P/focus/deep')
    print('Scoped updates, exact merge, unchanged siblings, approval and loss guards passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('A/only').mkdir(parents=True)
    Path('A/only/a').write_bytes(b'unchanged')
    run('init', 'p', 'Only directory')
    a = scan('p', 'A')
    Path('A/only/b').write_bytes(b'unchanged')
    run('refresh', 'p', a, 'only')
    check_inventory(a, {'only/a': b'unchanged', 'only/b': b'unchanged'}, {'only'})
    run('exclude', 'p', a, 'only')
    check_inventory(a, {}, set())
    print('All previous digest references replaced or removed passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('A/folder/nested').mkdir(parents=True)
    Path('A/folder/nested/deep').write_bytes(b'old')
    Path('A/folder/hidden').write_bytes(b'ignored')
    for child in ('absent', 'changed', 'same', 'trailing'):
        Path('A/folder', child).write_bytes(b'original')
    run('init', 'p', 'Read-only direct check')
    a = scan('p', 'A', 'folder/hidden', 'private')
    run('add', 'p', a, 'folder/changed', 'keep')
    run('approve', 'p')
    before = [Path(f).read_bytes() for f in ('p', 'A.ccs')]
    Path('A/folder/nested/deep').write_bytes(b'changed at a deeper level')
    Path('A/folder/changed').write_bytes(b'new')
    Path('A/folder/absent').unlink()
    Path('A/folder/trailing').unlink()
    Path('A/folder/add').write_bytes(b'new')
    # Force an observable directory delta even on coarse timestamp media.
    Path('A/folder').chmod(Path('A/folder').stat().st_mode ^ 0o040)
    Path('A/private').mkdir()
    os.symlink('folder', 'A/link')
    child = rows('check-folder', 'p', a, 'folder')[0]
    assert child[0] == 'children' and child[1] in ('matched', 'uncertain')
    assert child[2:] == ['1', '2', '1', '2', '0'], child
    root = rows('check-folder', 'p', a)[0]
    assert root[2:] == ['1', '0', '1', '0', '0'], root
    for bad in ('folder/hidden', '../A', 'folder/changed', 'link', 'private'):
        reject(a, bad, 'check-folder')
    os.rename('A/folder', 'moved')
    os.symlink('../moved', 'A/folder')
    reject(a, 'folder', 'check-folder')
    assert before == [Path(f).read_bytes() for f in ('p', 'A.ccs')]
    print('Read-only one-level child comparison, exclusions and symlink refusal passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    # Two projects remember different media at the same mount path. Both
    # contain an identical in-scope anchor so content sampling alone fails.
    for drive in ('A', 'replacement'):
        Path(drive, 'scope').mkdir(parents=True)
        Path(drive, 'scope/anchor').write_bytes(b'common')
        Path(drive, 'scope/edited').write_bytes(drive.encode())
        Path(drive, 'outside').write_bytes(drive.encode())
        Path(drive, 'ignored').write_bytes(b'ignored')
    run('init', 'p', 'Original')
    a = scan('p', 'A')
    run('init', 'q', 'Second project')
    run('attach', 'q', 'A.ccs')
    os.rename('A', 'original')
    os.rename('replacement', 'A')
    run('bind', 'q', a, 'A')
    run('refresh-confirmed', 'q', a)
    os.rename('A', 'replacement')
    os.rename('original', 'A')

    def check_stale():
        assert rows('status', 'p')[1][13] == 'changed'
        assert rows('check-folder', 'p', a, 'scope')[0][1] == 'uncertain'
        reject(a, 'scope')
        reject(a, 'scope', 'refresh')

    check_stale()
    run('layout-save', 'p', 'desktop')
    run('unbind', 'p', a)
    run('bind', 'p', a, 'A')
    run('add', 'p', a, 'scope/edited', 'selected')
    run('approve', 'p')
    check_stale()
    run('describe', 'p', a, 'A', 'New note')
    check_stale()
    run('exclude', 'p', a, 'ignored')
    check_stale()
    # The reader observes the mismatch but must defer correction of a
    # single donor. No changed bytes can reach the approved destination.
    catalog = Path('A.ccs').read_bytes()
    Path('out').mkdir()
    first_copy('p', 'out', expected=2)
    assert not Path('out/selected').exists()
    assert catalog == Path('A.ccs').read_bytes()
    check_stale()
    run('incremental', 'p', a)
    assert rows('status', 'p')[1][13] == 'current'
    Path('A/scope/edited').write_bytes(b'updated')
    run('refresh', 'p', a, 'scope')
    check_inventory(a, {'scope/anchor': b'common', 'scope/edited': b'updated', 'outside': b'A'},
                    {'scope'})
    assert rows('status', 'q')[1][13] == 'changed'
    print('Shared mount reuse, retained stale binding and full-source reconciliation passed')


# Live and retained siblings move to new row numbers in both directions.
# A file replacing a directory cannot inherit a child occurrence or digest.
with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    dirs = {'B', 'B/nested', 'M', 'R', 'R/retired'}
    files = {'A': b'was a file', 'B/drop': b'drop', 'B/nested/zero': b'',
             'M/anchor': b'anchor', 'R/retired/child': b'stale'}
    for i in range(310):
        files[f'B/nested/f-{i:04d}'] = b'anchor' if i % 2 else str(i).encode()
        files[f'M/f-{i:04d}'] = b'anchor' if i % 2 else str(i).encode()
    for path in dirs:
        (Path('A') / path).mkdir(parents=True, exist_ok=True)
    for path, data in files.items():
        (Path('A') / path).write_bytes(data)
    run('init', 'p', 'Full incremental')
    a = scan('p', 'A')
    for path in ('A', 'B/drop', 'R/retired/child'):
        (Path('A') / path).unlink()
        del files[path]
    Path('A/R/retired').rmdir()
    dirs.remove('R/retired')
    for path in ('A/early', 'A', 'N'):
        (Path('A') / path).mkdir(parents=True, exist_ok=True)
        dirs.add(path)
    for path, data in {'A/early/f': b'anchor', 'R/retired': b'later', 'M/f-0024': b'new',
                       'B/nested/f-0309': b'', 'N/f': b'anchor'}.items():
        (Path('A') / path).write_bytes(data)
        files[path] = data
    run('incremental', 'p', a)
    check_inventory(a, files, dirs)
    run('incremental', 'p', a)
    check_inventory(a, files, dirs)
    print('Incremental digest reuse across moved rows, new directories and file type changes passed')
