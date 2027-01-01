"""Source replacement, approval and metadata tests using disposable roots."""
import errno
import hashlib
import struct
import json
import os
from pathlib import Path
import sys
import tempfile
from system import first_copy, run, scan, rows


def setup():
    for name in ('A', 'B', 'target'):
        Path(name).mkdir()
    Path('A/image').write_bytes(b'photo')
    Path('A/other').write_bytes(b'other')
    Path('B/alias').write_bytes(b'photo')
    Path('A/image').chmod(0o640)
    Path('B/alias').chmod(0o600)
    os.utime('A/image', ns=(1650000000123456000,) * 2)
    run('init', 'p', 'Offline project')
    a, b = scan('p', 'A'), scan('p', 'B')
    run('add', 'p', a, 'image', 'album/picture')
    run('approve', 'p')
    return a, b


def check_output(a, b):
    target = Path('target/album/picture')
    assert target.read_bytes() == b'photo'
    assert target.stat().st_mode & 0o777 == 0o640
    assert target.stat().st_mtime_ns == 1650000000123456000
    run('audit', 'target')
    records = [json.loads(line) for line in run('export', 'target').splitlines()]
    assert len(records) == 2
    assert [(r['uuid'], r['path']) for r in records if r['chosen']] == [(a, 'image')]
    assert [(r['uuid'], r['path']) for r in records if r['supplier']] == [(b, 'alias')]
    assert records[0]['label'] == 'A'
    assert records[0]['mtime_ns'] == 1650000000123456000
    assert records[0]['sha512'] == hashlib.sha512(b'photo').hexdigest()


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    a, b = setup()
    before = Path('A.ccs').read_bytes()
    os.rename('A', 'A.original')
    Path('A').mkdir()
    Path('A/image').write_bytes(b'foreign')
    Path('A/other').write_bytes(b'foreign')
    status = rows('status', 'p')[1]
    if status[16] == 'conflict':
        assert not status[3] and status[19].endswith('/A')
    for command in ('incremental', 'refresh'):
        run(command, 'p', a, expected=1)
        assert before == Path('A.ccs').read_bytes()
    first_copy('p', 'target')
    assert before == Path('A.ccs').read_bytes()
    check_output(a, b)
    run('refresh-confirmed', 'p', a)
    assert rows('status', 'p')[1][16] == 'available'
    assert rows('compare', 'p')[0] == ['total', '2', '12']
    assert rows('status', 'p')[0][2] == '1'
    print('Reused path, matching names, foreign data, alternate donor and explicit recovery passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    a, b = setup()
    Path('A/image').write_bytes(b'new')
    Path('A/image').chmod(0o700)
    run('refresh', 'p', a)
    assert rows('status', 'p')[0][2] == '1'
    run('describe', 'p', a, 'New label', 'Updated note')
    Path('C').mkdir()
    Path('C/new-copy').write_bytes(b'photo')
    c = scan('p', 'C')
    run('verify', 'p')
    assert rows('status', 'p')[0][2] == '1'
    assert rows('plan', 'p')[0][-1] == '2'
    details = rows('plan-details', 'p')[0]
    assert details[6:] == ['alternate', 'A', '0640', '1650000000123456000', 'B'], details
    os.rename('B', 'B.offline')
    assert rows('plan-details', 'p')[0][6] == 'offline'
    first_copy('p', 'target', expected=2)
    assert not Path('target/album/picture').exists()
    os.rename('B.offline', 'B')
    run('execute', 'p', 'target')
    check_output(a, b)
    run('execute', 'p', 'target')
    run('detach', 'p', c)
    assert rows('status', 'p')[0][2] == '1'
    run('exclude', 'p', a, 'image')
    assert rows('status', 'p')[0][2] == '0'
    run('execute', 'p', 'target', expected=1)
    run('audit', 'target')
    print('Frozen metadata, alias set, independent catalog changes and exclusion passed')

if sys.platform == 'linux':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        Path('A').mkdir()
        Path('out').mkdir()
        Path('restore').mkdir()
        Path('A/Żaba:1').write_bytes(b'upper')
        Path('A/żaba:1').write_bytes(b'lower')
        subject = 'A/Żaba:1'
        kept = b'kept\x00metadata'
        os.setxattr(subject, 'user.note', kept)
        os.setxattr(subject, 'user.DosStream.secret:$DATA', b'ignored')
        os.setxattr(subject, 'user.DosStreamExt.secret', b'ignored')
        os.setxattr(subject, 'user.DOSATTRIB', b'source-only')
        run('init', 'p', 'Case-sensitive UTF-8 metadata')
        a = scan('p', 'A')
        run('add', 'p', a, 'Żaba:1', 'Żaba:1', 'żaba:1', 'żaba:1')
        run('approve', 'p')
        run('preflight', 'p', 'out')
        first_copy('p', 'out')
        run('restore', 'out', a, 'restore')
        for root in ('out', 'restore'):
            assert Path(root, 'Żaba:1').read_bytes() == b'upper'
            assert Path(root, 'żaba:1').read_bytes() == b'lower'
            attrs = os.listxattr(Path(root, 'Żaba:1'))
            assert os.getxattr(Path(root, 'Żaba:1'), 'user.note') == kept
            assert not any(key.startswith('user.DosStream') for key in attrs)
            assert 'user.DOSATTRIB' not in attrs
        records = [json.loads(line) for line in run('export', 'out').splitlines()]
        attrs = bytes.fromhex(next(r for r in records if r['path'] == 'Żaba:1')['metadata_hex'])
        assert b'user.DosStream' not in attrs and b'ignored' not in attrs
        assert b'source-only' in attrs and kept in attrs
        assert all(r['owner_policy'] == 'numeric' and not r['metadata_partial'] for r in records)
        print('Case, UTF-8, literal colons, portable attributes and excluded streams passed')


def access_list(user):
    # A Linux V2 ACL with one named user. The group class stays read-only.
    undefined = 0xffffffff
    entries = [(1, 6, undefined), (2, user, os.getuid()), (4, 4, undefined),
               (16, 4, undefined), (32, 0, undefined)]
    return struct.pack('<I', 2) + b''.join(struct.pack('<HHI', *e) for e in entries)


def acl_roundtrip():
    Path('A/tree').mkdir(parents=True)
    Path('A/tree/a').write_bytes(b'payload')
    Path('A/tree/plain').write_bytes(b'second')
    Path('A/tree/plain').chmod(0o640)
    Path('out').mkdir()
    Path('restore').mkdir()
    access = 'system.posix_acl_access'
    defaults = 'system.posix_acl_default'
    try:
        os.setxattr('A/tree/a', access, access_list(0))
        os.setxattr('A/tree', defaults, access_list(0))
    except OSError as error:
        if error.errno in (errno.ENOTSUP, errno.ENOSYS):
            print('Source filesystem does not support POSIX ACLs')
            return
        raise
    run('init', 'p', 'Native ACL evidence')
    source = scan('p', 'A')
    run('add', 'p', source, 'tree', 'tree')
    run('approve', 'p')
    run('preflight', 'p', 'out')
    first_copy('p', 'out')
    run('audit', 'out')
    run('restore', 'out', source, 'restore')
    for root in ('out', 'restore'):
        assert os.getxattr(Path(root, 'tree/a'), access) == access_list(0)
        assert os.getxattr(Path(root, 'tree'), defaults) == access_list(0)
        assert access not in os.listxattr(Path(root, 'tree/plain'))
    # Both mutations keep the displayed mode. The ACL itself is evidence.
    os.setxattr('out/tree/a', access, access_list(4))
    run('audit', 'out', expected=1)
    os.setxattr('out/tree/a', access, access_list(0))
    run('audit', 'out')
    os.setxattr('out/tree/plain', access, access_list(0))
    run('audit', 'out', expected=1)
    print('Linux named-user and default ACLs, exact restore and audit passed')


if sys.platform == 'linux':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        acl_roundtrip()

with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    a, b = setup()
    before = Path('p').read_bytes()
    Path('A').rename('moved')
    assert rows('status', 'p')[1][16] == 'missing'
    evidence = rows('check-binding', 'p', a, 'moved')[0]
    assert evidence[0] == 'binding' and evidence[2] in ('matched', 'uncertain')
    assert len(evidence[1]) == 64 and len(evidence) == 7
    Path('moved').rename('away')
    Path('moved').mkdir()
    run('bind', 'p', a, 'moved', evidence[1], expected=1)
    assert Path('p').read_bytes() == before
    Path('moved').rmdir()
    Path('away').rename('moved')
    run('bind', 'p', a, 'moved', evidence[1])
    assert rows('status', 'p')[1][3].endswith('/moved')
    run('unbind', 'p', a)
    assert rows('status', 'p')[1][16] == 'disconnected'
    print('Binding evidence, stale confirmation, relocation and explicit disconnect passed')
