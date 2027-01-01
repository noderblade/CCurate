"""Offline usage groups count bytes once per group and once per scope."""
import json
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
    b, = run('scan', 'p', 'b.cci', 'b', 'B', '')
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
    def project(mode, expression='', *bucket, flag='--report', expected=0):
        return run('usage-groups', 'p', '--all', '', mode, '0', '10', flag, expression,
                   *bucket, expected=expected)

    assert project('extension') == [
        'totals\t32\t8\t16\t3\t0\t16\t12\t0', 'bucket\t.txt\t15\t3\t11\t4\t7\t0',
        'bucket\tNo extension\t9\t3\t9\t0\t5\t0', 'bucket\t.jpg\t8\t2\t4\t4\t0\t0']
    assert project('extension', '', '.jpg') == photos
    assert f'match\t{b}\tshared\t4' in project('extension', '', 'No extension')
    shared = '? year:2000 sources:2 plan:in'
    assert project('year', shared) == [
        'totals\t20\t5\t4\t1\t0\t16\t0\t0', 'bucket\t2000\t20\t5\t4\t16\t0\t0']
    assert project('source', shared) == [
        'totals\t20\t5\t4\t2\t0\t16\t0\t0', f'bucket\t{a}\t16\t4\t4\t12\t0\t0',
        f'bucket\t{b}\t4\t1\t4\t0\t0\t0']
    assert project('source', shared, b) == [f'match\t{b}\tshared\t4']
    alone = '? year:1999 sources:1 plan:out'
    assert project('copies', alone) == [
        'totals\t5\t1\t5\t1\t0\t0\t5\t0', 'bucket\t1 source\t5\t1\t5\t0\t5\t0']
    assert project('copies', alone, '1 source') == [f'match\t{a}\ttree/sub/.hidden\t5']
    assert project('folder', shared) == [
        'totals\t20\t5\t4\t3\t0\t16\t0\t0', f'bucket\t{a}/tree\t12\t3\t4\t8\t0\t0',
        *sorted([f'bucket\t{a}/tree/sub\t4\t1\t4\t0\t0\t0', f'bucket\t{b}/\t4\t1\t4\t0\t0\t0'])]
    assert project('folder', shared, f'{b}/') == [f'match\t{b}\tshared\t4']
    child = ('extension', '0', '10', '--report', '', '--children')
    assert usage(*child, 'ub')[0] == 'totals\t9\t2\t9\t2\t0\t0\t5\t0'
    assert usage(*child, 'ub', '.jpg') == [f'match\t{a}\ttree/sub/photo.jpg\t4']
    assert usage(*child, 'photo', '.jpg') == [f'match\t{a}\ttree/photo.JPG\t4']
    def scoped(*scope, mode='extension', bucket='', focus='-', folder='', flag='all',
               expected=0):
        return run('usage-groups', 'p', '--scope', focus, folder, mode, '0', '10',
                   flag, bucket, *scope, expected=expected)

    assert scoped('sources', a, b) == project('extension')
    assert scoped('sources', a, b, focus=a, folder='tree') == report
    assert scoped('sources', b, focus=a, expected=1) == []
    assert scoped('sources', a, a, expected=1) == []
    assert scoped('selection', a, 'tree', a, 'tree/sub') == report
    mixed = ('selection', a, 'tree/sub', b, 'shared')
    assert scoped(*mixed, mode='copies')[0] == 'totals\t13\t3\t9\t2\t0\t4\t5\t0'
    assert scoped(*mixed, bucket='.jpg') == [f'match\t{a}\ttree/sub/photo.jpg\t4']
    assert scoped('plan', bucket='No extension') == [f'match\t{a}\tone\t4']
    assert scoped('plan', mode='status')[1] == 'bucket\tVerified and planned\t4\t1\t4\t0\t0\t0'
    assert scoped('plan', flag='eligible', expected=1) == []
    pair = ('compared', 'pair', a, b)
    assert scoped(*pair, mode='source')[1] == f'bucket\t{a}\t4\t1\t4\t0\t0\t0'
    assert scoped('compared', 'groups', 'sources', '2', b, a, mode='source')[1] == (
        f'bucket\t{b}\t4\t1\t4\t0\t0\t0')
    all_but_one = ('matches', '--except', '1', f'{a}:tree/photo.JPG',
                   'directory', a, 'tree', '', 'all')
    assert scoped(*all_but_one)[0] == 'totals\t17\t5\t9\t3\t0\t8\t5\t0'
    assert scoped(*all_but_one, focus=a, folder='tree/sub') == usage(*child, 'ub')
    assert scoped('matches', '--except', '1', f'{a}:tree/photo.JPG',
                  'search', '? ext:jpg', bucket='.jpg') == [f'match\t{a}\ttree/sub/photo.jpg\t4']
    for scope in (mixed, ('plan',), pair, all_but_one, ('sources', a, b)):
        rows = [json.loads(line) for line in run('report', 'p', 'jsonl', '--usage-scope',
                                               '-', '', 'extension', 'distinct', 'all', '', *scope)]
        assert rows[0]['type'] == 'scope'
        if scope == all_but_one:
            assert 'tree/photo.JPG' not in str(rows)
        measured = scoped(*scope)[0].split('\t')
        tree = run('usage', 'p', '--tree', '2', 'bytes', 'all', '-', scope[0], '-', '',
                   *scope[1:])[0].split('\t')
        assert measured[1:4] == tree[1:4] == [str(rows[-1][k]) for k in
                                              ('logical_bytes', 'files', 'bytes')], rows[-1]
        assert int(measured[2]) == sum(row['type'] == 'selection' for row in rows)
    partial = [json.loads(line) for line in run('report', 'p', 'jsonl', '--usage-scope',
                                              '-', '', 'extension', 'files', 'all', '.jpg', *mixed)]
    assert [row['path'] for row in partial if row['type'] == 'selection'] == [
        'tree/sub/photo.jpg']

    run('reject', 'p', a, 'tree/sub', 'on')
    assert project('copies', alone, flag='--eligible-report') == [
        'totals\t0\t0\t0\t0\t0\t0\t0\t0']
    assert project('extension', shared, '.jpg', flag='--eligible-report') == [
        f'match\t{a}\ttree/photo.JPG\t4']
    assert usage('extension', '0', '10', '--eligible-report', shared, '.jpg') == [
        f'match\t{a}\ttree/photo.JPG\t4']
    assert project('status', shared)[1:] == [
        'bucket\tVerified and planned\t20\t5\t4\t16\t0\t0']
    project('year', '? year:invalid', expected=1)
    run('usage-groups', 'p', '--all', 'tree', 'source', expected=1)
    Path('b.cci').rename('tucked-away')
    assert scoped('sources', a, focus=a, folder='tree') == report
    assert scoped('selection', a, 'tree') == report
    usage('copies', expected=1)
    project('source', expected=1)
    assert usage('extension')[0] == totals
    print('Offline grouped usage, distinct totals and paginated drill-down passed.')
