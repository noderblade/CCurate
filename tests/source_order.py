"""Recompute source rounds from catalogs and durable progress without rereading payloads."""
import os
from pathlib import Path
import tempfile

from system import first_copy, rows, run, scan


def order(slots=1, *args):
    report = rows('source-order', 'p', str(slots), *args)
    summary = {r[0]: r[1:] for r in report if r[0] not in ('donor', 'dependency')}
    donors = {r[1]: list(map(int, r[2:])) for r in report if r[0] == 'donor'}
    details = [r[1:] for r in report if r[0] == 'dependency']
    assert len(donors) == 4 and all(len(row) == 10 for row in donors.values()), report
    count, size = map(int, summary['remaining'])
    for index, value in enumerate((count, size)):
        assert sum(int(summary[k][index]) for k in ('available', 'offline', 'unavailable')) == value
        assert sum(row[6 + index] for row in donors.values()) + int(summary['unavailable'][index]) == value
        assert sum(int(summary[k][index]) for k in ('recorded', 'ready', 'remaining')) == int(summary['planned'][index])
    return summary, donors, details


def setup():
    run('init', 'p', 'Source slots')
    for folder in ('A', 'B', 'C', 'D', 'out', 'other'):
        Path(folder).mkdir()
    for path, data in {'A/x': b'1234', 'A/sub/x': b'1234', 'B/y': b'1234', 'B/only': b'abcdefghi',
                       'D/only': b'foo', 'C/unused': b'other', 'C/empty': b''}.items():
        Path(path).parent.mkdir(exist_ok=True)
        Path(path).write_bytes(data)
    a, b, c, d = [scan('p', name) for name in 'ABCD']
    run('add', 'p', a, 'x', 'one%\t')
    run('add', 'p', b, 'only', 'two')
    run('add', 'p', d, 'only', 'three')
    return a, b, c, d


def queue():
    a, b, c, d = setup()
    for name in 'ABCD':
        Path(name).rename(name + '.offline')
    for args in [('0',), ('nan',), ('1', 'out'), ('1', '-', '1'), ('1', '-', '0', '1', 'absent')]:
        run('source-order', 'p', *args, expected=1)
    original = Path('p').read_bytes()
    summary, donors, details = order()
    assert summary['order'] == ['1', '2', '3'] and summary['available'] == ['0', '0']
    assert summary['planned'] == ['3', '16'] and summary['archive'] == ['unknown']
    assert summary['sole'] == ['2', '12'] and summary['replaceable'] == ['1', '4']
    assert donors[b] == [0, 1, 9, 1, 4, 1, 2, 13, 1, 1]
    assert donors[d][-5:] == [2, 1, 3, 2, 1] and donors[c] == [0] * 10
    assert donors[a] == [0, 0, 0, 1, 4, 0, 0, 0, 0, 0]
    assert details == [['one%25%09', '4', a, 'replaceable', a + ',' + b],
                       ['three', '3', d, 'sole', d], ['two', '9', b, 'sole', b]], details
    summary, donors, page = order(2, '-', '1', '1')
    assert summary['order'] == ['2', '1', '3'] and donors[d][-2:] == [1, 2]
    assert page == [details[1]]
    summary, _, page = order(1, '-', '0', '20', b)
    assert page == [details[0], details[2]] and summary['order'] == ['1', '2', '2']
    assert order(1, '-', '0', '0')[2] == [] and original == Path('p').read_bytes()
    run('approve', 'p')
    Path('A.offline').rename('A')
    summary, donors, _ = order()
    assert summary['available'] == ['1', '4'] and donors[a][-5:] == [1, 1, 4, 1, 1]
    Path('A').rename('A.offline')
    Path('B.offline').rename('B')
    first_copy('p', 'out', expected=2)
    ledger = Path('out/.ccurate/archive.ccr')
    original = ledger.read_bytes()
    summary, donors, page = order(1, 'out')
    assert summary['recorded'] == ['2', '13'] and summary['remaining'] == ['1', '3']
    assert len(summary['archive'][0]) == 36 and summary['order'] == ['1', '1', '1']
    assert donors[b] == [1] + [0] * 9 and donors[a] == [0] * 10
    assert donors[d][-5:] == [1, 1, 3, 1, 1] and page == [details[1]]
    assert original == ledger.read_bytes()
    assert order()[0]['remaining'] == ['3', '16']
    run('source-order', 'p', '1', 'other', expected=1)
    # A second project can republish a shared catalog. A private view of
    # reconciled decisions must keep its destination index in the same span.
    run('init', 'outside', 'Other project')
    run('attach', 'outside', 'C.ccs')
    run('exclude', 'outside', c, 'unused')
    assert order(1, 'out') == (summary, donors, page)
    Path('B').rename('B.offline')
    Path('D.offline').rename('D')
    assert order(1, 'out')[0]['available'] == ['1', '3']
    run('execute', 'p', 'out')
    summary, donors, page = order(1, 'out')
    assert summary['order'] == ['1', '0', '0'] and summary['recorded'] == ['3', '16']
    assert not page and all(row[1:] == [0] * 9 for row in donors.values())
    run('verify-migration', 'p', 'out')


