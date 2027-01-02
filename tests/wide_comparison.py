"""Verify wide and incomplete desktop projections with a private GTK state."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def exercise(folder, binaries):
    project = folder / 'comparison.ccp'

    def command(*args):
        return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, text=True, stderr=subprocess.PIPE,
                                       timeout=20).strip()

    command('init', project, 'Seventy catalogs')
    ids = []
    for i in range(70):
        source = folder / f'disk-{i}'
        source.mkdir()
        if i < 10:
            (source / 'distributed').write_bytes(b'ten sources')
        if not i:
            for j in range(3):
                (source / f'alias-{j}').write_bytes(b'ten sources')
            for j in range(4):
                (source / f'local-{j}').write_bytes(b'one source')
        if i in (0, 63, 69):
            (source / 'common').write_bytes(b'three copies')
        if i in (0, 69):
            (source / 'exact').write_bytes(b'two copies')
        ids.append(command('scan', project, folder / f'{i}.cci', source, f'Disk {i + 1}', ''))

    def verify(mode):
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / mode / 'config'),
                   XDG_STATE_HOME=str(folder / mode / 'state'), GTK_A11Y='none',
                   CC_TEST_WIDE=mode, GSK_RENDERER='cairo', G_DEBUG='fatal-criticals')
        subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env, check=True,
                       timeout=60)

    verify('complete')
    (folder / '63.cci').rename(folder / 'unavailable')
    verify('missing')
    for path in folder.glob('*.cci'):
        path.rename(path.with_suffix('.offline'))
    verify('absent')
    for path in folder.glob('*.offline'):
        path.rename(path.with_suffix('.cci'))
    (folder / 'unavailable').rename(folder / '63.cci')
    verify('save-context')
    for i, uid in enumerate(ids):
        command('unbind', project, uid)
        (folder / f'disk-{i}').rename(folder / f'detached-{i}')
    verify('restore-context')
    (folder / '63.cci').rename(folder / 'unavailable')
    verify('partial-context')
    (folder / 'unavailable').rename(folder / '63.cci')
    for i in range(70, 130):
        source = folder / f'disk-{i}'
        source.mkdir()
        (source / 'distributed').write_bytes(b'ten sources')
        command('scan', project, folder / f'{i}.cci', source, f'Disk {i + 1}', '')
    verify('counts')
    print('GTK wide blocks, exact sets, offline comparison tabs and partial recovery passed.')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        exercise(Path(work), Path(sys.argv[1]).resolve())
