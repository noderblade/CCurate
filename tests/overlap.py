"""Cross-check ten catalogs against raw byte sets, independent of catalog ordinals."""
from collections import Counter, defaultdict
from hashlib import sha512
from itertools import combinations
import os
from pathlib import Path
import tempfile

from system import rows, run, scan


PROJECT = 'overlap'
ALL = tuple(range(10))


def source(i):
    return f'disk-{i}'


def fixture():
    # Keep path names the same on every disk. Bytes alone determine equality.
    files = [{
        'same.name': f'private-{i}'.encode(),
        'everyone': b'common to all disks',
        'empty': b'',
    } for i in ALL]
    # The sorted positions of the first three sources have holes. Two anchors
    # will move to different disks without changing any overall multiplicity.
    anchors = sorted((f'anchor-{i}'.encode() for i in range(4)),
                     key=lambda b: sha512(b).digest())
    for i, members in enumerate(((0, 2), (1, 3), (4, 6), (0, 1))):
        for disk in members:
            files[disk][f'anchor/{i}'] = anchors[i]
    # Enough keys to cross digest-page boundaries. Different logical lengths
    # prevent count-only comparisons from accidentally passing a bytes check.
    for i in range(151):
        data = f'group-{i:03d}'.encode() + b'.' * (i % 23)
        for k in range(i % 9 + 1):
            disk = (i + 3 * k) % len(ALL)
            files[disk][f'library/{i:03d}'] = data
            if (i + k) % 13 == 0:
                files[disk][f'aliases/{i:03d}'] = data
    # One local group, three occurrences. One globally shared group has
    # fourteen occurrences but only ten contributing disks.
    for prefix in ('', 'copy/', 'other/'):
        files[8][prefix + 'local.bin'] = b'only on eight'
    for i in (0, 2, 4, 6):
        files[i]['aliases/everyone'] = files[i]['everyone']
    return files


def groups(files, selection):
    by_content = defaultdict(list)
    for i in selection:
        for path, data in files[i].items():
            if data:
                by_content[data].append((i, path))
    return by_content


def totals(values):
    return str(len(values)), str(sum(map(len, values)))


def expected(files, ids, selection, plan):
    paths = groups(files, selection)
    members = {data: {i for i, _ in entries} for data, entries in paths.items()}
    distinct = {i: set(files[i].values()) - {b''} for i in selection}
    exclusive = {data for data in paths if len(members[data]) == 1}
    yield 'total', *totals(paths)
    for i, j in combinations(selection, 2):
        yield 'pair', ids[i], ids[j], *totals(distinct[i] & distinct[j])
    for n in range(1, len(selection) + 1):
        values = {data for data in paths if len(members[data]) == n}
        yield 'bucket', str(n), *totals(values)
    for n in {len(entries) for entries in paths.values()}:
        values = {data for data in paths if len(paths[data]) == n}
        yield 'paths', str(n), *totals(values)
    for i in selection:
        yield 'shared', ids[i], *totals(distinct[i] - exclusive)
    yield 'outside', *totals(set(paths) - plan)
    yield 'single-outside', *totals(exclusive - plan)
    yield 'unverified', '0'


def check_scope(files, ids, selection, plan):
    args = [] if selection == ALL else [ids[i] for i in selection]
    actual = Counter(map(tuple, rows('compare', PROJECT, *args)))
    wanted = Counter(expected(files, ids, selection, plan))
    assert actual == wanted, (selection, actual - wanted, wanted - actual)

    # Membership bits follow the checked order, including reversed projections.
    grouped = defaultdict(set)
    for data, entries in groups(files, selection).items():
        mask = sum(1 << selection.index(i) for i in {j for j, _ in entries})
        grouped[mask].add(data)
    expected_sets = [['combination', str(k), *totals(grouped[k])] for k in sorted(grouped)]
    for offset in (0, 3):
        details = rows('compare', PROJECT, '--sets', str(offset), '11', *args)
        assert [r for r in details if r[0] == 'combination'] == expected_sets[offset:offset + 11]
        assert details[-1] == ['combinations', str(len(expected_sets))]
        for item in details:
            if item[0] == 'pair':
                a, b = [selection.index(ids.index(uuid)) for uuid in item[1:3]]
                assert tuple(item[:5]) in wanted
                assert tuple(item[5:]) == totals(grouped[(1 << a) | (1 << b)])


