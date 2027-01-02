"""Use a disposable executed archive, with enough originals to fetch another block."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from pdf_fixture import pdf


def archive_lifecycle_case(binaries):
    with tempfile.TemporaryDirectory(prefix='ccurate-archive-lifecycle-') as tmp:
        folder = Path(tmp)
        project = folder / 'archive.ccp'
        source, target, restore = (folder / name for name in ('original', 'archive', 'restore'))
        for root in (source, target, restore):
            root.mkdir()
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
                   XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
                   GSK_RENDERER='cairo', CC_TEST_ARCHIVE_LIFECYCLE='1')

        def command(*args, data=None):
            return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, env=env,
                                           input=data, timeout=60, text=True).strip()

        names = [f'item-{i:03d}' for i in range(205)]
        raw = os.fsdecode(b'item-tab\t%\xff' if sys.platform.startswith('linux') else b'item-tab\t%')
        names.append(raw)
        for i, name in enumerate(names):
            (source / name).write_bytes(pdf() if i == 0 else str(i).encode())
        (source / 'new-only\t%').write_bytes(b'outside the approved placements')
        command('init', project, 'Archive lifecycle')
        uid = command('scan', project, folder / 'volume.cci', source, 'Volume', '')
        command('add', project, uid, *(v for name in names for v in (name, f'out/{name}')))
        command('approve', project)
        command('execute', project, target, '--interactive', data='COPY\n')
        before = (target / '.ccurate' / 'archive.ccr').read_bytes()
        subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                       check=True, timeout=max(90, int(env.get('CC_DESKTOP_TIMEOUT', '60')) + 15))
        assert not list(restore.iterdir())
        assert before == (target / '.ccurate' / 'archive.ccr').read_bytes()
        command('verify-migration', project, target)


if __name__ == '__main__':
    archive_lifecycle_case(Path(sys.argv[1]).resolve())
