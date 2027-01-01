"""Literal and compound global searches use the full offline project."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import unquote_to_bytes

exe = Path(sys.argv[1]).resolve()


def run(*args, expected=0):
    proc = subprocess.run([exe, *args], text=True, capture_output=True, timeout=60)
    assert proc.returncode == expected, (args, proc)
    return proc.stdout.rstrip('\n')


def search(query, offset=0, limit=5000):
    return [r.split('\t') for r in run('search', 'p', query, str(offset), str(limit)).splitlines()]


def report(query):
    return [json.loads(r) for r in run('report', 'p', 'jsonl', '--search', query).splitlines()]


def ordered(op, args, order, count, offset=0, limit=5000, scope=(), partial=False):
    pos = (str(offset), str(limit))
    tail = (*pos, '--order', order, *scope) if op == 'groups' else (order, *pos)
    head, *rows = [r.split('\t') for r in run(op, 'p', *args, *tail).splitlines()]
    if offset >= count and limit:
        offset = (count - 1) // limit * limit if count else 0
    expected = ['page', str(count), str(count), str(offset)]
    if partial:
        expected.append('partial-coverage')
    assert head == expected, (op, args, head, expected)
    assert len(rows) == max(0, min(limit, count - offset))
    assert all(len(r) == 10 and r[0] == 'match' for r in rows)
    return rows


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('a', 'b', 'a/Summer trip'):
        Path(folder).mkdir()
    first = 'Summer trip/Baltic.RAW'
    Path('a', first).write_bytes(b'x' * 1024)
    t = datetime(2012, 2, 29, 23, 59, 59, tzinfo=timezone.utc).timestamp()
    os.utime(Path('a', first), (t, t))
    Path('a/Summer trip/shared.cr2').write_bytes(b'shared')
    Path('a/twin').write_bytes(b'shared')
    Path('b/other').write_bytes(b'shared')
    Path('a/? file').touch()
    Path('b/empty').touch()
    Path('b/quote"and\\slash%').write_bytes(b'q')
    Path('b/link').symlink_to('other')
    if sys.platform.startswith('linux'):
        with open(b'b/invalid\xff', 'wb') as out:
            out.write(b'raw')
    for i in range(4100):
        Path(f'a/file{i:04}.bin').write_bytes(i.to_bytes(4, 'little'))
    for i in (0, 4095, 4096, 4099):
        Path(f'b/mirror{i:04}.dat').write_bytes(i.to_bytes(4, 'little'))
    run('init', 'p', 'Search project')
    a = run('scan', 'p', 'a.cci', 'a', 'Drive A', '')
    b = run('scan', 'p', 'b.cci', 'b', 'Drive B', '')
    run('add', 'p', b, 'other', 'deduplicated')
    run('review', 'p', a, first, 'on')
    run('reject', 'p', a, 'twin', 'on')
    before = Path('p').read_bytes()
    Path('a').rename('offline')
    Path('b').rename('offline-b')
    # Apply an entire offline search, including matches beyond the first page.
    Path('clone').write_bytes(before)
    expression = '? plan:out ext:bin,dat'
    assert run('impact-results', 'clone', expression, 'Found').splitlines()[0].split()[1:4] == [
        '4100', '16400', '4']
    assert Path('clone').read_bytes() == before
    run('add-results', 'clone', expression, 'Found')
    assert run('search', 'clone', expression, '0', '1') == ''
    run('undo', 'clone')
    assert run('search', 'clone', expression, '0', '1')
    run('impact-results', 'clone', '? kind:dir', 'Found', expected=1)
    run('add-results', 'clone', expression, '../outside', expected=1)
    # The UI never needs an unbounded table of names. A frozen large
    # selection runs the same predicate again against the unchanged plan.
    marks = run('scope', 'p', '--mark', 'search', expression).splitlines()
    assert len(marks) == 513 and marks[-1] == 'whole'
    # Omit exact, source-qualified paths across every page. An identically
    # hashed occurrence on the other source remains independently addressable.
    omit = ('--except', '3', f'{a}:file0001.bin', f'{a}:file4099.bin', f'{b}:mirror4096.dat')
    selected = (*omit, 'search', expression)
    manual = ('--matches', str(len(selected)), *selected)
    counts = run('scope', 'p', '--analysis', 'quality', '--checks', 'dates', *manual).split('\t')
    assert counts[:4] == ['manual', '4101', '16404', '0'], counts
    again = run('scope', 'p', '--analysis', 'quality', '--checks', 'dates',
                *manual, a, 'file0020.bin', *manual).split('\t')
    assert again[:6] == counts[:6] and again[6] != counts[6]
    assert run('scope', 'p', '--analysis', 'quality', '--kind', 'pdf', *manual).split()[1] == '0'
    assert run('scope', 'p', '--analysis', 'similarity', *manual).split()[1] == '4101'
    assert run('impact-results', 'p', '--from', 'Found', *selected).splitlines()[0].split()[1:4] == [
        '4099', '16396', '2']
    export = [json.loads(r) for r in run('report', 'p', 'jsonl', '--matches', *selected).splitlines()]
    assert export[-1]['files'] == 4101 and export[-1]['groups'] == 4099
    assert export[-1]['bytes'] == 16396 and export[-1]['logical_bytes'] == 16404
    directory = ('--except', '1', f'{a}:file4099.bin', 'directory', a, '', 'file409', 'all')
    assert len(run('scope', 'p', '--mark', *directory).splitlines()) == 9
    assert run('scope', 'p', '--analysis', 'quality', '--matches', str(len(directory)),
               *directory).split()[1] == '9'
    assert json.loads(run('report', 'p', 'jsonl', '--matches', *directory).splitlines()[-1])['files'] == 9
    for invalid in [('--except', '1', f'{a}:twin'), ('--except', '2', omit[2], omit[2]),
                    ('--except', '1', f'{a}:lost'), ('--except', '9', omit[2])]:
        run('add-results', 'p', '--from', 'Invalid', *invalid, 'search', expression, expected=1)
    run('scope', 'p', '--analysis', 'quality', '--matches', '8', 'search', expression, expected=1)
    Path('bulk').write_bytes(before)
    run('review', 'bulk', '--matches', 'on', *selected)
    only = '? status:reviewed ext:bin,dat'
    assert len(run('search', 'bulk', only, '0', '5000').splitlines()) == 4101
    assert len(run('search', 'bulk', '? status:unreviewed ext:bin,dat', '0', '10').splitlines()) == 3
    flagged = Path('bulk').read_bytes()
    run('review', 'bulk', '--matches', 'off', '--except', '1', f'{a}:twin',
        'search', only, expected=1)
    assert Path('bulk').read_bytes() == flagged
    run('review', 'bulk', '--matches', 'off', 'search', only)
    assert run('search', 'bulk', only, '0', '1') == ''
    assert first in run('search', 'bulk', '? status:reviewed', '0', '1')
    run('verify', 'bulk')
    run('add-results', 'clone', '--from', 'Reviewed', *selected)
    assert 'file0001.bin' in run('search', 'clone', expression, '0', '10')
    run('undo', 'clone')
    assert run('scope', 'p', '--mark', 'directory', a, '', 'file409', 'all').splitlines() == [
        f'mark\t{a}\tfile409{i}.bin' for i in range(10)]
    assert run('scope', 'p', '--mark', 'directory', b, '', 'other', 'eligible') == ''
    pair = run('scope', 'p', '--mark', 'pair', b, a).splitlines()
    assert len(pair) == 5 and all(v.startswith(f'mark\t{b}\t') for v in pair)
    skip = ('--except', '1', f'{b}:mirror4095.dat', 'pair', b, a)
    assert len(run('scope', 'p', '--mark', *skip).splitlines()) == 4
    assert run('scope', 'p', '--analysis', 'quality', '--matches', str(len(skip)), *skip).split()[1] == '4'
    assert pair == run('scope', 'p', '--mark', 'groups', 'sources', '2', b, a).splitlines()
    assert run('impact-results', 'p', '--from', 'Found', 'pair', b, a).splitlines()[0].split()[1:4] == [
        '4', '16', '1']
    assert run('impact-results', 'p', '--from', '', 'directory', a, '', 'file', 'eligible'
               ).splitlines()[0].split()[1:4] == ['4101', '16400', '0']
    assert run('impact-results', 'p', '--from', 'Found', 'search', expression).splitlines()[0].split()[1:4] == [
        '4100', '16400', '4']
    assert Path('p').read_bytes() == before
    run('add-results', 'clone', '--from', 'Folder', 'directory', a, '', 'file409', 'all')
    plan = run('plan', 'clone')
    assert 'Folder/file4090.bin' in plan and 'Folder/file4099.bin' in plan and 'file4089' not in plan
    run('undo', 'clone')
    run('add-results', 'clone', '--from', 'Folder', 'pair', a, a, expected=1)
    run('add-results', 'clone', '--from', 'Folder', 'directory', a, '', '', 'bad', expected=1)
    run('report', 'p', 'jsonl', '--mixed', a, 'twin', a, 'twin', expected=1)
    mixed = run('report', 'p', 'jsonl', '--mixed', a, 'twin', b, 'other')
    totals = json.loads(mixed.splitlines()[-1])
    assert totals['files'] == 2 and totals['logical_bytes'] == 12 and totals['groups'] == 1
    assert search('summer TRIP/baltic') == [['match', a, first, '1024']]
    assert search('?? file') == [['match', a, '? file', '0']]
    assert search('? name:summer kind:file') == []
    query = '? source:"Drive A" path:"summer trip/" ext:raw,cr2 size:1KiB.. year:2008..2015 sources:1 plan:out'
    assert search(query)[0][1:9] == [a, first, '1024', '1', '1', '0', '1', 'file']
    assert search('? status:reviewed date:2012-02-29')[0][2] == first
    assert not search('? status:reviewed date:2012-03-01..')
    assert search('? source:' + a + ' kind:dir')[0][2] == 'Summer trip'
    assert search('? kind:link')[0][2] == 'link'
    assert not search('? status:unverified')
    assert len(search('? status:empty plan:out')) == 2
    assert len(search('? plan:in paths:3 sources:2 status:verified')) == 3
    assert len(search('? distinct:yes paths:3')) == 1
    assert search('? distinct:yes name:other')[0][1:3] == [b, 'other']
    assert search('? distinct:yes status:empty') == []
    assert len(ordered('search', ['? distinct:yes sources:2'], 'name', 5)) == 5
    assert search('? distinct:yes sources:2', 2, 1) == search('? distinct:yes sources:2')[2:3]
    assert report('? distinct:yes paths:3')[-1]['logical_bytes'] == 6
    assert search('? status:rejected')[0][2:7] == ['twin', '6', '3', '2', '1']
    assert search(r'? name:quote\"and\\slash%')[0][2] == 'quote"and\\slash%25'
    if sys.platform.startswith('linux'):
        assert search(r'? name:\xFF')[0][2] == 'invalid%FF'
    broad = f'? source:{a} ext:bin sources:2 paths:2'
    assert [r[2] for r in search(broad)] == [
        'file0000.bin', 'file4095.bin', 'file4096.bin', 'file4099.bin']
    assert search(broad, 2, 1) == search(broad)[2:3]
    assert len(search('? ext:bin sources:1')) == 4096
    result = report(f'? source:{a} ext:bin sources:1')
    assert len(result) == 4099 and result[-1]['files'] == 4096
    assert result[-1]['groups'] == 4096 and result[-1]['bytes'] == 16384
    assert b not in str(result)
    total = report('? plan:in')[-1]
    assert total['groups'] == 1 and total['bytes'] == 6 and total['logical_bytes'] == 18
    assert report('summer trip/')[-1]['groups'] == 2
    assert report('? name:absent')[-1]['groups'] == 0
    for bad in ('', 'name:', 'nonexistent:x', 'name:"bad quote', 'name:a name:b',
                r'name:\x00', r'name:\xG1', 'size:..', 'size:2..1', 'size:18446744073709551616',
                'size:99999PiB', 'size:9g', 'plan:maybe', 'kind:thing', 'source:missing',
                'status:none', 'year:2001-02-29', 'date:2014-13-40', 'paths:-1'):
        run('search', 'p', '? ' + bad, '0', '100', expected=1)
    # The 4,096th probe switches to maps. The two paths past the
    # boundary have to outrank earlier unique rows on the first page.
    for order in ('-sources', '-paths'):
        assert ordered('search', ('? ext:bin',), order, 4100, 0, 4) == search(broad)
    assert ordered('search', ('? plan:in',), 'natural', 3) == search('? plan:in')
    assert ordered('search', ('? plan:out name:absent',), 'size', 0, 200) == []
    assert ordered('search', ('file',), '-size', 4101, 20000, 0) == []
    # Few results out of many digest groups exercise sparse metadata lookup.
    assert ordered('pair', (a, b), 'name', 5) == sorted(
        ordered('pair', (a, b), 'natural', 5), key=lambda r: r[2])
    for key in ('unknown', '-', '--size'):
        run('content', 'p', key, '0', '100', expected=1)
    assert before == Path('p').read_bytes()
    Path('b.cci').rename('missing')
    scoped = f'? source:{a} ext:raw'
    assert search(scoped)[0][-1] == 'partial-coverage'
    assert ordered('search', [scoped], 'name', 1, partial=True)[0][2] == first
    assert ordered('search', ['Baltic'], 'name', 1, partial=True)[0][2] == first
    run('search', 'p', '? paths:1', 'name', '0', '10', expected=1)
    run('search', 'p', '? source:' + b, '0', '10', expected=1)
    run('search', 'p', '? sources:1', '0', '20', expected=1)
    run('report', 'p', 'jsonl', '--search', query, expected=1)
    os.chdir('/')
print('Compound offline search, project counts, full-result export and literal bytes passed')

with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Offline pagination')
    labels = {}
    for folder, label, numbers in [
            ('a', 'Zebra', range(123)),
            ('b', 'Alfa', [*range(70), *range(123, 153)]),
            ('c', 'Middle', [*range(9), 153])]:
        Path(folder).mkdir()
        for i in numbers:
            path = Path(folder, f'{(i * 13) % 211:03}-item')
            path.write_bytes(i.to_bytes(4, 'little') + b'.' * (i % 5))
            ts = 1000000000 - i % 23
            os.utime(path, (ts, ts))
        if folder == 'a':
            for alias in ('%item', 'ź-item', '\titem', 'A-item'):
                Path(folder, alias).write_bytes(bytes(4))
            Path('a/item').touch()
            Path('a/item-dir').mkdir()
            Path('a/item-link').symlink_to('item')
            if sys.platform.startswith('linux'):
                with open(b'a/item-\xff', 'wb') as out:
                    out.write(bytes(4))
        uuid = run('scan', 'p', folder + '.cci', folder, label, '')
        labels[uuid] = label
        Path(folder).rename(folder + '-offline')
        if folder == 'a':
            all_a = ordered('content', (), 'natural', 123)
            assert ordered('content', (), '-natural', 123, 999, 10) == all_a[::-1][120:]
            assert ordered('content', (), '-source', 123, 120, 10) == all_a[120:]
    a, b, c = labels
    run('add', 'p', b, '000-item', 'shared')
    run('add', 'p', a, f'{(120 * 13) % 211:03}-item', 'unique')
    before = Path('p').read_bytes()

    def status(row):
        return {'dir': 5, 'link': 2, 'special': 1}.get(
            row[8], 0 if row[7] == '0' else 4 if int(row[3]) else 3)

    keys = {'source': lambda row: labels[row[1]], 'status': status,
            'name': lambda row: unquote_to_bytes(row[2]),
            'size': lambda row: int(row[3]), 'paths': lambda row: int(row[4]),
            'sources': lambda row: int(row[5]), 'plan': lambda row: int(row[6]),
            'mtime': lambda row: int(row[9])}
    query = '? path:item'
    paths = search(query)
    content = ordered('content', (), 'natural', 154)
    assert [row[:7] for row in content] == [
        line.split('\t') for line in run('content', 'p', '0', '500').splitlines()]
    assert ordered('search', ('item',), 'natural', len(paths)) == paths
    for op, args, oracle in [('search', (query,), paths), ('content', (), content)]:
        for column, key in keys.items():
            for reverse in (False, True):
                order = ('-' if reverse else '') + column
                expected = sorted(oracle, key=key, reverse=reverse)
                rows = ordered(op, args, order, len(oracle))
                assert rows == expected, (op, args, order)
                if reverse:
                    assert ordered(op, args, order, len(oracle), 97, 17) == expected[97:114]
        assert ordered(op, args, '-natural', len(oracle)) == oracle[::-1]

    pair = [r for r in content if r[5] != '1']
    assert ordered('pair', (a, b), '-paths', 70, 0, 29) == sorted(
        pair, key=keys['paths'], reverse=True)[:29]
    reverse_pair = ordered('pair', (b, a), '-sources', 70, 0, 9)
    assert all(r[1] == b and r[5] == '3' for r in reverse_pair)
    single = [r for r in content if r[1] == a and r[5:7] == ['1', '0']]
    assert ordered('single', (a,), 'mtime', 52) == sorted(single, key=keys['mtime'])
    same = ordered('groups', ('only', ','.join((a, b))), '-size', 61)
    assert same == sorted([r for r in pair if r[5] == '2'], key=keys['size'], reverse=True)
    scoped = ordered('groups', ('sources', '2'), '-paths', 70, scope=(a, b))
    assert all(r[5] == '2' for r in scoped)
    assert int(scoped[0][4]) == max(map(keys['paths'], pair)) - 1
    assert before == Path('p').read_bytes()

    Path('c.cci').rename('missing')
    available = [record for record in paths if record[1] != c]
    partial_rows = ordered('search', (query,), 'natural', len(available), partial=True)
    assert [r[:4] for r in partial_rows] == [r[:4] for r in available]
    assert ordered('pair', (a, b), '-paths', 70, partial=True) == scoped
    assert ordered('groups', ('sources', '2'), '-paths', 70, scope=(a, b)) == scoped
    for op, args in [('pair', (a, c)), ('pair', (a, a)), ('single', (a,)),
                     ('content', ())]:
        run(op, 'p', *args, 'natural', '0', '10', expected=1)
    os.chdir('/')
with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'No digest groups')
    assert ordered('content', (), 'natural', 0) == []
    assert ordered('search', ('item',), '-name', 0) == []
    Path('a').mkdir()
    one = run('scan', 'p', 'a.cci', 'a', 'One', '')
    assert ordered('content', (), '-natural', 0, 100) == []
    assert ordered('search', ('item',), '-plan', 0, 100) == []
    Path('b').mkdir()
    for folder in ('a', 'b'):
        Path(folder, 'item').touch()
    run('refresh', 'p', one)
    two = run('scan', 'p', 'b.cci', 'b', 'Two', '')
    run('add', 'p', two, 'item', 'empty')
    assert ordered('pair', (one, two), '-sources', 0) == []
    assert ordered('content', (), '-size', 0) == []
    assert ordered('groups', ('paths', '1'), 'mtime', 0) == []
    empty = ordered('search', ('item',), '-plan', 2)
    assert [r[1:7] for r in empty] == [[two, 'item', '0', '1', '1', '1'],
                                       [one, 'item', '0', '1', '1', '0']]
    assert ordered('search', ('? status:empty plan:out',), 'name', 1) == empty[1:]
    os.chdir('/')
# Catalog order groups siblings, so e.g. "p!" and "p0" precede "p/a"
# but compare on opposite sides of it. Equal names from different sources
# must retain digest order in content views, project order in path views.
with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Full paths')
    for src in ('first', 'second', 'third'):
        folders = ('p', 'p/a', 'p/a/leaf', 'p!', 'p0', 'z')
        for folder in folders:
            Path(src, folder).mkdir(parents=True, exist_ok=True)
            for name in ('prefix', 'prefix!', 'prefix0', 'prefix\t', 'prefix%', 'prefixé'):
                Path(src, folder, name).write_bytes((src + folder + name).encode())
        for name in ('p!!', 'p-', 'p1', 'z!', 'zz'):
            Path(src, name).write_bytes((src + name).encode())
        # Exercise run-vector growth, including a non-power-of-two tail.
        for i in range(139):
            for suffix in ('', '!'):
                name = f'branch{i:03}{suffix}'
                Path(src, name).mkdir()
                Path(src, name, 'end').write_bytes((src + name).encode())
        run('scan', 'p', src + '.cci', src, src, '')
    query = '? kind:file'
    paths = search(query)
    content = ordered('content', (), 'natural', len(paths))
    for op, args, oracle in [('search', (query,), paths), ('content', (), content)]:
        for reverse in (False, True):
            order = '-name' if reverse else 'name'
            expected = sorted(oracle, key=lambda row: unquote_to_bytes(row[2]), reverse=reverse)
            assert ordered(op, args, order, len(oracle)) == expected
            assert ordered(op, args, order, len(oracle), 97, 17) == expected[97:114]
    os.chdir('/')
print('Stable complete orders, exact pagination, aliases, byte paths and scoped groups passed')
