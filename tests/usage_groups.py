"""Offline usage groups count bytes once per group and once per scope."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


def run(*args, expected=0):
    proc = subprocess.run([exe, *args], text=True, capture_output=True, timeout=30)
    assert proc.returncode == expected, (args, proc)
    return proc.stdout.splitlines()


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for name in ('usage', 'usage-groups', 'restore', 'similarity', 'execute', 'gui', 'approve'):
        page = run('help', name)
        assert page == run(name, '--help')
        assert name in page[0] and len(page) < len(run('--help'))
    assert 'reverse-' in ' '.join(run('help', 'usage'))
    assert '--report' in ' '.join(run('help', 'usage-groups'))
    run('help', 'unknown-command', expected=1)
    assert not list(Path('.').iterdir())

    for folder in ('a', 'b', 'a/tree', 'a/tree/sub'):
        Path(folder).mkdir()
    for path in ('a/tree/photo.JPG', 'a/tree/sub/photo.jpg', 'a/tree/a.txt', 'a/tree/b.txt',
                 'b/shared'):
        Path(path).write_bytes(b'copy')
        os.utime(path, (946684800, 946684800))
    Path('a/tree/sub/.hidden').write_bytes(b'other')
    os.utime('a/tree/sub/.hidden', (915148800, 915148800))
    Path('a/tree/.empty').touch()
    os.utime('a/tree/.empty', (946684800, 946684800))
    Path('a/outside.txt').write_bytes(b'outside')
    run('init', 'p', 'Collection')
    a, = run('scan', 'p', 'a.cci', 'a', 'A', '')
    run('scan', 'p', 'b.cci', 'b', 'B', '')
    run('add', 'p', a, 'tree/photo.JPG', 'one')
    Path('a').rename('offline')
    Path('b').rename('detached')

    def usage(*args, expected=0):
        return run('usage-groups', 'p', a, 'tree', *args, expected=expected)

    totals = 'totals\t21\t6\t9\t3\t0'
    assert usage('extension') == [
        totals, 'bucket\t.jpg\t8\t2\t4', 'bucket\t.txt\t8\t2\t4',
        'bucket\tNo extension\t5\t2\t5']
    assert usage('extension', '1', '1') == [totals, 'bucket\t.txt\t8\t2\t4']
    photos = usage('extension', '0', '10', '.jpg')
    assert set(photos) == {f'match\t{a}\ttree/photo.JPG\t4', f'match\t{a}\ttree/sub/photo.jpg\t4'}
    assert usage('extension', '1', '1', '.jpg') == photos[1:]
    assert usage('year')[1:] == ['bucket\t2000\t16\t5\t4', 'bucket\t1999\t5\t1\t5']
    assert usage('created')[0].startswith('totals\t21\t6\t9\t')
    assert usage('size')[1:] == ['bucket\tBelow 1 KiB\t21\t5\t9', 'bucket\tEmpty\t0\t1\t0']
    assert usage('copies')[1:] == [
        'bucket\t2 sources\t16\t4\t4', 'bucket\t1 source\t5\t1\t5',
        'bucket\tEmpty files\t0\t1\t0']
    assert usage('status')[1:] == [
        'bucket\tVerified and planned\t16\t4\t4', 'bucket\tVerified outside plan\t5\t2\t5']
    report = usage('extension', '0', '10', '--report', '')
    assert report[0] == totals + '\t12\t5\t0'
    assert report[1:] == ['bucket\t.jpg\t8\t2\t4\t4\t0\t0', 'bucket\t.txt\t8\t2\t4\t4\t0\t0',
                          'bucket\tNo extension\t5\t2\t5\t0\t5\t0']
    query = '? year:2000..2001 ext:jpg,txt sources:2 plan:in'
    assert usage('year', '0', '10', '--report', query) == [
        'totals\t16\t4\t4\t1\t0\t12\t0\t0', 'bucket\t2000\t16\t4\t4\t12\t0\t0']
    assert usage('extension', '0', '10', '--report', query, '.jpg') == photos
    assert usage('year', '0', '10', '--report', query.replace('in', 'out')) == [
        'totals\t0\t0\t0\t0\t0\t0\t0\t0']
    usage('year', '0', '10', '--report', '? year:invalid', expected=1)
    usage('bogus', expected=1)
    Path('b.cci').rename('tucked-away')
    usage('copies', expected=1)
    assert usage('extension')[0] == totals
    print('Offline grouped usage, distinct totals and paginated drill-down passed.')
