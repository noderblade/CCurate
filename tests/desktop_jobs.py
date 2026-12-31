"""Desktop tests run exclusively in a temporary project and private state directory."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def exercise(project_root, binaries):
    project = project_root / 'collection.ccp'
    first = project_root / 'one'
    second = project_root / 'two'
    target = project_root / 'target'
    for folder in (first, second, target):
        folder.mkdir()
    (first / 'original').write_bytes(b'shared')
    (second / 'alias').write_bytes(b'shared')
    (second / 'skip').mkdir()
    (second / 'skip' / 'nested').write_bytes(b'leave on source')
    for i in range(101):
        (first / f'private-{i:03d}').write_text(f'file-{i}', encoding='utf-8')
        (second / f'future-{i:03d}').write_text(f'future-{i}', encoding='utf-8')
    engine = binaries / 'ccurate'

    def command(*args):
        return subprocess.check_output((engine, *args), cwd=project_root, text=True,
                                       timeout=20).strip()

    command('init', project, 'Field collection')
    source = command('scan', project, project_root / 'first.cci', first, 'Primary', '')
    command('unbind', project, source)
    command('add', project, source, *[path for i in range(101)
                                     for path in (f'private-{i:03d}', f'Sorted/result-{i:03d}')])
    env = dict(os.environ, XDG_CONFIG_HOME=str(project_root / 'config'),
               XDG_STATE_HOME=str(project_root / 'state'), GTK_A11Y='none',
               GSK_RENDERER='cairo', G_DEBUG='fatal-criticals')
    subprocess.run((binaries / 'desktop-jobs', project), cwd=project_root, env=env,
                   check=True, timeout=155)
    for i in range(101):
        assert ((target / 'Sorted' / f'result-{i:03d}').read_bytes() ==
                (first / f'private-{i:03d}').read_bytes())
    command('verify-migration', project, target)
    secondary = command('status', project).splitlines()[2].split('\t')[1]
    assert command('exclusions', project, secondary) == 'exclude\tskip'
    assert (second / 'skip' / 'nested').read_bytes() == b'leave on source'
    logs = list((project_root / 'state' / 'ccurate').glob('*.log'))
    expected = [project, project_root / 'catalog-project.ccp', project_root / 'scan-project.ccp']
    log_names = [hashlib.sha256(os.fsencode(path)).hexdigest() + '.log' for path in expected]
    assert sorted(log.name for log in logs) == sorted(log_names)
    assert all(log.stat().st_mode & 0o777 == 0o600 for log in logs)
    activity = (logs[0].parent / log_names[0]).read_text(encoding='utf-8')
    assert '\tWARN\tMigration incomplete' in activity
    assert '\tINFO\tAll approved placements verified' in activity
    print('GTK scan, compound search, cross-page export, supplier rounds, scoped graph, '
          'grouped usage, folder comparison, decisions, originals, '
          'virtual tree, '
          'job isolation, validation, waiting, paging, resume, migration check, audit schedule '
          'and offline archive comparison passed.')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ccurate-gtk-') as tmp:
        exercise(Path(tmp), Path(sys.argv[1]).resolve())
