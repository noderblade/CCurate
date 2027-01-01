"""One archived payload, one rejected alias and an accepted offline supplier."""
import json
import os
from pathlib import Path
import tempfile

from system import first_copy, run, scan


def preview(*args, expected=0):
    data = run('restore-preview', *args, expected=expected)
    rows = [r.split('\t') for r in data.splitlines()]
    policy, = [r[1:] for r in rows if r[0] == 'restore-retention']
    selected = {r[2] for r in rows if r[0] == 'restore-path'}
    omitted = {r[2] for r in rows if r[0] == 'restore-omitted'}
    return policy, selected, omitted, next((r[1] for r in rows if r[0] == 'review'), None)


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    for name in ('A', 'B', 'out', 'restore', 'retained'):
        Path(name).mkdir()
    run('init', 'p', 'Originals')
    for name in ('A/chosen', 'A/declined', 'B/accepted'):
        Path(name).write_bytes(b'data')
    a, b = scan('p', 'A'), scan('p', 'B')
    run('reject', 'p', a, 'declined', 'on')
    run('add', 'p', a, 'chosen', 'copy')
    Path('B').rename('offline')
    run('approve', 'p')
    first_copy('p', 'out')
    Path('A').rename('unplugged')
    Path('p').unlink()
    Path('A.ccs').unlink()
    Path('B.ccs').unlink()
    original = run('export', 'out')
    facts = [json.loads(row) for row in original.splitlines()]
    assert len(facts) == 3 and sum(f['eligible'] for f in facts) == 2, facts
    args = ['out', a, 'restore']
    policy, selected, omitted, token = preview(*args)
    assert (policy, selected, omitted) == (['retained', '1', '0', '4', '1', '4'],
                                           {'chosen'}, {'declined'})
    only = preview(*args, 'declined', expected=1)
    assert only[1:] == (set(), {'declined'}, None)
    all_args = ['--all-originals', *args]
    policy, selected, omitted, full = preview(*all_args)
    assert (policy, selected, omitted) == (['all', '2', '0', '8', '0', '0'],
                                           {'chosen', 'declined'}, set())
    run('restore', *all_args, expected=1)
    if token and full:
        assert token != full
        run('restore', *all_args, '--review', token, expected=1)
        run('restore', *args, '--review', full, expected=1)
        assert not list(Path('restore').iterdir())
        run('restore', *all_args, '--review', full)
        assert {f.name: f.read_bytes() for f in Path('restore').iterdir()} == {
            'chosen': b'data', 'declined': b'data'}
    run('restore', 'out', a, 'retained')
    assert list(Path('retained').iterdir()) == [Path('retained/chosen')]
    assert preview('out', b, 'retained')[1:3] == ({'accepted'}, set())
    run('restore', 'out', b, 'retained')
    assert Path('retained/accepted').read_bytes() == b'data'
    assert run('export', 'out') == original
    print('Retained tree, offline supplier, rejected alias and policy binding passed',
          'with strong tokens' if token and full else 'on a weak root')
