"""Desktop tests run exclusively in a temporary project and private state directory."""
import base64
import concurrent.futures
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
                   check=True, timeout=275)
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


def workspace_case(folder, binaries):
    project = folder / 'large.ccp'
    engine = binaries / 'ccurate'

    def run(*args):
        return subprocess.check_output((engine, *args), cwd=folder, text=True, timeout=600 if count else 30).strip()

    count = int(os.environ.get('CC_WORKSPACE_ROWS', '0'))
    run('init', project, 'Ten offline sources')
    ids = []
    common = 'DSC_000000000.ARW' if count else 'shared'
    if count:
        (folder / 'input').mkdir()

        def generate(index):
            subprocess.run((binaries / 'catalog-scale', '--volume', str(count), str(index)),
                           cwd=folder, check=True, timeout=1800)

        with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
            list(pool.map(generate, range(10)))
        size = sum(p.stat().st_size for p in folder.glob('*.cci'))
        print(f'Ten independent catalogs, {10 * count} paths, {size} bytes.', flush=True)
        for i in range(10):
            ids.append(run('attach', project, folder / f'{i}.cci'))
    else:
        for i in range(10):
            source = folder / f'source-{i}'
            source.mkdir()
            (source / 'shared').write_bytes(b'the same')
            (source / 'private').write_bytes(bytes([i]))
            uid = run('scan', project, folder / f'{i}.cci', source, f'Volume {i}', '')
            ids.append(uid)
            run('unbind', project, uid)
            source.rename(folder / f'detached-{i}')
    run('add', project, ids[0], common, 'Selected/shared')
    run('approve', project)
    before = run('plan', project), run('compare', project)
    layout = ['[ui]', 'groups=3', 'active=0', 'dest=Selected', 'window-width=1520',
              'window-height=900', '[group0]', 'tabs=23', 'active=0', 'pos=270']
    for i, uid in enumerate(ids):
        layout += [f'[tab0.{i}]', 'view=1', f'id={uid}', 'path=',
                   f'[tab0.{10 + i}]', 'view=2', f'id={uid}', 'path=',
                   f'usage-depth={1 + i % 5}', f'treemap={str(bool(i % 2)).lower()}']
    for offset in (0, 1):
        layout += [f'[tab0.{20 + offset}]', 'view=5', 'id=', 'path=']
        layout += [f'{uid}=true' for uid in ids[2 + offset:]]
    encode = lambda s: base64.b64encode(s.encode()).decode()
    layout += ['[tab0.22]', 'view=3', f'id={ids[0]}', 'path=',
               '[group1]', 'pos=830', 'tabs=1', 'active=0', '[tab1.0]', 'view=4',
               'tab-pin=true', 'id=', 'path=', '[group2]', 'pos=540', 'tabs=1',
               'active=0', '[tab2.0]', 'view=6', 'id=', 'pinned=true',
               'path=' + encode(ids[0]), 'selection=' + encode(common)]
    run('layout-save', project, encode('\n'.join(layout) + '\n'))
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'),
               XDG_STATE_HOME=str(folder / 'state'), GTK_A11Y='none', CC_TEST_MANY_TABS='1',
               GSK_RENDERER='cairo', G_DEBUG='fatal-criticals')
    rounds = int(os.environ.get('CC_WORKSPACE_ROUNDS', '1'))
    assert rounds >= 1
    for _ in range(rounds):
        subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env, check=True,
                       timeout=290 if count else 60)
    assert before == (run('plan', project), run('compare', project))


if __name__ == '__main__':
    if '--workspace-only' not in sys.argv:
        with tempfile.TemporaryDirectory(prefix='ccurate-gtk-') as tmp:
            exercise(Path(tmp), Path(sys.argv[1]).resolve())

    with tempfile.TemporaryDirectory(prefix='ccurate-views-') as tmp:
        workspace_case(Path(tmp), Path(sys.argv[1]).resolve())
