"""Opt-in Linux check for large review sets and a fully removed plan.

    make cli out/catalog-scale
    python3 tests/decision_scale.py out

Only enumeration is synthetic. All commands reopen the same private project.
"""
from pathlib import Path
import os
import tempfile

from closeout_scale import out, run


def exercise():
    Path('input').mkdir()
    run('generate', '--volume', '600000', '0', program=out / 'catalog-scale')
    Path('input').rename('detached')
    run('init', 'init', 'p', 'Offline decisions')
    uid, = run('attach', 'attach', 'p', '0.cci')
    scope = ['directory', uid, '', '', 'all']
    last = 'DSC_000599999.ARW'
    for mode, value in [('on', 1), ('off', 0)]:
        run('review-' + mode, 'review', 'p', '--matches', mode, *scope)
        state = run('check-' + mode, 'decisions', 'p', uid, last)
        assert state == [f'state\t{value}\t0'], state
    added = run('place', 'add-results', 'p', '--from', 'Folder', *scope)
    assert added == ['Added 600000 placements, 0 already covered, 0 skipped'], added
    run('move', 'move', 'p', 'Folder', 'Renamed')
    run('undo-move', 'undo', 'p')
    run('remove', 'remove', 'p', 'Folder')
    status = run('read-removed', 'status', 'p')
    assert status[0].split('\t')[2:4] == ['0', '0'], status
    print('detached_catalog_bytes=', Path('0.cci').stat().st_size,
          'project_with_inverse_bytes=', Path('p').stat().st_size)
    run('undo-remove', 'undo', 'p')
    restored = run('last-restored', 'plan', 'p', '599999', '1')
    assert len(restored) == 1 and restored[0].startswith(f'item\tFolder/{last}\t'), restored
    run('redo-remove', 'redo', 'p')
    assert not run('empty', 'plan', 'p', '0', '1')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ccurate-decisions-') as tmp:
        previous = Path.cwd()
        try:
            os.chdir(tmp)
            exercise()
        finally:
            os.chdir(previous)
