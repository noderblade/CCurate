"""Check nested usage against file bytes and a path union independent of the catalog."""
import fcntl
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile
from urllib.parse import unquote_to_bytes

exe = Path(sys.argv[1]).resolve()


def run(*args, expected=0):
    proc = subprocess.run([exe, *args], text=True, capture_output=True, timeout=30)
    assert proc.returncode == expected, (args, proc)
    return proc.stdout.splitlines()


def tree(scope, source='-', path='', *args, depth=5, order='bytes', after='-', eligible=False):
    lines = run('usage', 'p', '--tree', str(depth), order, 'eligible' if eligible else 'all',
                after, scope, source, path, *args)
    result = [[os.fsdecode(unquote_to_bytes(x)) for x in line.split('\t')] for line in lines]
    head = result[0]
    assert head[0] == 'balance' and len(head) == 13
    assert int(head[1]) == sum(map(int, head[3:6]))
    assert all(1 <= int(r[1]) <= depth for r in result[1:])
    return list(map(int, head[1:-1])), result[1:], head[-1]


def totals(items):
    values = list(items.values())
    groups = set(values) - {b''}
    total = sum(map(len, values))
    unique = sum(map(len, groups))
    return [total, len(values), unique, total - unique, 0, 0, values.count(b''),
            sum(map(len, groups & planned)), len(groups)]


