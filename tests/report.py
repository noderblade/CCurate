"""Offline export of selected catalogs, filtered groups and explicit paths."""
import csv
import io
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
    return proc.stdout


def rows(*scope):
    return [json.loads(row) for row in run('report', 'p', 'jsonl', *scope).splitlines()]


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('a', 'b'):
        Path(folder).mkdir()
    name = '=A,"<script>ę\n'
    Path('a', name).write_bytes(b'copy')
    Path('a/alias').write_bytes(b'copy')
    Path('a/empty').touch()
    Path('b/other').write_bytes(b'copy')
    Path('b/private').write_bytes(b'b')
    for i in range(520):
        Path(f'a/file{i}').write_bytes(i.to_bytes(2, 'little'))
    run('init', 'p', '=demo<script>')
    a = run('scan', 'p', 'a.cci', 'a', ' +A', '').strip()
    b = run('scan', 'p', 'b.cci', 'b', 'B', '').strip()
    run('add', 'p', a, name, '-result')
    run('approve', 'p')
    before = [Path(f).read_bytes() for f in ('p', 'a.cci', 'b.cci')]
    Path('a').rename('offline')
    Path('b').rename('offline-b')
    report = rows()
    assert report[0]['filter'] == 'project' and report[0]['utc'].endswith('Z')
    assert report[0]['units'] == 'bytes'
    assert report[0]['verification'] == 'indexed facts only, live bytes and copies unchecked'
    for row in (r for r in report if r['type'] == 'source'):
        assert row['scanned_utc'].endswith('Z')
        assert row['verification'] == 'indexed SHA-512'
        assert row['availability'] == 'offline'
        assert row['metadata_partial'] == 0
    assert next(r for r in report if r['type'] == 'plan')['verification'] == 'plan only, copy unknown'
    total = report[-1]
    assert (total['groups'], total['bytes'], total['files']) == (522, 1045, 525)
    assert (total['covered_groups'], total['covered_bytes'], total['empty']) == (1, 4, 1)
    assert total['logical_bytes'] == 1053
    assert {r['path'] for r in report if r['type'] == 'alias'} == {'alias', 'other'}
    assert next(r for r in report if r['type'] == 'plan')['path'] == name
    scoped = rows(a)
    assert scoped[-1]['groups'] == 521 and scoped[-1]['bytes'] == 1044
    assert b not in str(scoped) and 'other' not in str(scoped)
    selected = rows('--paths', a, 'alias', name, 'empty')
    assert selected[-1]['groups'] == 1 and selected[-1]['logical_bytes'] == 8
    assert 'file0' not in str(selected)
    assert all(r['verification'] == 'indexed SHA-512' for r in selected if r['type'] == 'selection')
    assert all('metadata_partial' not in r for r in selected)
    filtered = rows('--groups', 'sources', '1', a, b)
    matches = [r for r in filtered if r['type'] == 'group']
    assert len(matches) == filtered[-1]['groups'] == 521
    assert sum(r['logical_bytes'] for r in matches) == filtered[-1]['bytes'] == 1041
    assert filtered[-1]['covered_groups'] == 0
    shared = rows('--groups', 'only', f'{a},{b}')
    assert shared[-1]['files'] == 3
    assert shared[-2]['bytes'] == 4 and shared[-2]['logical_bytes'] == 12
    data = list(csv.DictReader(io.StringIO(run('report', 'p', 'csv'))))
    assert data[-1]['bytes'] == '1045'
    assert all(not field.lstrip().startswith(('=', '+', '-', '@'))
               for row in data for field in row.values())
    html = run('report', 'p', 'html')
    assert '<script>' not in html and '&lt;script&gt;' in html and 'ę' in html
    for args in [(a, a), ('--paths', a, 'x'), ('--paths', a, 'alias', 'alias'),
                 ('--groups', 'sources', '0')]:
        run('report', 'p', 'jsonl', *args, expected=1)
    assert [Path(f).read_bytes() for f in ('p', 'a.cci', 'b.cci')] == before
    Path('a.cci').rename('missing')
    run('report', 'p', 'jsonl', expected=1)
    assert rows(b)[-1]['groups'] == 2
    os.chdir('/')
print('Project reports, filtered totals across pages, explicit selection and escaping passed')
