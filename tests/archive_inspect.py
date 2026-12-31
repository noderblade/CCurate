"""Read-only inventory never infers a move from a path or a partial match."""
import os
from pathlib import Path
import tempfile

from system import first_copy, run, scan


def inventory(*args, expected=2):
    text = run('archive-inspect', 'out', *args, expected=expected)
    return [row.split('\t') for row in text.splitlines()]


def scenario():
    Path('source').mkdir()
    Path('out').mkdir()
    inventory(expected=1)
    assert not list(Path('out').iterdir())
    items = {'first': b'1234', 'second': b'abcd', 'third': b'foo', 'fourth': b'bar',
             'fifth': b'a', 'empty': b''}
    args = []
    for name, data in items.items():
        Path('source', name).write_bytes(data)
        args.extend([name, 'tree/' + name])
    run('init', 'session', 'Inventory')
    source = scan('session', 'source')
    run('add', 'session', source, *args)
    run('approve', 'session')
    first_copy('session', 'out')
    Path('source').rename('offline')
    Path('session').unlink()
    Path('source.ccs').unlink()
    ledger = Path('out/.ccurate/archive.ccr')
    original = ledger.read_bytes()
    clean = inventory(expected=0)
    assert len(clean) == 1 and clean[0][0] == 'inventory' and len(clean[0][1]) == 36
    assert clean[0][2:] == ['6', '0', '0', '0', '0', '0', '0'], clean
    tree = Path('out/tree')
    moved = Path('out/moved%\t')
    (tree / 'first').rename(moved)
    (tree / 'empty').rename('out/marker')
    Path('out/same-length').write_bytes(b'1235')
    Path('out/extra').mkdir()
    Path('out/extra/copy').write_bytes(items['second'])
    (tree / 'third').write_bytes(b'goo')
    m = tree / 'fourth'
    m.chmod((m.stat().st_mode & 0o777) ^ 0o100)
    (tree / 'fifth').unlink()
    (tree / 'fifth').mkdir()
    result = inventory()
    assert result[0][2:] == ['1', '2', '3', '5', '1', '0', '0'], result
    assert [row[1:] for row in result[1:]] == [
        ['missing', 'tree/empty', '', '0'],
        ['type', 'tree/fifth', '', '1'],
        ['missing', 'tree/first', '', '4'],
        ['metadata', 'tree/fourth', '', '3'],
        ['content', 'tree/third', '', '3'],
        ['untracked', 'extra', '', '0'],
        ['duplicate', 'extra/copy', 'tree/second', '4'],
        ['untracked', 'marker', '', '0'],
        ['candidate', 'moved%25%09', 'tree/first', '4'],
        ['untracked', 'same-length', '', '4'],
    ], result
    for start, count in [(0, 0), (0, 2), (3, 5), (5, 1), (6, 3), (10, 4), (90, 2)]:
        assert inventory(str(start), str(count)) == result[:1] + result[1+start:1+start+count]
    # Two equal payloads cannot establish which, if either, moved.
    Path('out/another').write_bytes(items['first'])
    ambiguous = inventory()
    assert ambiguous[0][5:8] == ['6', '0', '2'], ambiguous
    assert len([r for r in ambiguous if r[1] == 'ambiguous' and r[3] == 'tree/first']) == 2
    Path('out/another').unlink()
    # An occupied original path is a conflict even when an exact match exists.
    (tree / 'first').write_bytes(b'xxxx')
    conflict = inventory()
    assert conflict[0][3:8] == ['1', '4', '5', '0', '1'], conflict
    assert ['finding', 'content', 'tree/first', '', '4'] in conflict
    Path('out/link').symlink_to(moved.resolve())
    inventory(expected=1)
    assert ledger.read_bytes() == original and moved.read_bytes() == items['first']
    assert (tree / 'first').read_bytes() == b'xxxx' and Path('out/link').is_symlink()


def unfinished():
    Path('out').mkdir()
    Path('source/tree').mkdir(parents=True)
    Path('source/tree/item').write_bytes(b'payload')
    run('init', 'session', 'Incomplete transfer')
    source = scan('session', 'source')
    run('add', 'session', source, 'tree', 'tree')
    run('approve', 'session')
    Path('source').rename('offline')
    first_copy('session', 'out', expected=2)
    result = inventory()
    assert result[0][2:] == ['0', '0', '0', '0', '0', '0', '1'], result
    assert result[1] == ['finding', 'pending', 'tree', '', '0']
    Path('offline').rename('source')
    run('execute', 'session', 'out')
    assert inventory(expected=0)[0][2] == '2'


for case in (scenario, unfinished):
    cwd = os.getcwd()
    with tempfile.TemporaryDirectory() as work:
        try:
            os.chdir(work)
            case()
        finally:
            os.chdir(cwd)
print('Read-only inventory, missing payload candidates, ambiguity and conflicts passed')
