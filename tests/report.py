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
    preview = run('report', 'p', 'preview').splitlines()
    assert preview[-2:] == ['coverage\t1\t522\t4\t1\t2\t0',
                            'summary\t525\t1053\t1045\t0\t\t1041']
    assert len(preview) <= 7
    preview = run('report', 'p', 'preview', '--search', '? path:file plan:out').splitlines()
    assert len(preview) == 7 and preview[0] == f'example\t{a}\tfile0'
    assert preview[-1] == 'summary\t520\t1040\t1040\t0\t\t1040'
    preview = run('report', 'p', 'preview', '--mixed', a, 'alias', b, 'other').splitlines()
    assert preview[:2] == [f'example\t{a}\talias', f'example\t{b}\tother']
    assert preview[-1] == 'summary\t2\t8\t4\t0\t\t0'
    preview = run('report', 'p', 'preview', '--groups', 'sources', '1', a, b).splitlines()
    assert len(preview) == 7 and preview[-1] == 'summary\t521\t1041\t1041\t0\t\t1041'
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
    # Symbolic marks use the same path semantics as small explicit selections.
    folder = ('--matches', 'directory', a, '', 'file', 'all')
    stream = rows(*folder)
    assert stream[0]['value'] == 'file' and stream[0]['uuid'] == a
    assert {r['path'] for r in stream if r['type'] == 'selection'} == {
        f'file{i}' for i in range(520)}
    assert stream[-1]['logical_bytes'] == stream[-1]['bytes'] == 1040
    assert run('report', 'p', 'preview', *folder).splitlines()[-1] == (
        'summary\t520\t1040\t1040\t0\t\t1040')
    all_rows = rows('--matches', 'directory', a, '', '', 'all')
    assert all_rows[-1] == rows(a)[-1]
    pending = rows('--matches', 'directory', a, '', '', 'eligible')
    assert not pending[-1]['covered_groups'] and pending[-1]['bytes'] == 1040
    pair = rows('--matches', 'pair', b, a)
    assert pair[-2]['uuid'] == b and pair[-2]['path'] == 'other'
    assert pair[-1]['logical_bytes'] == pair[-1]['covered_bytes'] == 4
    assert rows('--matches', 'single', b)[-1]['bytes'] == 1
    assert rows('--matches', 'content')[-1]['files'] == 522
    exact = rows('--matches', 'groups', 'only', f'{a},{b}')
    assert exact[-1]['logical_bytes'] == exact[-1]['bytes'] == 4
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
                 ('--groups', 'sources', '0'), ('--matches', 'directory', b),
                 ('--matches', 'pair', a, a), ('--matches', 'content', b),
                 ('--matches', 'directory', b, '', '', 'invalid')]:
        run('report', 'p', 'jsonl', *args, expected=1)
    # Reports reuse the chart expression and member projection across all pages.
    usage = ('--usage', '--all', '', 'source', 'distinct', 'all', '? size:1..', '')
    chart = rows(*usage)
    assert chart[0]['grouping'] == 'source' and chart[0]['measure'] == 'distinct'
    assert chart[0]['value'] == '? size:1..' and chart[0]['units'] == 'bytes'
    members = [r for r in chart if r['type'] == 'selection']
    assert len(members) == 524 and all(r['bucket'] == r['uuid'] for r in members)
    assert {r['path'] for r in members} == ({name, 'alias', 'other', 'private'} |
                                             {f'file{i}' for i in range(520)})
    assert all(r['availability'] == 'offline' and r['verification'] == 'indexed SHA-512'
               for r in members)
    assert chart[-1]['bytes'] == 1045 and chart[-1]['covered_bytes'] == 4
    assert chart[-1]['repeated_bytes'] == 8 and chart[-1]['potential_growth'] == 1041
    assert chart[-1]['unverified_bytes'] == 0 and chart[-1]['files'] == 524
    assert sum(r['bytes'] for r in chart if r['type'] == 'bucket') == 1049
    preview = run('report', 'p', 'preview', *usage).splitlines()
    assert len(preview) == 6 and preview[-1] == 'summary\t524\t1053\t1045\t0\t0\t1041'
    selected = rows(*usage, b)
    assert selected[-1]['files'] == 2 and selected[-1]['sources'] == 1
    assert selected[-1]['covered_groups'] == 1 and selected[-1]['potential_growth'] == 1
    assert selected[0]['bucket'] == b and a not in str(selected)
    assert {r['path'] for r in selected if r['type'] == 'selection'} == {'other', 'private'}
    chart_csv = list(csv.DictReader(io.StringIO(run('report', 'p', 'csv', *usage))))
    assert len(chart_csv) == len(chart) and chart_csv[-1]['repeated_bytes'] == '8'
    assert all(not field.lstrip().startswith(('=', '+', '-', '@'))
               for row in chart_csv for field in row.values())
    chart_html = run('report', 'p', 'html', *usage)
    assert '<script>' not in chart_html and '&lt;script&gt;' in chart_html
    assert 'file519' in chart_html and 'potential_growth' in chart_html
    narrow = rows('--usage', a, '', 'copies', 'files', 'eligible', '? plan:out', 'file51')
    assert narrow[-1]['files'] == 11 and narrow[-1]['bytes'] == 22
    assert narrow[0]['child_filter'] == 'file51' and narrow[0]['status'] == 'eligible'
    for bad in [usage[:-1], (*usage[:4], 'bad', *usage[5:]), (*usage[:-1], 'wrong child')]:
        run('report', 'p', 'jsonl', *bad, expected=1)
    assert [Path(f).read_bytes() for f in ('p', 'a.cci', 'b.cci')] == before
    Path('a.cci').rename('missing')
    run('report', 'p', 'jsonl', expected=1)
    assert rows(b)[-1]['groups'] == 2
    assert rows('--matches', 'directory', b, '', '', 'all')[-1]['groups'] == 2
    run('report', 'p', 'jsonl', '--matches', 'single', b, expected=1)
    os.chdir('/')
print('Project reports, filtered totals across pages, explicit selection and escaping passed')