def check_content(files, ids, plan):
    paths = groups(files, ALL)
    ordered = sorted(paths, key=lambda data: sha512(data).digest())
    # Page breaks are intentionally misaligned with the on-disk groups.
    result = []
    for offset in range(0, len(ordered), 53):
        result.extend(rows('content', PROJECT, str(offset), '53'))
    assert len(result) == len(ordered)
    for row, data in zip(result, ordered):
        tag, uuid, path, size, count, disks, planned = row
        contributors = {i for i, _ in paths[data]}
        assert tag == 'match' and (ids.index(uuid), path) in paths[data], row
        assert (int(size), int(count), int(disks), int(planned)) == (
            len(data), len(paths[data]), len(contributors), int(data in plan)), row
    for i, path in ((0, 'everyone'), (0, 'anchor/0'), (8, 'local.bin')):
        data = files[i][path]
        actual = rows('locations', PROJECT, ids[i], path)
        assert sorted(actual) == sorted(
            ['match', ids[j], name, str(len(data))] for j, name in paths[data]), actual


def check_filters(files, ids, selection, plan):
    scope = [ids[i] for i in selection]
    all_groups = groups(files, selection)
    for dimension, value in [('sources', 2), ('paths', 3), ('min-sources', 3), ('min-paths', 5),
                             ('only', selection[:2]), ('only', selection[-1:]),
                             ('contains', selection[1:3]), ('extra', selection[1:3]),
                             ('except', selection[1:3]), ('except', selection[2:0:-1]),
                             ('unplanned', 1)]:
        wanted = []
        for data, entries in all_groups.items():
            members = {i for i, _ in entries}
            if dimension == 'only':
                match = members == set(value)
            elif dimension == 'contains':
                match = set(value) <= members
            elif dimension == 'extra':
                match = set(value) < members
            elif dimension == 'except':
                match = value[0] in members and value[1] not in members
            elif dimension == 'unplanned':
                match = len(members) == 1 and data not in plan
            else:
                number = len(members) if dimension.endswith('sources') else len(entries)
                match = number >= value if dimension.startswith('min-') else number == value
            if match:
                wanted.append(data)
        arg = ','.join(ids[i] for i in value) if isinstance(value, tuple) else str(value)
        args = ['groups', PROJECT, dimension, arg]
        result = rows(*args, '0', '1000', *scope)
        assert rows(*args, '1', '3', *scope) == result[1:4]
        head, *ordered = rows(*args, '0', '1000', '--order', 'natural', *scope)
        assert head[0] == 'page' and int(head[1]) == len(result)
        assert [r[:7] for r in ordered] == result
        found = []
        for tag, uuid, path, size, occurrences, sources, planned in result:
            data = files[ids.index(uuid)][path]
            assert tag == 'match' and int(size) == len(data)
            assert int(occurrences) == len(all_groups[data])
            assert int(sources) == len({i for i, _ in all_groups[data]})
            found.append(data)
        assert Counter(wanted) == Counter(found), (selection, dimension, value)
    run('groups', PROJECT, 'only', scope[0] + ',' + scope[0], '0', '3', *scope, expected=1)
    run('groups', PROJECT, 'only', scope[0] + ',', '0', '3', *scope, expected=1)
    run('groups', PROJECT, 'sources', '-1', '0', '3', *scope, expected=1)
    run('groups', PROJECT, 'except', scope[0], '0', '3', *scope, expected=1)
    run('groups', PROJECT, 'unplanned', '2', '0', '3', *scope, expected=1)
    run('groups', PROJECT, 'extra', ','.join(scope[:2]), '0', '3', *scope[1:], expected=1)


