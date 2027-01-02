"""A sparse plan and a large alias set share the same GTK ranking window."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def origins_case(binaries):
    with tempfile.TemporaryDirectory(prefix='ccurate-origins-') as tmp:
        folder = Path(tmp)
        project = folder / 'plan.ccp'
        first, second = folder / 'one', folder / 'two'
        first.mkdir()
        second.mkdir()
        raw = 'z-%\t' + (os.fsdecode(b'\xff') if sys.platform.startswith('linux') else '')
        (first / 'selected').write_bytes(b'data')
        (second / raw).write_bytes(b'data')
        names = [f'empty-{i:03d}' for i in range(420)]
        for i, name in enumerate(names):
            (first / name).touch()
            (second / f'alias-{i:03d}').write_bytes(b'data')

        def run(*args):
            return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, timeout=30)

        run('init', project, 'Originals')
        uid = run('scan', project, 'one.cci', first, 'Primary', '').decode().strip()
        run('scan', project, 'two.cci', second, 'Secondary', '')
        for i in range(3):
            extra = folder / f'extra-{i}'
            extra.mkdir()
            run('scan', project, f'extra-{i}.cci', extra, f'Extra {i}', '')
        run('add', project, uid, *(v for name in names for v in (name, name)), 'selected', raw)
        before = run('plan', project)
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
                   XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
                   GSK_RENDERER='cairo', CC_TEST_ORIGINS=raw)
        subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                       check=True, timeout=60)
        assert before == run('plan', project)
        print('GTK origins preserved raw paths, sparse paging, checked choices, cancel and undo.')
