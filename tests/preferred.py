"""A metadata choice is independent of the actual verified reader."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


def run(*args, expected=0, input_data=None):
    proc = subprocess.run([exe, *args], text=True, capture_output=True, timeout=30, input=input_data)
    assert proc.returncode == expected, (args, proc)
    return proc.stdout.rstrip('\n')


def candidates(rule, offset=0, limit=100):
    lines = run('originals', 'p', 'tree/Photo', rule, str(offset), str(limit)).splitlines()
    return [line.split('\t') for line in lines]


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('a', 'a/tree', 'b', 'out'):
        Path(folder).mkdir()
    chosen = Path('a/tree/Photo')
    chosen.write_bytes(b'copy')
    chosen.chmod(0o600)
    os.utime(chosen, (1666000010, 1666000010))
    Path('b/alias').write_bytes(b'copy')
    Path('b/alias').chmod(0o644)
    Path('b/different').write_bytes(b'miss')
    Path('a/empty').touch()
    for i in range(50):
        Path(f'b/x{i:03}').write_bytes(b'copy')
    run('init', 'p', 'Project')
    a = run('scan', 'p', 'a.cci', 'a', 'A', '')
    b = run('scan', 'p', 'b.cci', 'b', 'B', '')
    run('add', 'p', b, 'alias', 'tree/Photo')
    run('prefer', 'p', 'tree/Photo', b, 'different', expected=1)
    run('prefer', 'p', 'tree/Photo', a, 'empty', expected=1)
    run('prefer', 'p', 'tree/Photo', b, 'alias', expected=1)
    run('reject', 'p', a, 'tree/Photo', 'on')
    run('prefer', 'p', 'tree/Photo', a, 'tree/Photo', expected=1)
    assert candidates(a)[-1][3] == 'rejected'
    run('reject', 'p', a, 'tree/Photo', 'off')
    run('approve', 'p')
    before = Path('p').read_bytes()
    Path('a').rename('offline')
    for rule in ('name', 'path', a, 'metadata', b):
        full = candidates(rule)
        assert full[0] == ['originals', '52', b, 'alias', '4']
        if rule in ('name', 'path', a):
            assert full[1][1:5] == [a, 'tree/Photo', 'available', '0600']
        if rule == b:
            assert full[1][1:4] == [b, 'alias', 'selected']
            assert 'tie' in full[1][-1]
        assert candidates(rule, 0, 1) == full[:2]
        assert candidates(rule, 20, 8)[1:] == full[21:29]
        assert candidates(rule, 40, 8)[1:] == full[41:49]
        assert candidates(rule, 51, 8)[1:] == full[52:]
        assert candidates(rule, 100, 8) == full[:1]
    assert Path('p').read_bytes() == before
    run('prefer', 'p', 'tree/Photo', a, 'tree/Photo')
    assert run('status', 'p').startswith('project\tProject\t0\t')
    run('execute', 'p', 'out', expected=1)
    run('undo', 'p')
    assert candidates('name')[0][2:4] == [b, 'alias']
    run('redo', 'p')
    assert candidates(b)[0][2:4] == [a, 'tree/Photo']
    run('verify', 'p')
    run('approve', 'p')
    run('execute', 'p', 'out', '--interactive', input_data='COPY\n')
    copied = Path('out/tree/Photo')
    assert copied.read_bytes() == b'copy'
    assert copied.stat().st_mode & 0o777 == 0o600
    assert copied.stat().st_mtime_ns == 1666000010000000000
    rows = [json.loads(row) for row in run('export', 'out').splitlines()]
    assert len(rows) == 52
    assert [r['uuid'] for r in rows if r['chosen']] == [a]
    assert [r['uuid'] for r in rows if r['supplier']] == [b]
    run('prefer', 'p', 'tree/Photo', b, 'alias', expected=1)
    run('audit', 'out')

    run('init', 'other', 'Other')
    run('attach', 'other', 'a.cci')
    run('attach', 'other', 'b.cci')
    run('add', 'other', b, 'alias', 'tree/Photo')
    run('prefer', 'other', 'tree/Photo', a, 'tree/Photo')
    run('exclude', 'other', b, 'alias')
    run('undo', 'other', expected=1)
    run('verify', 'other')
    os.chdir('/')
print('Preferred metadata, ranking, pagination, approval, alternate reads and exclusions passed')

with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('a', 'b'):
        Path(folder).mkdir()
        for i in range(4):
            Path(folder, f'item-{i}').write_bytes(bytes([65+i]))
    Path('b/extra').write_bytes(b'A')
    Path('a/empty').touch()
    run('init', 'p', 'Priorities')
    a = run('scan', 'p', 'a.cci', 'a', 'A', '')
    b = run('scan', 'p', 'b.cci', 'b', 'B', '')
    paths = [f'item-{i}' for i in range(4)]
    run('add', 'p', a, *[x for name in paths for x in (name, name)], 'empty', 'empty')
    run('approve', 'p')
    before = Path('p').read_bytes()

    def review(rule, offset=0, limit=10):
        lines = run('review-originals', 'p', rule, str(offset), str(limit)).splitlines()
        assert lines[0] == 'review\t5'
        return [line.split('\t') for line in lines[1:]]

    rule = b + ',name,path,metadata'
    proposed = review(rule)
    assert len(proposed) == 4 and review(rule, 0, 3) == proposed[:2]
    assert all(r[2] == 'offer' and r[5] == b and r[1] == r[6] for r in proposed)
    assert 'Preferred source / Exact basename / Exact destination path' in proposed[0][-1]
    assert review(b)[0][2] == 'tie'
    assert all(r[2] == 'keep' for r in review(a + ',' + b))
    for bad in ('', 'name,,path', 'path,path', 'metadata,unknown', ',name', 'name,'):
        run('review-originals', 'p', bad, '0', '2', expected=1)
    pick = [x for i in (3, 0, 1) for x in (paths[i], b, paths[i])]
    run('prefer-many', 'p', *pick, 'item-2', b, 'extra', expected=1)
    run('prefer-many', 'p', *pick, *pick[:3], expected=1)
    assert Path('p').read_bytes() == before
    run('prefer-many', 'p', *pick)
    assert [r[3] for r in review(rule)] == [b, b, a, b]
    run('undo', 'p')
    assert review(rule) == proposed
    run('redo', 'p')
    assert [r[3] for r in review(rule)] == [b, b, a, b]
    run('verify', 'p')
    os.chdir('/')
print('Combined priorities, tie preservation, atomic batch preference and single undo passed')
