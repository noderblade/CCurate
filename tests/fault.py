"""Negative integration checks. All data is disposable."""
import fcntl
import hashlib
import os
from pathlib import Path
import tempfile

from system import run, scan, rows


def lock(name):
    key = hashlib.sha256(name.encode()).hexdigest()
    f = (Path('/tmp') / f'ccurate-{os.geteuid()}' / key).open('a+b')
    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    return f


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    for folder in ('A', 'B', 'target', 'clash', 'redirect', 'elsewhere'):
        Path(folder).mkdir()
    run('init', 'session', 'Fault injection')
    Path('A/image').write_bytes(b'AAAA')
    Path('B/alias').write_bytes(b'AAAA')
    run('scan', 'session', 'A/bad', 'A', 'name', 'note', expected=1)
    assert not Path('A/bad').exists()
    a, b = scan('session', 'A'), scan('session', 'B')
    with lock(str(Path('session').resolve())):
        run('layout-save', 'session', 'lost', expected=1)
        run('status', 'session')
    with lock('scan/manual admission'):
        for tool in ('quality', 'similarity'):
            run(tool, 'session', a, '', expected=1)
    run('add', 'session', a, 'image', 'folder/result')
    run('approve', 'session')
    for f in ('session', 'A.ccs'):
        raw = Path(f).read_bytes()
        for where in (0, len(raw) // 2, len(raw) - 1):
            damaged = bytearray(raw)
            damaged[where] ^= 0x80
            Path('damaged').write_bytes(damaged)
            run('verify', 'damaged', expected=1)
        Path('damaged').write_bytes(raw[:-1])
        run('verify', 'damaged', expected=1)
    Path('clash/duplicate').write_bytes(b'AAAA')
    run('preflight', 'session', 'clash', expected=1)
    assert sorted(os.listdir('clash')) == ['duplicate']
    Path('redirect/folder').symlink_to('../elsewhere', target_is_directory=True)
    run('execute', 'session', 'redirect', expected=1)
    assert not list(Path('elsewhere').iterdir())
    run('execute', 'session', 'A', expected=1)
    assert sorted(os.listdir('A')) == ['image']
    Path('A/image').write_bytes(b'BBBB')
    run('execute', 'session', 'target')
    assert Path('target/folder/result').read_bytes() == b'AAAA'
    assert rows('list', 'session', a, '')[0][-1] == hashlib.sha512(b'BBBB').hexdigest()
    assert rows('compare', 'session')[0] == ['total', '2', '8']
    assert rows('status', 'session')[0][2] == '0'
    Path('target/folder/result').write_bytes(b'CCCC')
    run('archive-verify', 'target')
    run('audit', 'target', expected=1)
    ledger = Path('target/.ccurate/archive.ccr')
    ledger.write_bytes(ledger.read_bytes()[:-1])
    run('archive-verify', 'target', expected=1)
    original = Path('B.ccs').read_bytes()
    os.rename('B', 'unplugged')
    Path('B').mkdir()
    run('refresh', 'session', b, expected=1)
    assert Path('B.ccs').read_bytes() == original
    print('Writer exclusion, database corruption, name collisions, stale donor and remount tests passed')