def check_nodes(nodes, paths):
    for node in nodes:
        _, _, kind, source, path = node[:5]
        members = {k: v for k, v in paths.items() if k[0] == source and
                   (not path or k[1] == path or k[1].startswith(path + '/'))}
        if kind == 'file':
            assert len(members) == 1
        assert list(map(int, node[5:8])) == totals(members)[:3], (node, totals(members))


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    run('init', 'p', 'Usage')
    paths = {}
    ids = []
    rng = random.Random(901)
    for name in ('a', 'b', 'c'):
        rows = {'one/item.jpg': b'one', 'one/look/again': b'one', 'two/also': b'one',
                'one/look/here/plus/deep/file': b'deep', 'one/zero': b'',
                'one/item:1\n%.jpg': b'longer', 'one-sibling': b'ignore'}
        rows.update({f'set/{i:03d}': bytes([rng.randrange(12)]) * (i % 5 + 1) for i in range(96)})
        for path, body in rows.items():
            dest = Path(name, path)
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(body)
        uid, = run('scan', 'p', name + '.cci', name, name, '')
        paths.update({(uid, k): v for k, v in rows.items()})
        ids.append(uid)
        Path(name).rename(name + '-offline')
    a, b, c = ids
    planned = {b'one', b'deep'}
    run('add', 'p', a, 'one/item.jpg', 'target/photos/name',
        'one/look/here/plus/deep/file', 'target/sub/deeper/long', 'one/zero', 'empty')
    before = Path('p').read_bytes()

    for depth in range(1, 6):
        # No rejections yet. The eligible walk is an independent traversal.
        output = tree('project', depth=depth)
        assert output == tree('project', eligible=True, depth=depth)
        result, nodes, _ = output
        assert result[:9] == totals(paths)
        assert max(int(row[1]) for row in nodes) == depth
        check_nodes(nodes, paths)
    pair = {k: v for k, v in paths.items() if k[0] in (a, c)}
    assert tree('sources', '-', '', c, a)[0][:9] == totals(pair)
    marked = {k: v for k, v in paths.items() if
              (k[0] == a and k[1].startswith('one/')) or (k[0] == b and k[1] == 'two/also')}
    result, nodes, _ = tree('selection', '-', '', a, 'one/look', a, 'one',
                            b, 'two/also', a, 'one', a, 'one/item.jpg')
    assert result[:9] == totals(marked)
    check_nodes(nodes, marked)
    for depth in (1, 2, 5):
        marks = [(a, 'one/look/again'), (a, 'one/item.jpg'), (a, 'one/look/here'),
                 (b, 'two/also'), (b, 'one/zero'), (a, 'one/look/again')]
        wanted = {k: v for k, v in paths.items() if any(
            k[0] == src and (k[1] == item or k[1].startswith(item + '/')) for src, item in marks)}
        args = sum((list(pair) for pair in marks), [])
        result, nodes, _ = tree('selection', '-', '', *args, depth=depth)
        assert result[:9] == totals(wanted)
        check_nodes(nodes, wanted)
        for folder in ('one', 'one/look', 'one/look/here', 'one/look/here/plus'):
            local = {k: v for k, v in wanted.items() if k[0] == a and k[1].startswith(folder + '/')}
            result, nodes, _ = tree('selection', a, folder, *args, depth=depth)
            assert result[:9] == totals(local)
            check_nodes(nodes, local)
    matches = {k: v for k, v in paths.items() if k[1].endswith('.jpg')}
    result, nodes, _ = tree('search', '-', '', '? ext:jpg')
    assert result[:9] == totals(matches)
    check_nodes(nodes, matches)
    assert tree('search', '-', '', '? ext:zip')[0][:9] == totals({})
    assert tree('plan')[0][:9] == [7, 3, 7, 0, 0, 0, 1, 7, 2]
    items = tree('plan', '-', 'target')[1]
    assert [r[4] for r in items if r[1] == '1'] == ['target/sub', 'target/photos']
    assert [a, 'one/item.jpg'] in [r[10:] for r in items]
    assert tree('source', a, 'one')[0][:9] == totals({k: v for k, v in marked.items() if k[0] == a})
    for folder, fragment in (('', 'one'), ('one', 'look'), ('one', 'item:'), ('one', 'absent')):
        selected = {k: v for k, v in paths.items() if k[0] == a and
                    (not folder or k[1].startswith(folder + '/')) and
                    fragment in k[1][len(folder) + bool(folder):].split('/')[0]}
        result, nodes, _ = tree('source', a, folder, fragment)
        assert result[:9] == totals(selected)
        check_nodes(nodes, selected)
    for order in ('bytes', 'files', 'name', 'distinct', 'repeats', 'unverified'):
        cursor, rows = '-', []
        for offset in range(0, 96, 32):
            result, nodes, cursor = tree('source', a, 'set', order=order, after=cursor)
            assert result[9:] == [96, offset] and len(nodes) == 32
            assert bool(cursor) == (offset < 64)
            rows.extend(node[4] for node in nodes)
        assert len(set(rows)) == 96
        assert rows == sorted(rows, key=lambda p: (-len(paths[a, p]), p) if
                              order in ('bytes', 'distinct') else p)
        cursor, backward = '-', []
        for offset in range(0, 96, 32):
            result, nodes, cursor = tree('source', a, 'set', order='reverse-' + order, after=cursor)
            assert result[9:] == [96, offset] and len(nodes) == 32
            assert bool(cursor) == (offset < 64)
            backward.extend(node[4] for node in nodes)
        assert backward == rows[::-1], order
    assert Path('p').read_bytes() == before
    run('reject', 'p', a, 'two', 'on')
    eligible = {k: v for k, v in paths.items() if k != (a, 'two/also')}
    assert tree('project', eligible=True)[0][:9] == totals(eligible)
    assert tree('project')[0][:9] == totals(paths)
    assert tree('project', depth=1, eligible=True)[0][:9] == totals(eligible)
    assert tree('project', depth=1)[0][:9] == totals(paths)
    Path('b.cci').rename('missing')
    run('usage', 'p', '--tree', '3', 'bytes', 'all', '-', 'project', '-', '', expected=1)
    assert tree('sources', '-', '', c, a)[0][:9] == totals(pair)
    Path('missing').rename('b.cci')
    Path('d').mkdir()
    with Path('d/locked').open('wb') as lock:
        lock.write(b'locked')
        lock.flush()
        fcntl.flock(lock, fcntl.LOCK_EX)
        d, = run('scan', 'p', 'd.cci', 'd', 'locked', '')
        assert tree('source', d)[0][:9] == [6, 1, 0, 0, 6, 1, 0, 0, 0]
    # A flat catalog exercises ranked leaves without group lookups. Keep
    # duplicates, zeroes, links and plan coverage from a different source.
    Path('flat').mkdir()
    flat = {f'name-{i:03d}': (b'one', b'', b'two', b'deep', bytes([i]))[i % 5]
            for i in range(71)}
    for path, body in flat.items():
        Path('flat', path).write_bytes(body)
    Path('flat/link').symlink_to('name-000')
    f, = run('scan', 'p', 'f.cci', 'flat', 'Flat', '')
    Path('flat').rename('flat-offline')
    flat_rows = {(f, k): v for k, v in flat.items()}
    for order in ('bytes', 'files', 'name', 'distinct', 'repeats', 'unverified'):
        cursor = '-'
        while cursor:
            output = tree('source', f, order=order, after=cursor)
            assert output == tree('source', f, order=order, after=cursor, eligible=True)
            result, nodes, cursor = output
            check_nodes(nodes, flat_rows)
            assert result[:9] == totals(flat_rows)
    for ids in ((f,), (b, f), (f, d), (b, d, f)):
        selected = {k: v for k, v in (paths | flat_rows).items() if k[0] in ids}
        expected = totals(selected)
        if d in ids:
            for index, value in ((0, 6), (1, 1), (4, 6), (5, 1)):
                expected[index] += value
        for depth in (1, 2, 5):
            output = tree('sources', '-', '', *ids, depth=depth)
            assert output == tree('sources', '-', '', *ids, depth=depth, eligible=True)
            assert output[0][:9] == expected
    for depth in ('0', '6'):
        run('usage', 'p', '--tree', depth, 'bytes', 'all', '-', 'source', a, '', expected=1)
    # Raw non-UTF-8 paths, tabs, line breaks, percent escapes and colons in every
    # cursor. Deep ancestors and xattrs must leave path identity and totals intact.
    # APFS refuses invalid UTF-8 on creation. Keep each cursor delimiter in
    # the fixture and use a valid non-ASCII code point on that platform.
    prefix = '磁' if sys.platform == 'darwin' else os.fsdecode(b'\xff')
    raw = f'odd/{prefix}:\n\t%41:'
    names = {raw + str(i).zfill(3): f'payload{i}'.encode() for i in range(70)}
    deepest = 'tree/' * 145 + 'leaf'
    names[deepest] = b'one'
    for name, body in names.items():
        dest = Path('hostile', name)
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(body)
    if hasattr(os, 'setxattr'):
        try:
            os.setxattr(Path('hostile', deepest), 'user.usage-fixture', bytes(range(256)) * 6)
        except OSError:
            pass
    h, = run('scan', 'p', 'hostile.cci', 'hostile', 'Hostile paths', '')
    Path('hostile').rename('hostile-offline')
    listed = []
    cursor = '-'
    while cursor:
        _, nodes, cursor = tree('source', h, 'odd', order='name', after=cursor)
        listed.extend(r[4] for r in nodes)
        assert len(listed) <= 70
    assert listed == sorted(k for k in names if k.startswith('odd/'))
    for name in (listed[0], listed[32], listed[-1], deepest):
        summary, nodes, _ = tree('selection', '-', '', h, name)
        assert summary[:9] == totals({(h, name): names[name]})
        assert any(r[4] == name for r in nodes) or name == deepest
    print('Nested usage, overlap, hostile paths, cursor paging and offline plans passed')
