"""Check whole-folder sorting and filtering against an independent byte oracle."""
from collections import Counter, defaultdict
import os
from pathlib import Path
import sys
import tempfile
from urllib.parse import unquote_to_bytes

from system import first_copy, rows, run, scan


def directory(owner, folder='', order='name', query='', offset=0, limit=113):
    page, *entries = rows('directory', 'p', owner, folder, order, query, str(offset), str(limit))
    assert page[0] == 'page' and len(page) == 4, page
    assert all(len(e) >= 15 and e[0] == 'row' for e in entries), entries[:1]
    return tuple(map(int, page[1:])), entries


def basename(entry):
    return unquote_to_bytes(entry[2]).split(b'/')[-1]


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    for path in ('A/outer', 'B', 'C'):
        Path(path).mkdir(parents=True)
    for i in range(557):
        name = f'{i:04d} {"Mark" if i % 3 else "mark"}'
        file = Path('A/outer', name)
        if i % 17 == 0:
            file.mkdir()
            (file / 'nested').write_bytes(b'nested')
        else:
            group = (i * 371) % 402
            payload = b'' if i % 53 == 0 else bytes([group % 251]) + str(group).encode() * (group % 9)
            file.write_bytes(payload)
            file.chmod(0o600 if i % 2 else 0o644)
            if i % 7 == 0:
                Path('B', name).write_bytes(payload)
            if i % 11 == 0:
                Path('C', name).write_bytes(payload)
        # Interleaved timestamps, including ties and sub-second differences.
        value = (i % 23 - 1) * 1_000_000_000 + i % 4
        os.utime(file, ns=(value, value))
    Path('A/outer/zzzz').mkdir()
    Path('A/outer/single%\n\t').write_bytes(b'literal')
    if sys.platform != 'darwin':
        with open(b'A/outer/invalid\xff', 'wb') as f:
            f.write(b'raw')
    Path('A/states/folder').mkdir(parents=True)
    Path('A/states/body').write_bytes(b'status fixture')
    Path('A/states/empty').touch()
    Path('A/states/link').symlink_to('absent')
    os.mkfifo('A/states/pipe')
    run('init', 'p', 'Full directory')
    a, b, c = (scan('p', source) for source in 'ABC')
    run('add', 'p', a, 'outer/0001 Mark', 'selected', 'outer/zzzz', 'folder')
    planned = Path('A/outer/0001 Mark').read_bytes()

    contents = Counter()
    sources = defaultdict(set)
    for source in 'ABC':
        for entry in Path(source).rglob('*'):
            if entry.is_file():
                payload = entry.read_bytes()
                if payload:
                    contents[payload] += 1
                    sources[payload].add(source)

    facts = {}
    folders = set()
    for entry in Path('A/outer').iterdir():
        name = os.fsencode(entry.name)
        st = entry.stat()
        if entry.is_dir():
            folders.add(name)
            facts[name] = dict(size=0, paths=0, sources=0, plan=int(name == b'zzzz'))
        else:
            payload = entry.read_bytes()
            facts[name] = dict(size=len(payload), paths=contents[payload] if payload else 1,
                               sources=len(sources[payload]) if payload else 1,
                               plan=int(payload == planned))
        facts[name]['mtime'] = st.st_mtime_ns
        facts[name]['mode'] = st.st_mode & 0o7777
    for source in 'ABC':
        os.rename(source, source + '-unplugged')

    # Birth time may be unavailable. Check order using the values actually observed.
    total = len(facts)
    header, observed = directory(a, 'outer', limit=total)
    assert header == (total, total, 0)
    assert len(observed) == total
    for entry in observed:
        name = basename(entry)
        f = facts[name]
        assert int(entry[3]) == f['size']
        assert tuple(map(int, entry[5:9])) == (f['paths'], f['sources'], f['plan'], f['mtime'])
        f['btime'] = int(entry[11])
        assert int(entry[12], 8) == f['mode']
        state = 5 if name in folders else 4 if f['size'] else 3
        f['status'] = (state, entry[10] == 'complete')

    for key in ('name', 'size', 'mtime', 'btime', 'mode', 'status', 'paths', 'sources', 'plan'):
        for reverse in (False, True):
            order = ('-' if reverse else '') + key
            names = sorted(facts, reverse=key == 'name' and reverse)
            if key != 'name':
                names.sort(key=lambda name: facts[name][key], reverse=reverse)
                if key == 'btime':
                    names.sort(key=lambda name: facts[name]['btime'] == 0)
            names.sort(key=lambda name: name not in folders)
            actual = []
            for offset in range(0, total, 113):
                header, result = directory(a, 'outer', order, offset=offset)
                assert header == (total, total, offset)
                actual.extend(map(basename, result))
            assert actual == names, (order, next((i, x, y) for i, (x, y) in
                                                 enumerate(zip(actual, names)) if x != y))
            selected = [name for name in names if b'Mark' in name]
            header, result = directory(a, 'outer', order, 'Mark', 127, 137)
            assert header == (len(selected), total, 127)
            assert list(map(basename, result)) == selected[127:264]

    for order, expected in (('status', [b'folder', b'pipe', b'link', b'empty', b'body']),
                            ('-status', [b'folder', b'body', b'empty', b'link', b'pipe'])):
        _, result = directory(a, 'states', order)
        assert list(map(basename, result)) == expected
    assert directory(a, 'outer', query='outer') == ((0, total, 0), [])
    assert directory(a, 'outer/zzzz', '-sources') == ((0, 0, 0), [])
    assert directory(a, 'outer', limit=0) == ((total, total, 0), [])
    header, result = directory(a, 'outer', '-size', '%\n\t', 18446744073709551615, 2)
    assert header == (1, total, 0) and basename(result[0]) == b'single%\n\t'
    header, result = directory(a, 'outer', '', '', total, 117)
    assert header == (total, total, (total - 1) // 117 * 117)
    assert result == observed[header[2]:]
    # The unfiltered name fast path must work in both directions with no directories.
    _, direct = directory(b, '', '-name', limit=1000)
    assert list(map(basename, direct)) == sorted(os.listdir(b'B-unplugged'), reverse=True)
    for folder, order in (('outer/../outer', 'name'), ('outer/0001 Mark', 'name'),
                          ('outer', 'bad'), ('outer', '-'), ('outer', '--name')):
        run('directory', 'p', a, folder, order, '', '0', '50', expected=1)
    def pending(folder, order='name', query=''):
        header, *items = rows('directory', 'p', a, folder, order, query, '0', '2000', '--eligible')
        assert int(header[1]) == len(items)
        return list(map(basename, items))

    assert pending('states') == [b'folder', b'body', b'empty']
    assert pending('states', '-size', 'emp') == [b'empty']
    assert b'zzzz' not in pending('outer')
    assert b'0001 Mark' not in pending('outer')
    run('add', 'p', a, 'states/folder', 'planned-dir', 'states/body', 'planned-body')
    assert pending('states', 'plan') == [b'empty']
    assert b'states' in pending('')
    run('reject', 'p', a, 'states/empty', 'on')
    assert b'states' not in pending('')
    run('reject', 'p', a, 'states/empty', 'off')
    assert b'states' in pending('')
    print('Offline full-directory sort, folder-first stable ties, pagination and literal filters passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    for folder in ('src/photos/empty', 'src/unused', 'src/reject', 'out', 'other'):
        Path(folder).mkdir(parents=True)
    Path('src/photos/kept').write_bytes(b'copy')
    Path('src/photos/alias').write_bytes(b'copy')
    Path('src/photos/zero').touch()
    Path('src/orphan').touch()
    Path('src/remaining').write_bytes(b'new')
    Path('src/reject/skip').write_bytes(b'skip')
    run('init', 'p', 'Unsecured view')
    a = scan('p', 'src')
    run('add', 'p', a, 'photos/zero', 'zero', 'photos/kept', 'main', 'photos/empty', 'folder')
    run('reject', 'p', a, 'reject', 'on')

    def unsecured(folder='', *target):
        header, *items = rows('directory', 'p', a, folder, 'name', '', '0', '200',
                              '--unsecured', *target)
        assert header[4] == 'unsecured' and int(header[1]) == len(items)
        return header[5:], set(map(basename, items))

    all_rows = {b'photos', b'unused', b'orphan', b'remaining'}
    children = {b'empty', b'kept', b'alias', b'zero'}
    assert unsecured() == (['not-checked', '0', '0', 'none'], all_rows)
    assert unsecured('photos')[1] == children
    run('approve', 'p')
    assert unsecured('photos', 'out')[1] == children
    first_copy('p', 'out')
    Path('src').rename('offline')
    assert unsecured()[1] == all_rows
    for target in ('missing', 'other', 'out/.ccurate/archive.ccr'):
        assert unsecured('', target) == (['unavailable', '0', '0', 'none'], all_rows)
    proof, visible = unsecured('', 'out')
    assert visible == all_rows - {b'photos'}, (proof, visible)
    assert proof[:3] == ['checked', '4', '0'] and len(proof[3]) == 64
    selection = ('directory', a, '', '', 'unsecured', 'out', proof[3])
    selected = rows('scope', 'p', '--mark', *selection)
    assert {basename(x) for x in selected} == visible
    preview = rows('report', 'p', 'preview', '--matches', *selection)
    assert {basename(x) for x in preview if x[0] == 'example'} == visible
    Path('out/main').write_bytes(b'FAKE')
    assert unsecured('', 'out')[1] == all_rows
    assert unsecured('photos', 'out')[1] == {b'kept', b'alias'}
    for verb in [('scope', 'p', '--mark'), ('report', 'p', 'jsonl', '--matches'),
                 ('impact-results', 'p', '--from', 'new')]:
        run(*verb, *selection, expected=1)
    Path('out/folder').rmdir()
    Path('out/zero').write_bytes(b'nonempty')
    assert unsecured('photos', 'out')[1] == children
    assert unsecured('', 'other')[1] == all_rows
    print('Unsecured filter, planned aliases, empty items, missing evidence and changed outputs passed')
