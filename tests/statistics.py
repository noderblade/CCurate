"""Independent path, digest, placement and evidence checks for Statistics."""
import fcntl
import hashlib
import os
from pathlib import Path
import sys
import tempfile
from urllib.parse import unquote_to_bytes

from system import first_copy, run, scan


def stats(*args, expected=0):
    text = run('scope', 'p', '--statistics', *args, expected=expected)
    return [[os.fsdecode(unquote_to_bytes(field)) for field in line.split('\t')]
            for line in text.splitlines()]


def measure(*subject, bucket='summary', offset=0):
    rows = stats(bucket, str(offset), *subject)
    assert rows[-1][0] == 'complete', rows
    items = [(r[1], r[2], int(r[3])) for r in rows if r[0] == 'item']
    metrics = {r[1]: (int(r[2]), int(r[3])) for r in rows if r[0] == 'metric'}
    count = 0 if bucket == 'summary' else metrics[bucket][0]
    assert [len(items), count] == list(map(int, rows[-1][2:]))
    assert len(items) == min(100, max(0, count - offset)), (subject, bucket, items)
    return metrics, items


def verify_buckets(*subject):
    totals, _ = measure(*subject)
    for name, (count, size) in totals.items():
        values = []
        for offset in range(0, count + 1, 100):
            row, entries = measure(*subject, bucket=name, offset=offset)
            assert row == totals
            values += entries
        assert len(values) == len(set(values)) == count, (name, values)
        assert sum(entry[2] for entry in values) == size, (name, size, values)
    return totals


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Catalog evidence')
    for folder in ('a/tree/deeper', 'b', 'c', 'out'):
        Path(folder).mkdir(parents=True)
    for name, body in [('a/tree/file', b'test'), ('a/tree/deeper/alias', b'test'),
                       ('a/tree/empty', b''), ('a/tree/unique', b'other'),
                       ('a/tree%:\n', b'different'), ('b/copy', b'test'),
                       ('b/marker', b''), ('c/late', b'123456')]:
        Path(name).write_bytes(body)
    a, b = scan('p', 'a'), scan('p', 'b')
    with Path('c/late').open('rb') as locked:
        fcntl.flock(locked, fcntl.LOCK_EX)
        c = scan('p', 'c')

    run('add', 'p', a, 'tree/file', 'photos/master', 'tree/empty', 'photos/empty')
    run('reject', 'p', a, 'tree/deeper', 'on')
    run('approve', 'p')
    first_copy('p', 'out')
    Path('b').rename('offline')
    old = {file: Path(file).read_bytes() for file in
           ['a.ccs', 'b.ccs', 'c.ccs', 'p', 'out/.ccurate/archive.ccr']}
    whole = verify_buckets('project')
    assert whole['logical'] == (8, 32), whole
    assert whole['shared'] == (1, 4)
    assert whole['exclusive'] == (2, 14)
    assert whole['elsewhere'] == (3, 12)
    assert whole['planned'] == (1, 4)
    assert whole['repeats'] == (2, 8)
    assert whole['empty'] == (2, 0)
    assert whole['pending'] == (1, 6)
    assert f'shared\t{c}\t0\t0\t6' in run('compare', 'p', '--explorer').splitlines()
    assert f'shared\t{a}\t1\t4\t0' in run('compare', 'p', '--explorer').splitlines()
    assert verify_buckets('sources', a, c)['shared'] == (0, 0)
    assert verify_buckets('source', a)['shared'] == (1, 4)
    contribution = verify_buckets('contribution', a, b, c)
    assert contribution['exclusive'] == (2, 14)
    assert contribution['logical'] == (5, 22)
    assert contribution['repeats'] == (1, 4)
    assert contribution['shared'] == contribution['second'] == (1, 4)
    assert contribution['elsewhere'] == contribution['new-paths'] == (2, 8)
    assert contribution['new-names'] == (2, 8)
    assert verify_buckets('contribution', a, c)['new-names'] == (0, 0)
    assert verify_buckets('contribution', c, a)['pending'] == (1, 6)
    assert verify_buckets('contribution', b, a)['new-names'] == (1, 4)
    stats('summary', '0', 'contribution', a, a, expected=1)
    page = verify_buckets('folder', a, 'tree', '', 'all')
    assert page['logical'] == (4, 13)
    assert page['elsewhere'] == page['placed'] == (2, 8)
    assert page['eligible'] == (3, 9)
    eligible = verify_buckets('folder', a, 'tree', '', 'eligible')
    assert eligible['logical'] == (3, 9)
    assert eligible['placed'] == eligible['elsewhere'] == (1, 4)
    assert measure('folder', a, '', 'tree%', 'all', bucket='logical')[1] == [
        (a, 'tree%:\n', 9)]
    union = verify_buckets('selection', a, 'tree/deeper', b, 'copy', a, 'tree', a, 'tree/file')
    assert union['distinct'] == (2, 9)
    assert union['logical'] == (5, 17)
    assert union['repeats'] == (2, 8)
    all_but_one = ('matches', '--except', '1', f'{a}:tree/file', 'directory', a, 'tree', '', 'all')
    assert verify_buckets(*all_but_one)['logical'] == (3, 9)
    assert verify_buckets('matches', '--except', '1', f'{a}:tree/file',
                          'search', '? size:4')['logical'] == (2, 8)
    assert verify_buckets('search', '? distinct:yes')['logical'] == whole['distinct']
    assert verify_buckets('search', '? status:unverified')['logical'] == (1, 6)
    assert verify_buckets('pair', a, b)['shared'] == (1, 4)
    assert verify_buckets('single', a)['exclusive'] == (2, 14)
    assert verify_buckets('groups', 'sources', '2', b, a)['distinct'] == (1, 4)
    assert verify_buckets('plan', 'photos')['logical'] == (2, 4)
    assert verify_buckets('chart', '-', 'photos', 'extension', 'all', 'No extension',
                          'plan')['logical'] == (2, 4)
    assert verify_buckets('chart', a, 'tree', 'source', 'eligible', a,
                          'source')['logical'] == eligible['logical']
    assert verify_buckets('chart', '-', '', 'source', 'all', b,
                          'compared', 'pair', b, a)['logical'] == (1, 4)
    assert verify_buckets('chart', '-', '', 'source', 'all', a,
                          'selection', a, 'tree', b, 'copy')['logical'] == page['logical']

    entries = stats('summary', '0', 'entry', a, 'tree/file')
    assert entries[0][4:8] == ['1', '3', '2', '1']
    assert entries[0][9] == hashlib.sha512(b'test').hexdigest()
    assert sum(r[0] == 'match' for r in entries) == 3
    assert any(r[:4] == ['observed', b, '0', 'offline'] for r in entries)
    assert any(r[:2] == ['availability', 'openable'] for r in entries)
    live, = stats('verify', a, 'tree/file')
    assert live[:3] == ['verified', a, 'tree/file'] and live[4] == entries[0][9]
    stats('verify', b, 'copy', expected=1)
    stats('verify', c, 'late', expected=1)
    with Path('a/tree/file').open('rb') as locked:
        fcntl.flock(locked, fcntl.LOCK_EX)
        stats('verify', a, 'tree/file', expected=1)
    Path('a/tree/file').write_bytes(b'else')
    stats('verify', a, 'tree/file', expected=1)
    assert stats('summary', '0', 'entry', a, 'tree/file')[0] == entries[0]
    record, summary = stats('ledger', b, 'copy', 'out')
    assert record[:3] == ['placement', 'recorded', 'photos/master']
    assert record[6:] == [a, 'a', 'tree/file']
    assert summary[2:6] == ['connected', '1', '4', '0'] and summary[-1] == '0'
    assert stats('ledger', b, 'marker', 'out')[-1][3] == '0'
    assert int(stats('audit-file', b, 'copy', 'out')[-1][-1]) > 0
    assert int(stats('audit-file', a, 'tree/empty', 'out')[-1][-1]) > 0
    detached = 'out/.ccurate/archive.ccr'
    assert stats('archive', detached, '0')[-1][2:5] == ['detached', '2', '4']
    assert len(stats('archive', detached, '2')) == 1
    stats('audit-file', a, 'tree/file', detached, expected=1)
    Path('out/photos/master').write_bytes(b'lost')
    stats('audit-file', a, 'tree/file', 'out', expected=1)
    assert stats('ledger', a, 'tree/file', 'out')[-1][-1] == '0'
    assert old == {file: Path(file).read_bytes() for file in old}
    Path('b.ccs').rename('absent')
    assert stats('summary', '0', 'project')[-1][1] == 'partial'
    assert stats('exclusive', '0', 'project')[-1][1] == 'partial'
    assert stats('summary', '0', 'entry', a, 'tree/file')[-1][1] == 'partial'
    stats('summary', '0', 'source', b, expected=1)