def decisions():
    a, b, c, d = setup()
    run('add', 'p', c, 'empty', 'empty')
    run('reject', 'p', b, 'y', 'on')
    run('reject', 'p', a, 'sub', 'on')
    for approved in (False, True):
        if approved:
            run('approve', 'p')
        summary, donors, files = order()
        assert summary['planned'] == ['4', '16'] and summary['sole'] == ['4', '16']
        assert donors[c][1:3] == [1, 0] and donors[a][1:3] == [1, 4]
        assert files[0] == ['empty', '0', c, 'sole', c]
        assert files[1] == ['one%25%09', '4', a, 'sole', a]
        legacy = rows('donors', 'p')
        assert ['sole', '3', '16'] in legacy and ['replaceable', '0', '0'] in legacy
    Path('A/x').write_bytes(b'changed')
    Path('B/new').write_bytes(b'1234')
    run('refresh', 'p', a)
    run('refresh', 'p', b)
    summary, donors, files = order()
    assert summary['unavailable'] == ['1', '4'] and donors[a][1:] == [0] * 9
    assert files[1] == ['one%25%09', '4', a, 'unavailable', '']


def combinations():
    # Force the interned-set table to grow while detail rows retain references.
    # All seven singletons exist, so the first decision is by uncovered bytes.
    run('init', 'p', 'Every supplier subset')
    names = [str(i) for i in range(7)]
    selected = [[] for _ in names]
    sizes = {k: 2 + (k * 31) % 89 for k in range(1, 128)}
    for folder in names:
        Path(folder).mkdir()
    for key, size in sizes.items():
        donors = [i for i in range(7) if key & (1 << i)]
        for i in donors:
            Path(names[i], str(key)).write_bytes(key.to_bytes(2, 'little') + bytes(size - 2))
        selected[donors[0]].extend([str(key), str(key)])
    ids = [scan('p', name) for name in names]
    for name, uuid, pairs in zip(names, ids, selected):
        run('add', 'p', uuid, *pairs)
        Path(name).rename(name + '.offline')
    results = rows('source-order', 'p', '3', '-', '0', '200')
    assert ['order', '3', '3', '127'] in results
    unresolved = set(sizes)
    ranked = [r for r in results if r[0] == 'donor']
    for rank, row in enumerate(ranked):
        eligible = {uuid: {k for k in unresolved if k & (1 << i)} for i, uuid in enumerate(ids)}
        def score(uuid):
            return (-sum(sizes[k] for k in eligible[uuid]), -len(eligible[uuid]), uuid)
        best = min(ids, key=score)
        assert row[1] == best
        assert list(map(int, row[7:])) == [rank + 1, len(eligible[best]), -score(best)[0],
                                          1 + rank // 3, 1 + rank % 3]
        unresolved -= eligible[best]
    assert not unresolved
    for row in results:
        if row[0] == 'dependency':
            assert row[5].split(',') == [uuid for i, uuid in enumerate(ids)
                                          if int(row[1]) & (1 << i)]


for case in (queue, decisions, combinations):
    cwd = os.getcwd()
    with tempfile.TemporaryDirectory() as work:
        try:
            os.chdir(work)
            case()
        finally:
            os.chdir(cwd)
print('Source slots, optional donors, pending reads, rejection, remount and coverage passed')
