"""Small independent end-to-end oracles. Only temporary directories are used."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import unquote_to_bytes

binary = Path(sys.argv[1]).resolve()


def run(*args, expected=0, input_data=None):
    cp = subprocess.run([binary, *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                        timeout=60, check=False, input=input_data)
    assert cp.returncode == expected, (args, cp.returncode, cp.stdout, cp.stderr)
    assert b'runtime error:' not in cp.stderr, cp.stderr
    return cp.stdout.decode('utf-8').strip('\n')


def first_copy(project, target, expected=0):
    # The explicit confirmation remains pinned even on roots without birth times.
    return run('execute', project, target, '--interactive', expected=expected, input_data=b'COPY\n')


def rows(*args):
    return [line.split('\t') for line in run(*args).splitlines()]


def scan(project, name, *exclude):
    return run('scan', project, name + '.ccs', name, name, 'Test', *exclude)


def workflow():
    for path in ('A/photos', 'B', 'C', 'output', 'unrelated', 'restore', 'A/private'):
        Path(path).mkdir(parents=True)
    data = b'12345678'
    for name in ('A/photos/a', 'A/second', 'B/beach', 'C/x'):
        Path(name).write_bytes(data)
    Path('A/photos/a').chmod(0o640)
    Path('B/beach').chmod(0o600)
    Path('A/private/hidden').write_bytes(b'ignored')
    Path('A/private2').write_bytes(b'ab')
    Path('C/u').write_bytes(b'xy')
    Path('B/z').write_bytes(b'xy')
    Path('B/empty').touch()
    Path('B/empty2').touch()
    Path('B/empty_dir').mkdir()
    run('init', 'session', 'Moving house')
    memo = 'Keep backups 100%\nPhoto shoot\tA'
    assert run('notes', 'session') == 'notes\t'
    run('set-notes', 'session', memo, '')
    run('set-notes', 'session', 'stale update', '', expected=1)
    assert unquote_to_bytes(run('notes', 'session').split('\t')[1]) == memo.encode()
    run('set-notes', 'session', '', memo)
    run('init', 'session', 'replace', expected=1)
    a = scan('session', 'A', 'private')
    b = scan('session', 'B')
    c = scan('session', 'C')
    assert len(rows('content', 'session', '0', '50')) == 3
    assert len(rows('content', 'session', '2', '50')) == 1
    run('verify', 'session')
    for s in 'ABC':
        run('verify', s + '.ccs')
    run('attach', 'session', 'A.ccs', expected=1)
    assert run('exclusions', 'session', a) == 'exclude\tprivate'
    run('init', 'A/invalid', 'Bad location', '--source', 'A', expected=1)
    run('init', 'A/invalid', 'Bad location', '--catalog', 'A.ccs', expected=1)
    run('init', 'invalid', 'Bad catalog', '--catalog', 'A/second', expected=1)
    assert not Path('A/invalid').exists() and not Path('invalid').exists()
    run('init', 'for-scan', 'Prepare a scan', '--source', 'A')
    assert len(rows('status', 'for-scan')) == 1
    assert run('init', 'for-catalog', 'Existing catalog', '--catalog', 'A.ccs') == a
    assert rows('status', 'for-catalog')[1][1:4] == [a, 'A', '']
    assert len(rows('search', 'session', 'private', '0', '50')) == 1
    assert ['usage', 'photos', '8', '1'] in rows('usage', 'session', a, '')
    assert len(rows('locations', 'session', a, 'photos/a')) == 4
    listing = rows('list', 'session', a, 'photos', '0', '1')[0]
    assert listing[5:7] == ['4', '3'] and listing[-1] == hashlib.sha512(data).hexdigest()
    result = rows('compare', 'session')
    assert result[0] == ['total', '3', '12']
    assert ['pair', b, c, '2', '10'] in result
    assert ['bucket', '3', '1', '8'] in result
    assert ['paths', '4', '1', '8'] in result
    assert ['single-outside', '1', '2'] in result
    assert len(rows('pair', 'session', b, c, '0', '100')) == 2
    assert rows('single', 'session', a, '0', '100')[0][2] == 'private2'
    assert rows('compare', 'session', c, a)[0] == ['total', '3', '12']
    run('compare', 'session', a, a, expected=1)
    for name in ('A', 'B', 'C'):
        os.rename(name, name + '.offline')
    assert rows('folder-nodes', 'session', a, '', '0') == [['folder', 'photos']]
    assert not rows('folder-nodes', 'session', a, 'photos', '0')
    run('folder-nodes', 'session', a, '', '0', 'replaced-token', expected=1)
    batch = [a,'photos/a','photos/summer','second','alias','private2','second-output']
    assert rows('impact', 'session', *batch) == [['impact', '2', '10', '1', '10']]
    assert not rows('plan', 'session')
    run('add', 'session', *batch)
    assert len(rows('plan', 'session')) == 2
    run('undo', 'session')
    assert not rows('plan', 'session')
    run('redo', 'session')
    run('move', 'session', 'photos', 'edited')
    run('undo', 'session')
    assert rows('plan', 'session')[0][1] == 'photos/summer'
    run('redo', 'session')
    assert rows('plan', 'session')[0][1] == 'edited/summer'
    run('undo', 'session')
    run('remove', 'session', 'second-output')
    run('undo', 'session')
    assert len(rows('plan', 'session')) == 2
    run('redo', 'session')
    run('add', 'session', a, 'photos/a', 'photos/summer')
    run('add', 'session', c, 'x', 'alias')
    run('add', 'session', b, 'z', 'photos/summer', expected=1)
    run('add', 'session', b, 'z', 'photos/summer/no', expected=1)
    run('add', 'session', b, 'z', '../unsafe', expected=1)
    assert len(rows('plan', 'session')) == 1
    assert rows('plan', 'session')[0][-1] == '4'
    run('execute', 'session', 'output', expected=1)
    run('approve', 'session')
    run('move', 'session', 'photos/summer', 'portraits/today')
    run('preflight', 'session', 'output', expected=1)
    run('approve', 'session')
    run('layout-save', 'session', 'tabs=(A+B)/C')
    assert run('layout-load', 'session') == 'tabs=(A+B)/C'
    run('preflight', 'session', 'output')
    assert not list(Path('output').iterdir())
    first_copy('session', 'output', expected=2)
    assert not Path('output/portraits/today').exists()
    run('execute', 'session', 'unrelated', expected=1)
    assert not list(Path('unrelated').iterdir())
    run('bind', 'session', b, 'B.offline')
    run('execute', 'session', 'output')
    run('execute', 'session', 'output')
    assert Path('output/portraits/today').read_bytes() == data
    assert Path('output/portraits/today').stat().st_mode & 0o777 == 0o640
    assert not Path('output/alias').exists()
    run('archive-verify', 'output')
    run('audit', 'output')
    exported = [json.loads(row) for row in run('export', 'output').splitlines()]
    assert len(exported) == 4
    assert [r['uuid'] for r in exported if r['supplier']] == [b]
    assert [r['uuid'] for r in exported if r['chosen']] == [a]
    run('init', 'other', 'Another project')
    run('attach', 'other', 'A.ccs')
    run('describe', 'other', a, 'Field', 'Outdoor scenes')
    assert rows('status', 'session')[1][2] == 'Field'
    assert rows('status', 'session')[1][11] == 'Outdoor scenes'
    run('exclude', 'other', a, 'photos')
    assert rows('status', 'session')[0][2] == '0'
    run('approve', 'session', expected=1)
    assert not rows('search', 'other', 'photos', '0', '10')
    run('detach', 'other', a)
    assert Path('A.ccs').exists()
    for path in ('session', 'A.ccs', 'B.ccs', 'C.ccs'):
        Path(path).unlink()
    # The archive alone must account for both original names, even when
    # their one shared payload is absent and a restore path already exists.
    archived = Path('output/portraits/today')
    archived.rename('held')
    Path('restore/second').write_bytes(b'preserve this file')
    report = run('restore-check', 'output', a, 'restore', expected=1)
    summary, = [line.split('\t') for line in report.splitlines()
                if line.startswith('restore-summary\t')]
    assert summary[1:8] == ['2', '0', '0', '16', '2', '1', '0'], summary
    assert report.count('restore-issue\t') == 3, report
    run('restore', 'output', a, 'restore', expected=1)
    assert Path('restore/second').read_bytes() == b'preserve this file'
    Path('restore/second').unlink()
    Path('held').rename(archived)
    check = rows('restore-check', 'output', a, 'restore')
    assert not list(Path('restore').iterdir())
    run('restore', 'output', a, 'restore', '--review', '0' * 64, expected=1)
    token = next((r[1] for r in check if r[0] == 'review'), None)
    if token:  # Requires a high-resolution birth time on the working directory.
        run('restore', 'output', a, 'restore', 'second', '--review', token, expected=1)
        Path('restore').rename('saved')
        Path('restore').mkdir()
        run('restore', 'output', a, 'restore', '--review', token, expected=1)
        assert not list(Path('restore').iterdir()) and not list(Path('saved').iterdir())
        Path('restore').rmdir()
        Path('saved').rename('restore')
        run('restore', 'output', a, 'restore', '--review', token)
    else:
        run('restore', 'output', a, 'restore')
    assert Path('restore/photos/a').read_bytes() == Path('restore/second').read_bytes() == data
    print('Offline deduplication, alternate donor, target identity, stale approval and restore passed')


def exact_names():
    Path('names/dir').mkdir(parents=True)
    # Keep the byte-exact check on APFS with an accepted multibyte character.
    suffix = b'\xf0\x9f\x8c\x8d' if sys.platform == 'darwin' else b'\xff'
    name = b'names/dir/100%' + suffix + b'\t\n'
    with open(name, 'wb') as f:
        f.write(b'raw')
    Path('names/dir/one').touch()
    Path('names/dir/two').touch()
    Path('names/dir/sub').mkdir()
    run('init', 'bytes', 'Names')
    source = scan('bytes', 'names')
    assert name[6:] in [unquote_to_bytes(r[2]) for r in rows('list', 'bytes', source, 'dir')]
    run('add', 'bytes', source, 'dir', 'directory')
    assert len(rows('plan', 'bytes')) == 5
    run('remove', 'bytes', 'directory')
    assert not rows('plan', 'bytes')
    run('incremental', 'bytes', source)
    run('verify', 'names.ccs')
    os.rename('names.ccs', 'relocated')
    run('compare', 'bytes', expected=1)
    run('locate', 'bytes', source, 'relocated')
    assert rows('compare', 'bytes')[0] == ['total', '1', '3']
    print('Byte-preserving names, empty entries, incremental refresh and relinking passed')


def scan_recovery():
    import fcntl

    Path('locked/dir').mkdir(parents=True)
    Path('locked/anchor').write_bytes(b'source identity')
    Path('locked/dir/twin').write_bytes(b'old')
    Path('locked/dir/twin2').write_bytes(b'old')
    Path('locked/dir2').write_bytes(b'other')
    run('init', 'pending', 'Pending files')
    source = scan('pending', 'locked')
    with open('locked/dir/twin', 'r+b') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        f.write(b'new')
        f.flush()
        run('refresh', 'pending', source)
        pending = [['pending', '3', 'dir/twin']]
        details = [pending[0] + ['Locked by another process. Close the writer and retry.',
                                'Extended attributes could not be inspected.']]
        assert rows('unverified', 'pending', source, '0', '--details') == details
        assert rows('status', 'pending')[1][22] == '1'
        run('verify', 'locked.ccs')
        assert rows('unverified', 'pending', source, '0') == pending
        run('retry', 'pending', source, 'dir/twin', expected=1)
        assert rows('unverified', 'pending', source, '0') == pending
    with open('locked/dir/twin', 'r+b') as f:
        # POSIX byte-range locks are independent of BSD flock on Linux.
        fcntl.lockf(f, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 1)
        run('refresh', 'pending', source)
        assert rows('unverified', 'pending', source, '0', '--details') == details
    run('retry', 'pending', source, 'anchor', expected=1)
    run('retry', 'pending', source, 'dir/twin', 'dir/twin', expected=1)
    os.rename('locked', 'away')
    run('retry', 'pending', source, 'dir/twin', expected=1)
    assert rows('unverified', 'pending', source, '0') == pending
    assert rows('unverified', 'pending', source, '0', '--details') == details
    os.rename('away', 'locked')
    assert run('retry', 'pending', source, 'dir/twin') == 'verified\t1\t0'
    assert not rows('unverified', 'pending', source, '0')
    assert not rows('unverified', 'pending', source, '0', '--details')
    assert rows('status', 'pending')[1][22] == '0'
    listing = rows('list', 'pending', source, 'dir')
    assert listing[0][-1] == hashlib.sha512(b'new').hexdigest()
    assert listing[1][-1] == hashlib.sha512(b'old').hexdigest()
    run('add', 'pending', source, 'dir/twin', 'saved')
    os.rename('locked', 'away')
    expected = [['impact', '3', '2', '6', '2', '1', 'dir']]
    assert rows('exclusion-impact', 'pending', source, 'dir') == expected
    run('exclude', 'pending', source, 'dir')
    run('include', 'pending', source, 'dir/twin', expected=1)
    run('include', 'pending', source, 'dir')
    assert not rows('exclusions', 'pending', source)
    assert rows('status', 'pending')[1][14] == '0'
    assert [r[2] for r in rows('list', 'pending', source, '')] == ['anchor', 'dir2']
    run('verify', 'locked.ccs')
    os.rename('away', 'locked')
    run('incremental', 'pending', source)
    assert int(rows('status', 'pending')[1][14]) > 0
    assert len(rows('list', 'pending', source, 'dir')) == 2
    run('verify', 'locked.ccs')
    print('Persistent unverified paths, scoped retry and offline exclusion changes passed')


def portable_catalog_links():
    Path('drive/work').mkdir(parents=True)
    Path('drive/work/file').write_text('portable bytes')
    Path('shelf').mkdir()
    run('init', 'primary', 'First')
    uid = scan('primary', 'drive')
    run('init', 'colleague', 'Second', '--catalog', 'drive.ccs')
    run('init', 'unrelated', 'Another project')
    run('add', 'colleague', uid, 'work/file', 'output')
    run('approve', 'colleague')
    run('add', 'primary', uid, 'work/file', 'preserve')
    run('approve', 'primary')
    Path('drive').rename('disconnected')
    before = Path('drive.ccs').read_bytes()
    secondary = Path('colleague').read_bytes()
    review = rows('exclusion-impact', 'primary', uid, 'work', '--projects',
                  'colleague', 'unrelated', 'unavailable')
    assert review[0][5] == '1'
    assert review[1:] == [['project', 'colleague', 'linked', '1', 'Second'],
                          ['project', 'unrelated', 'unlinked'],
                          ['project', 'unavailable', 'unknown']], review
    assert Path('colleague').read_bytes() == secondary
    Path('occupied').write_bytes(b'leave intact')
    Path('link').symlink_to('unused')
    Path('physical/.ccurate').mkdir(parents=True)
    for bad in ('occupied', 'link', 'missing/subpath', 'physical/unsafe.cci'):
        run('move-catalog', 'primary', uid, bad, expected=1)
    assert Path('occupied').read_bytes() == b'leave intact' and not Path('unused').exists()
    assert Path('drive.ccs').read_bytes() == before
    Path('disconnected').rename('drive')
    run('move-catalog', 'primary', uid, 'drive/work/rejected.cci', expected=1)
    assert not Path('drive/work/rejected.cci').exists()
    Path('drive').rename('disconnected')
    run('move-catalog', 'primary', uid, 'shelf/renamed.cci')
    assert not Path('drive.ccs').exists()
    assert Path('shelf/renamed.cci').read_bytes() == before
    assert Path('colleague').read_bytes() == secondary
    assert 'missing' in run('status', 'colleague')
    assert rows('status', 'primary')[0][2] == '1'
    run('locate', 'colleague', uid, 'shelf/renamed.cci')
    assert rows('status', 'colleague')[0][2] == '1'
    assert 'work/file' in run('locations', 'colleague', uid, 'work/file')
    run('attach', 'primary', 'shelf/renamed.cci', expected=1)
    # Even a catalog with a matching UUID and publication can carry a
    # corrupt body. Locating it must leave the entire project intact.
    saved = Path('primary').read_bytes()
    damaged = bytearray(before)
    damaged[-1] ^= 1
    Path('shelf/damaged.cci').write_bytes(damaged)
    run('locate', 'primary', uid, 'shelf/damaged.cci', expected=1)
    assert Path('primary').read_bytes() == saved

    # A successor from another scanner retains the UUID. Reuse an approved
    # donor only while the bytes match, and keep the original approved mode.
    Path('disconnected').rename('drive')
    source = Path('drive/work/file')
    prior_mode = source.stat().st_mode & 0o777
    successor = Path('shelf/successor.cci')
    # Offline description edits must carry native Windows root evidence
    # through a POSIX rewrite. A new POSIX observation replaces it.
    native = bytearray(before)
    evidence = b'WIN1' + (123456789).to_bytes(8, 'little') + uid.encode('ascii')
    native[336:384] = evidence
    native[:32] = hashlib.sha256(native[32:4096]).digest()
    successor.write_bytes(native)
    assert run('init', 'scanner', 'Independent scanner', '--catalog', successor) == uid
    run('describe', 'scanner', uid, 'Scanner copy', 'Rechecked')
    assert successor.read_bytes()[336:384] == evidence
    run('bind', 'scanner', uid, 'drive')
    source.chmod(prior_mode ^ 0o040)
    run('incremental', 'scanner', uid)
    assert successor.read_bytes()[336:384] == bytes(48)
    run('attach', 'primary', successor, expected=1)
    run('locate', 'primary', uid, successor)
    status = rows('status', 'primary')
    assert status[0][2] == '1' and status[1][13] == 'changed', status
    Path('copy').mkdir()
    first_copy('primary', 'copy')
    assert Path('copy/preserve').stat().st_mode & 0o777 == prior_mode
    source.write_bytes(b'changed content')
    run('incremental', 'scanner', uid)
    run('locate', 'colleague', uid, successor)
    assert rows('status', 'colleague')[0][2] == '0'
    assert rows('plan', 'colleague')[0][2] == str(len(b'portable bytes'))
    assert Path('shelf/renamed.cci').read_bytes() == before
    print('Verified offline relocation and same-source successors preserve approved facts')


def path_coverage():
    for source in ('L', 'R'):
        (Path(source) / 'dir').mkdir(parents=True)
        for i in range(300):
            (Path(source) / f'empty{i}').touch()
        (Path(source) / 'common').write_bytes(b'same payload')
    run('init', 'p', 'Coverage')
    left, right = (scan('p', src) for src in ('L', 'R'))

    def covered(source):
        page, *entries = rows('directory', 'p', source, '', '-plan', '', '0', '500')
        assert page[:3] == ['page', '302', '302']
        return {row[2] for row in entries if int(row[7])}

    names = {f'empty{i}' for i in range(0, 300, 2)}
    pairs = [value for name in sorted(names) for value in (name, name)]
    run('add', 'p', left, 'common', 'bytes', 'dir', 'folder', *pairs, 'empty0', 'other')
    assert len(rows('plan', 'p')) == len(names) + 3
    assert covered(left) == names | {'common', 'dir'}
    assert covered(right) == {'common'}
    run('remove', 'p', 'other')
    assert 'empty0' in covered(left)
    run('remove', 'p', 'empty0')
    assert 'empty0' not in covered(left)
    run('undo', 'p')
    assert 'empty0' in covered(left)
    run('redo', 'p')
    assert 'empty0' not in covered(left)
    run('remove', 'p', 'folder')
    assert 'dir' not in covered(left)
    assert covered(right) == {'common'}
    print('Independent path coverage of directories and repeated empty placements passed')


def restore_working_folder():
    """Reconstruct 28 project files when the only manual is filed elsewhere."""
    for name in ('drive/Work', 'archive', 'restore'):
        Path(name).mkdir(parents=True)
    manual = b'one shared manual'
    Path('drive/reference').write_bytes(manual)
    originals = {f'Work/part-{i:02d}': f'Part {i}'.encode() for i in range(27)}
    originals['Work/manual'] = manual
    for name, data in originals.items():
        path = Path('drive', name)
        path.write_bytes(data)
        path.chmod(0o640)
        os.utime(path, (1700000000, 1700000000))
    run('init', 'session', 'Working folder')
    uid = scan('session', 'drive')
    run('add', 'session', uid, 'reference', 'Manuals/guide', 'Work', 'Project')
    run('approve', 'session')
    first_copy('session', 'archive')
    run('restore-preview', 'archive', uid, 'drive/Work', 'Work', expected=1)
    run('restore', 'archive', uid, 'drive/Work', 'Work', expected=1)
    assert not Path('drive/Work/Work').exists()
    Path('drive').rename('offline')
    Path('session').unlink()
    Path('drive.ccs').unlink()
    guide = Path('archive/Manuals/guide')
    assert guide.read_bytes() == manual and not Path('archive/Project/manual').exists()
    assert len(list(Path('archive/Project').iterdir())) == 27
    ledger = Path('archive/.ccurate/archive.ccr')
    original = ledger.read_bytes()

    def preview(expected=0):
        result = run('restore-preview', 'archive', uid, 'restore', 'Work', expected=expected)
        records = [row.split('\t') for row in result.splitlines()]
        summary, = [r for r in records if r[0] == 'restore-summary']
        paths = {r[2]: r for r in records if r[0] == 'restore-path' and r[1] == 'file'}
        assert set(paths) == set(originals) and summary[1] == '28', summary
        assert int(summary[4]) == sum(map(len, originals.values()))
        assert paths['Work/manual'][3] == 'Manuals/guide'
        for name, data in originals.items():
            r = paths[name]
            assert len(r) == 12 and int(r[4]) == len(data) and r[5] == '0640', r
            assert int(r[8]) == 1700000000000000000
        return paths

    assert all(r[9:11] == ['available', 'clear'] for r in preview().values())
    assert not list(Path('restore').iterdir())
    run('restore-preview', 'archive', uid, 'archive/Project', 'Work', expected=1)
    run('restore', 'archive', uid, 'archive/Project', 'Work', expected=1)
    assert not Path('archive/Project/Work').exists()
    guide.rename('held')
    assert preview(1)['Work/manual'][9] != 'available'
    Path('partial').mkdir()
    flags = ['--available-only', '--local-owner', 'archive', uid, 'partial', 'Work']
    review = rows('restore-preview', *flags)
    policy, = [line for line in review if line[0] == 'restore-policy']
    assert policy[2:] == ['1', 'local'] and int(policy[1]) >= 27, policy
    token = next((r[1] for r in review if r[0] == 'review'), None)
    run('restore', *flags, expected=1)
    if token:
        run('restore', *flags[:1], *flags[2:], '--review', token, expected=1)
        Path('held').rename(guide)
        run('restore', *flags, '--review', token, expected=1)
        guide.rename('held')
        assert not list(Path('partial').iterdir())
        run('restore', *flags, '--review', token)
        assert not Path('partial/Work/manual').exists()
        for name, data in originals.items():
            if name != 'Work/manual':
                assert Path('partial', name).read_bytes() == data
    run('restore', 'archive', uid, 'restore', 'Work', expected=1)
    assert not list(Path('restore').iterdir())
    Path('held').rename(guide)
    Path('restore/Work').mkdir()
    collision = Path('restore/Work/part-26')
    collision.write_bytes(b'keep this')
    assert preview(1)['Work/part-26'][10] == 'conflict'
    run('restore', 'archive', uid, 'restore', 'Work', expected=1)
    assert list(Path('restore/Work').iterdir()) == [collision]
    assert collision.read_bytes() == b'keep this'
    collision.unlink()
    Path('restore/Work').rmdir()
    run('restore', 'archive', uid, 'restore', 'Work')
    assert set(os.listdir('restore')) == {'Work'}
    assert len(os.listdir('restore/Work')) == 28
    for name, data in originals.items():
        path = Path('restore', name)
        assert path.read_bytes() == data and path.stat().st_mode & 0o777 == 0o640
        assert path.stat().st_mtime_ns == 1700000000000000000
    assert ledger.read_bytes() == original and guide.read_bytes() == manual
    assert not Path('archive/Project/manual').exists()
    run('audit', 'archive')
    print('Independent 28-file restore with a relocated manual, missing payload and collision passed')


def nested_roots():
    Path('tree/inside').mkdir(parents=True)
    Path('trees').mkdir()
    run('init', 'n', 'Roots')
    ids = [run('scan', 'n', f'{i}.cci', path, path, '') for i, path in
           enumerate(('tree', 'trees', 'tree/inside'))]
    cp = subprocess.run([binary, 'status', 'n'], capture_output=True, check=True, text=True)
    messages = [row for row in cp.stderr.splitlines() if 'Overlapping source roots' in row]
    assert len(messages) == 1 and ids[0] in messages[0] and ids[2] in messages[0], messages
    assert ids[1] not in messages[0]
    print('Nested roots reported without a false match on a common prefix')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        nested_roots()

    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        restore_working_folder()

    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        workflow()
        exact_names()
        scan_recovery()

    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        path_coverage()

    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        portable_catalog_links()