def check_details(files, ids, plan):
    distinct = [set(items.values()) - {b''} for items in files]

    def check_keys(i, wanted, *args):
        found = []
        for tag, uuid, path, size in rows(*args, '0', '1000'):
            data = files[i][path]
            assert tag == 'match' and uuid == ids[i] and int(size) == len(data)
            found.append(data)
        assert Counter(found) == Counter(wanted), args

    for i, j in combinations(ALL, 2):
        check_keys(i, distinct[i] & distinct[j], 'pair', PROJECT, ids[i], ids[j])
    for i in ALL:
        others = set().union(*(distinct[j] for j in ALL if i != j))
        check_keys(i, distinct[i] - others - plan, 'single', PROJECT, ids[i])


def verify(files, ids, plan, offline=False):
    for selection in (ALL, (9, 0, 3, 5), (2, 7), (8,), ALL[::-1]):
        check_scope(files, ids, selection, plan)
    check_content(files, ids, plan)
    status = rows('status', PROJECT)[1:]
    assert len(status) == len(ALL)
    for i, row in enumerate(status):
        distinct = set(files[i].values()) - {b''}
        assert row[1] == ids[i] and bool(row[3]) == (not offline)
        assert row[5:10] == [str(len(files[i])), str(len(distinct)),
                             str(sum(map(len, files[i].values()))),
                             str(sum(map(len, distinct))), '0'], row
        assert int(row[15]) == 1


def main():
    run('init', PROJECT, 'Ten sparse catalogs')
    files = fixture()
    ids = []
    for i in ALL:
        for path, data in files[i].items():
            item = Path(source(i), path)
            item.parent.mkdir(parents=True, exist_ok=True)
            item.write_bytes(data)
        ids.append(scan(PROJECT, source(i)))
    assert len(set(ids)) == 10
    verify(files, ids, set())

    for i in ALL:
        os.rename(source(i), source(i) + '.offline')
    plan = set()
    for i, path in ((2, 'anchor/0'), (1, 'everyone'), (9, 'same.name')):
        run('add', PROJECT, ids[i], path, f'out/{i}')
        plan.add(files[i][path])
    verify(files, ids, plan, offline=True)
    check_details(files, ids, plan)
    check_filters(files, ids, ALL, plan)
    check_filters(files, ids, (9, 0, 3, 5), plan)
    before = rows('compare', PROJECT)
    for i in ALL:
        os.rename(source(i) + '.offline', source(i))

    # Change bytes with identical path, length and restored mtime. The swap
    # changes pair membership. A separate edit removes one private key and
    # inserts a different one while keeping all group and file counts equal.
    updates = [(0, 'anchor/0', files[4]['anchor/2']),
               (4, 'anchor/2', files[0]['anchor/0']),
               (7, 'same.name', b'private-X')]
    for i, path, data in updates:
        item = Path(source(i), path)
        st = item.stat()
        assert len(data) == st.st_size and data != files[i][path]
        item.write_bytes(data)
        os.utime(item, ns=(st.st_atime_ns, st.st_mtime_ns))
        files[i][path] = data
        run('refresh', PROJECT, ids[i])
        run('verify', source(i) + '.ccs')
        check_scope(files, ids, ALL, plan)
    after = rows('compare', PROJECT)
    assert before != after
    assert [r for r in before if r[0] != 'pair'] == [r for r in after if r[0] != 'pair']
    verify(files, ids, plan)
    for i in ALL:
        os.rename(source(i), source(i) + '.offline')
    verify(files, ids, plan, offline=True)
    check_details(files, ids, plan)
    check_filters(files, ids, ALL, plan)
    check_filters(files, ids, (9, 0, 3, 5), plan)

    # A missing catalog is unknown evidence. A projection excluding it stays valid.
    os.rename('disk-6.ccs', 'unavailable.ccs')
    run('compare', PROJECT, expected=1)
    run('compare', PROJECT, ids[6], ids[8], expected=1)
    available = tuple(i for i in ALL if i != 6)
    partial = rows('compare', PROJECT, '--explorer')
    assert ['partial', '9', '10'] in partial
    assert partial[0] == ['total', *totals(groups(files, available))]
    assert not any(row[0] in ('single-outside', 'pair') for row in partial)
    assert {row[1] for row in partial if row[0] == 'shared'} == {ids[i] for i in available}
    check_scope(files, ids, (9, 0, 3, 5), plan)
    check_filters(files, ids, (9, 0, 3, 5), plan)
    os.rename('unavailable.ccs', 'disk-6.ccs')
    check_scope(files, ids, ALL, plan)
    print('Ten-catalog byte oracle passed all 45 pairs, projections, offline edits and replacements')