with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Repeated empty marker')
    Path('a').mkdir()
    Path('a/marker').touch()
    Path('out').mkdir()
    uid = scan('p', 'a')
    names = [f'marker-{i:03d}' for i in range(103)]
    run('add', 'p', uid, *(v for name in names for v in ('marker', name)))
    run('approve', 'p')
    first_copy('p', 'out')
    first = stats('ledger', uid, 'marker', 'out', '--bound')
    last = stats('ledger', uid, 'marker', 'out', '100', '--bound')
    assert first[-1] == last[-1] and first[-1][3] == '103'
    assert len(first) == 101 and len(last) == 4
    assert sorted(row[2] for row in first[:-1] + last[:-1]) == names
    assert stats('ledger', uid, 'marker', 'out', '103') == [first[-1]]
    stats('ledger', uid, 'marker', 'out', '-1', '--bound', expected=1)
    stats('audit-file', uid, 'marker', 'out', '100', expected=1)

with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Wide search')
    ids = []
    for name in ('one', 'two'):
        Path(name, 'set').mkdir(parents=True)
        for i in range(4100):
            Path(name, 'set', f'{i:05d}.bin').write_bytes(i.to_bytes(4, 'big'))
        ids.append(scan('p', name))
    a, b = ids
    run('add', 'p', a, 'set/00009.bin', 'one')
    scoped = run('usage-groups', 'p', '--scope', '-', '', 'copies', '0', '10', 'all', '',
                 'sources', a, b).splitlines()
    assert scoped[0] == 'totals\t32800\t8200\t16400\t1\t0\t16400\t16396\t0'
    assert scoped[1].startswith('bucket\t2 sources\t32800\t8200\t16400\t')
    for subject in [('search', '? ext:bin'), ('matches', 'search', '? ext:bin'),
                    ('selection', a, 'set', b, 'set'), ('project',)]:
        summary, _ = measure(*subject)
        assert summary['logical'] == summary['elsewhere'] == (8200, 32800)
        assert summary['shared'] == summary['repeats'] == (4100, 16400)
        assert summary['planned'] == (1, 4)
        assert summary['placed'] == (2, 8)
        for name in ('shared', 'repeats'):
            result, hits = measure(*subject, bucket=name, offset=4098)
            assert result == summary, (subject, summary, result)
            assert len(hits) == 2

