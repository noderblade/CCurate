"""GTK must distinguish native names in analysis, reports and placement review."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import unquote_to_bytes


def review_paths_case(binaries):
    with tempfile.TemporaryDirectory(prefix='ccurate-review-paths-') as tmp:
        folder = Path(tmp)
        project = folder / 'plan.ccp'
        inputs = folder / 'inputs'
        inputs.mkdir()
        raw = 'raw-%\n' + (os.fsdecode(b'\xff') if sys.platform.startswith('linux') else '')
        for i, name in enumerate(('a b', 'a\tb', r'a\x09b', raw)):
            (inputs / name).write_bytes(bytes([65 + i]) * (i + 1))
        (inputs / 'empty').touch()

        def run(*args):
            return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, timeout=30)

        run('init', project, 'Review paths')
        uid = run('scan', project, 'inputs.cci', inputs, 'Inputs', '').decode().strip()
        run('add', project, uid, 'a b', raw)
        simulation = run('exposure', project, '--details', '0', '100', uid).splitlines()
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
                   XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
                   GSK_RENDERER='cairo', CC_TEST_REVIEW_PATHS=raw)
        subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                       check=True, timeout=60)
        exported = (folder / 'simulation.tsv').read_bytes().splitlines()
        assert exported[0].startswith(b'population\t') and exported[1] == b'removed\t' + uid.encode()
        assert exported[2:] == simulation[4:] + simulation[:4], exported
        rows = [line.split(b'\t') for line in run('plan', project).splitlines()]
        assert len(rows) == 2, rows
        assert {unquote_to_bytes(row[1]): unquote_to_bytes(row[4]) for row in rows} == {
            os.fsencode(raw): b'a b', b'corrected': os.fsencode(raw)}
        print('GTK analysis, loss simulation, report samples, empty count and correction passed.')
