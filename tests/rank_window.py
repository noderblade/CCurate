"""Cross-check deep original rankings against independent order statistics."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def exercise(cli, directory):
    def run(*args):
        return subprocess.check_output((cli, *args), cwd=directory, text=True, timeout=180)

    source = directory / 'source'
    source.mkdir()
    # Lexical enumeration and shortest-path order disagree. Repeated ranks
    # cover ties at both edges of an interior result window.
    n = int(os.environ.get('CC_RANK_ROWS', '10311'))
    assert n >= 10311
    names = [f'{i:07d}-' + 'x' * (100 - (i * 3 // 5) % 100) for i in range(n)]
    for name in names:
        (source / name).write_bytes(b'x')
    run('init', 'p', 'Originals')
    uid = run('scan', 'p', 'origin.cci', 'source', 'Input', '').strip()
    run('add', 'p', uid, names[0], 'placement')
    expected = sorted(names, key=lambda x: (len(x), x))
    for offset in (0, 1, n // 2 - 60, n // 2 + 60, n - 2, n - 1, n, n + 1):
        output = run('originals', 'p', 'placement', 'path', str(offset), '50')
        header, *rows = [line.split('\t') for line in output.splitlines()]
        assert header == ['originals', str(n), uid, names[0], '1']
        assert [r[2] for r in rows] == expected[offset:offset + 50]
        assert all(r[1] == uid and r[-1].endswith('(tie)') for r in rows)
    print(f'Checked {n} aliases, middle ranks, ties, suffix and past-end reads.')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as root:
        exercise(Path(sys.argv[1]).resolve(), Path(root))
