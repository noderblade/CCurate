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
    assert rows('status', 'session')[0][2] == '1'  # B still supplies the approved bytes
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

with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    for folder in ('D', 'E', 'result', 'other'):
        Path(folder).mkdir()
    run('init', 'curation', 'Mounts')
    for name in ('shared', 'private1', 'private2', 'private3'):
        Path('D', name).write_bytes(name.encode())
    Path('E/copy').write_bytes(b'shared')
    d, e = scan('curation', 'D'), scan('curation', 'E')
    run('add', 'curation', d, 'shared', 'once')
    run('approve', 'curation')
    before = Path('D.ccs').read_bytes()
    for folder in ('D', 'E'):
        os.rename(folder, folder + '-offline')
        Path(folder).mkdir()
    run('execute', 'curation', 'result', expected=2)
    assert Path('D.ccs').read_bytes() == before
    run('execute', 'curation', 'other', expected=1)
    assert not list(Path('other').iterdir())
    run('bind', 'curation', e, 'E-offline')
    run('execute', 'curation', 'result')
    assert Path('result/once').read_bytes() == b'shared'
    assert Path('D.ccs').read_bytes() == before
    Path('D/shared').write_bytes(b'different')
    run('refresh', 'curation', d, expected=1)
    assert Path('D.ccs').read_bytes() == before
    run('init', 'observer', 'Second project')
    run('attach', 'observer', 'D.ccs')
    run('refresh-confirmed', 'curation', d)
    assert rows('status', 'curation')[1][13] == 'current'
    assert rows('status', 'curation')[0][2] == '1'  # E retains the approved data
    assert rows('status', 'observer')[1][13] == 'changed'
    assert len(rows('list', 'curation', d, '')) == 1
    print('Empty fallback directories, target binding and mass removal guard passed')

with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('D').mkdir()
    Path('result').mkdir()
    run('init', 'curation', 'Donor correction')
    Path('D/a').write_bytes(b'old')
    Path('D/b').write_bytes(b'keep')
    d = scan('curation', 'D')
    run('add', 'curation', d, 'a', 'dest')
    run('approve', 'curation')
    Path('D/a').write_bytes(b'new')
    Path('D/b').unlink()
    run('execute', 'curation', 'result', expected=2)
    assert not Path('result/dest').exists()
    assert rows('status', 'curation')[0][2] == '0'
    listing = rows('list', 'curation', d, '')
    assert len(listing) == 2 and listing[0][-1] == hashlib.sha512(b'new').hexdigest()
    run('execute', 'curation', 'result', expected=1)
    run('remove', 'curation', 'dest')
    run('add', 'curation', d, 'a', 'dest')
    run('approve', 'curation')
    run('execute', 'curation', 'result')
    assert Path('result/dest').read_bytes() == b'new'
    run('audit', 'result')
    print('Targeted correction, reapproval and retry without an orphaned intent passed')

with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    run('init', 'p', 'Offline capacity')
    for folder in ('D', 'E'):
        Path(folder).mkdir()
        Path(folder, 'a').write_bytes(b'12345678')
        Path(folder, 'local').write_bytes(b'12345678')
    Path('D/pending').write_bytes(b'pending')
    Path('E/extra').write_bytes(b'new')
    Path('E/empty').touch()
    with Path('D/pending').open('rb') as pending:
        fcntl.flock(pending, fcntl.LOCK_EX)
        d = scan('p', 'D')
    e = scan('p', 'E')
    os.rename('D', 'unplugged-d')
    os.rename('E', 'unplugged-e')
    assert rows('capacity', 'p')[-1] == ['range', '11', '7', '1']
    assert rows('capacity', 'p', d)[-1] == ['range', '8', '7', '1']
    assert rows('capacity', 'p', e)[-1] == ['range', '11', '0', '0']
    os.rename('unplugged-d', 'D')
    Path('D/pending').write_bytes(b'12345678')
    run('refresh', 'p', d)
    assert rows('capacity', 'p')[-1] == ['range', '11', '0', '0']
    Path('E.ccs').rename('absent')
    run('capacity', 'p', expected=1)
    print('Capacity bounds include unverified lengths and exclude known repeats')

with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    run('init', 'p', 'Sequential sources')
    Path('result').mkdir()
    for drive in ('A', 'B'):
        Path('mount').mkdir()
        Path('mount/name').write_text(drive)
        identity = run('scan', 'p', drive + '.cci', 'mount', drive, '')
        if drive == 'A':
            a = identity
            os.rename('mount', 'disconnected')
        else:
            b = identity
    def bound():
        return [s[1] for s in rows('status', 'p')[1:] if s[3]]
    assert bound() == [b]
    before = Path('A.cci').read_bytes()
    run('refresh', 'p', a, expected=1)
    run('add', 'p', a, 'name', 'original')
    run('approve', 'p')
    run('execute', 'p', 'result', expected=2)
    assert Path('A.cci').read_bytes() == before
    assert not Path('result/original').exists()
    os.rename('mount', 'disconnected-b')
    os.rename('disconnected', 'mount')
    run('bind', 'p', a, 'mount')
    assert bound() == [a]
    run('execute', 'p', 'result')
    assert Path('result/original').read_bytes() == b'A'
    run('audit', 'result')
    assert rows('compare', 'p')[0] == ['total', '2', '2']
    print('One live source per reused mount path with independent offline catalogs passed')