with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Alias sets')
    for folder in ('a', 'b', 'c'):
        Path(folder).mkdir()
    for path in ('a/repeated', 'a/one/repeated', 'a/two/same', 'a/same-path',
                 'b/same-path', 'b/three/same', 'c/four/another'):
        Path(path).parent.mkdir(exist_ok=True)
        Path(path).write_bytes(b'data')
    a, b, c = (scan('p', name) for name in ('a', 'b', 'c'))
    delta = verify_buckets('contribution', a, b, c)
    assert delta['second'] == (0, 0)
    assert delta['elsewhere'] == (4, 16)
    assert delta['new-paths'] == (3, 12)
    assert delta['new-names'] == (1, 4)
    assert verify_buckets('contribution', a, b)['second'] == (1, 4)
    assert verify_buckets('contribution', a, c)['new-names'] == (3, 12)

print('Scoped statistics, overlapping marks, contribution pages, file and archive evidence passed.')


def contributor_report(format_name, *scope):
    import csv
    import html
    import io
    import json
    import re

    text = run('report', 'p', format_name, '--usage-scope',
               '-', '', 'folder', 'distinct', 'all', '', *scope)
    if format_name == 'jsonl':
        report = [json.loads(line) for line in text.splitlines()]
        for row in report:
            if row['type'] == 'selection':
                row['path'] = row['path'].encode('latin1' if row['encoding'] == 'bytes' else 'utf8')
    else:
        if format_name == 'html':
            table = [[html.unescape(field) for field in re.findall(r'<t[dh][^>]*>(.*?)</t[dh]>', tr)]
                     for tr in re.findall(r'<tr>(.*?)</tr>', text)]
            report = [dict(zip(table[0], row)) for row in table[1:]]
        else:
            report = list(csv.DictReader(io.StringIO(text)))
        for row in report:
            row['path'] = re.sub(rb'\\x(..)', lambda m: bytes.fromhex(m[1].decode()),
                                 row['path'].encode())
    assert [r['value'] for r in report if r['type'] == 'scope-argument'] == list(scope[1:])
    return report


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Full contributor sets')
    for folder in ('a/other', 'b', 'c'):
        Path(folder).mkdir(parents=True)
    # APFS rejects invalid UTF-8 before the catalog can observe the name.
    suffix = '磁'.encode() if sys.platform == 'darwin' else b'\xff'
    names = {f'name-{i}'.encode() for i in range(129)} | {b'tab\t%' + suffix + b'<bad>'}
    extra_paths = {b'other/name-1', b'other/known'}
    for name in names | extra_paths | {b'same'}:
        with open(b'a/' + name, 'wb') as file:
            file.write(b'one')
    Path('a/private').write_bytes(b'unrelated')
    Path('b/known').write_bytes(b'one')
    Path('c/same').write_bytes(b'one')
    a, b, c = [scan('p', name) for name in 'abc']
    import json
    for expected_sources, args in (
        (1, ('source', a)), (1, ('folder', a, 'other', '', 'all')),
        (1, ('entry', a, 'same')), (2, ('sources', a, c)),
        (2, ('selection', a, 'same', a, 'private', c, 'same')),
        (2, ('groups', 'sources', '2', a, b)),
        (1, ('matches', 'directory', a, '', 'name', 'all')),
        (1, ('search', '? source:' + b)), (3, ('contribution', a, b, c)),
    ):
        result = run('report', 'p', 'jsonl', '--usage-scope', '-', '', 'folder',
                     'logical', 'all', '', 'matches', 'statistic', 'logical', *args)
        header = json.loads(result.splitlines()[0])
        assert header['sources'] == expected_sources, (args, header)
    subject = ('contribution', a, b, c)
    for metric, expected in [('new-names', names), ('new-paths', names | extra_paths)]:
        scope = ('matches', 'statistic', metric, *subject)
        shown = [entry for offset in (0, 100)
                 for entry in measure(*subject, bucket=metric, offset=offset)[1]]
        oracle = {(a, path, 3) for path in expected}
        assert {(uuid, os.fsencode(path), size) for uuid, path, size in shown} == oracle
        tree = run('usage', 'p', '--tree', '3', 'bytes', 'all', '-', scope[0], '-', '',
                   *scope[1:]).splitlines()[0].split('\t')
        grouped = run('usage-groups', 'p', '--scope', '-', '', 'folder', '0', '10',
                      'all', '', *scope).splitlines()[0].split('\t')
        assert tree[1:4] == grouped[1:4] == [str(3 * len(expected)), str(len(expected)), '3']
        for format_name in ('csv', 'jsonl', 'html'):
            report = contributor_report(format_name, *scope)
            actual = [(r['uuid'], r['path'], int(r['logical_bytes'])) for r in report
                      if r['type'] == 'selection']
            assert len(actual) == len(expected) and set(actual) == oracle
            total = report[-1]
            assert [int(total[k]) for k in ('files', 'logical_bytes', 'groups', 'bytes')] == [
                len(expected), len(expected) * 3, 1, 3]
    Path('b.ccs').rename('missing')
    run('usage', 'p', '--tree', '3', 'bytes', 'all', '-', 'matches', '-', '',
        'statistic', 'new-paths', *subject, expected=1)
    print('Paged contributors, raw paths, one distinct payload and three report formats passed')