def wide():
    run('init', PROJECT, 'Wide sparse comparisons')
    selection = tuple(range(70))
    files = [{} for _ in selection]
    for i in range(70):
        files[i]['local'] = f'private {i}'.encode()
    for i in (0, 17, 63, 64, 69):
        files[i]['shared'] = b'five sources'
    for i in (0, 69):
        files[i]['pair'] = b'exact pair'
    files[69]['alias'] = files[69]['pair']
    ids = []
    for i in selection:
        Path(source(i)).mkdir()
        for name, data in files[i].items():
            Path(source(i), name).write_bytes(data)
        ids.append(scan(PROJECT, source(i)))
    for scope in (selection[:17], selection, selection[::-1]):
        check_scope(files, ids, scope, set())
    check_filters(files, ids, (0, 69) + selection[1:-1], set())
    details = rows('compare', PROJECT, '--sets', '65', '24')
    masks = [int(r[1]) for r in details if r[0] == 'combination']
    assert masks == sorted([1 << i for i in selection[65:]] +
                           [(1 << 69) + 1, sum(1 << i for i in (0, 17, 63, 64, 69))])
    assert details[-1] == ['combinations', '72']
    pair_rows = [r for r in details if r[0] == 'pair']
    links = [['link', str(ids.index(r[1])), str(ids.index(r[2])), r[4], str(int(r[4]) - int(r[6])), r[3]]
             for r in pair_rows if int(r[3])]
    for y, x in ((0, 0), (0, 60), (60, 0), (60, 60)):
        panel = rows('compare', PROJECT, '--sets', '65', '24', '--panel', str(y), str(x), '12')
        assert [r for r in panel if r[0] == 'link'] == links
        visible = [r for r in pair_rows if
                   ((y <= ids.index(r[1]) < y + 12 and x <= ids.index(r[2]) < x + 12) or
                    (y <= ids.index(r[2]) < y + 12 and x <= ids.index(r[1]) < x + 12))]
        assert sorted(r for r in panel if r[0] == 'pair') == sorted(visible)
    isolated = [ids[i] for i in range(1, 60) if i != 17]
    panel = rows('compare', PROJECT, '--sets', '0', '24', '--panel', '0', '0', '12', *isolated)
    assert not any(r[0] == 'link' for r in panel)
    assert sum(r[0] == 'pair' for r in panel) == 66
    for bad in (('0', '0', '0'), ('0', '0', '25'), ('-1', '0', '12'), ('1', '0', '12')):
        run('compare', PROJECT, '--sets', '0', '24', '--panel', *bad, expected=1)
    for i in selection:
        os.rename(source(i) + '.ccs', source(i) + '.offline')
    assert rows('compare', PROJECT, '--explorer') == [['partial', '0', '70']]
    print('Wide comparisons passed 70 sources, reversed order, high bits and exact-pair links')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        main()
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        wide()
