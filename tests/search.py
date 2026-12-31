"""Literal and compound global searches use the full offline project."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


def run(*args, expected=0):
    proc = subprocess.run([exe, *args], text=True, capture_output=True, timeout=60)
    assert proc.returncode == expected, (args, proc)
    return proc.stdout.rstrip('\n')


def search(query, offset=0, limit=5000):
    return [r.split('\t') for r in run('search', 'p', query, str(offset), str(limit)).splitlines()]


def report(query):
    return [json.loads(r) for r in run('report', 'p', 'jsonl', '--search', query).splitlines()]


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('a', 'b', 'a/Summer trip'):
        Path(folder).mkdir()
    first = 'Summer trip/Baltic.RAW'
    Path('a', first).write_bytes(b'x' * 1024)
    t = datetime(2012, 2, 29, 23, 59, 59, tzinfo=timezone.utc).timestamp()
    os.utime(Path('a', first), (t, t))
    Path('a/Summer trip/shared.cr2').write_bytes(b'shared')
    Path('a/twin').write_bytes(b'shared')
    Path('b/other').write_bytes(b'shared')
    Path('a/? file').touch()
    Path('b/empty').touch()
    Path('b/quote"and\\slash%').write_bytes(b'q')
    Path('b/link').symlink_to('other')
    if sys.platform.startswith('linux'):
        with open(b'b/invalid\xff', 'wb') as out:
            out.write(b'raw')
    for i in range(4100):
        Path(f'a/file{i:04}.bin').write_bytes(i.to_bytes(4, 'little'))
    for i in (0, 4095, 4096, 4099):
        Path(f'b/mirror{i:04}.dat').write_bytes(i.to_bytes(4, 'little'))
    run('init', 'p', 'Search project')
    a = run('scan', 'p', 'a.cci', 'a', 'Drive A', '')
    b = run('scan', 'p', 'b.cci', 'b', 'Drive B', '')
    run('add', 'p', b, 'other', 'deduplicated')
    run('review', 'p', a, first, 'on')
    run('reject', 'p', a, 'twin', 'on')
    before = Path('p').read_bytes()
    Path('a').rename('offline')
    Path('b').rename('offline-b')
    assert search('summer TRIP/baltic') == [['match', a, first, '1024']]
    assert search('?? file') == [['match', a, '? file', '0']]
    assert search('? name:summer kind:file') == []
    query = '? source:"Drive A" path:"summer trip/" ext:raw,cr2 size:1KiB.. year:2008..2015 sources:1 plan:out'
    assert search(query)[0][1:9] == [a, first, '1024', '1', '1', '0', '1', 'file']
    assert search('? status:reviewed date:2012-02-29')[0][2] == first
    assert not search('? status:reviewed date:2012-03-01..')
    assert search('? source:' + a + ' kind:dir')[0][2] == 'Summer trip'
    assert search('? kind:link')[0][2] == 'link'
    assert not search('? status:unverified')
    assert len(search('? status:empty plan:out')) == 2
    assert len(search('? plan:in paths:3 sources:2 status:verified')) == 3
    assert search('? status:rejected')[0][2:7] == ['twin', '6', '3', '2', '1']
    assert search(r'? name:quote\"and\\slash%')[0][2] == 'quote"and\\slash%25'
    if sys.platform.startswith('linux'):
        assert search(r'? name:\xFF')[0][2] == 'invalid%FF'
    broad = f'? source:{a} ext:bin sources:2 paths:2'
    assert [r[2] for r in search(broad)] == [
        'file0000.bin', 'file4095.bin', 'file4096.bin', 'file4099.bin']
    assert search(broad, 2, 1) == search(broad)[2:3]
    assert len(search('? ext:bin sources:1')) == 4096
    result = report(f'? source:{a} ext:bin sources:1')
    assert len(result) == 4099 and result[-1]['files'] == 4096
    assert result[-1]['groups'] == 4096 and result[-1]['bytes'] == 16384
    assert b not in str(result)
    total = report('? plan:in')[-1]
    assert total['groups'] == 1 and total['bytes'] == 6 and total['logical_bytes'] == 18
    assert report('summer trip/')[-1]['groups'] == 2
    assert report('? name:absent')[-1]['groups'] == 0
    for bad in ('', 'name:', 'nonexistent:x', 'name:"bad quote', 'name:a name:b',
                r'name:\x00', r'name:\xG1', 'size:..', 'size:2..1', 'size:18446744073709551616',
                'size:99999PiB', 'size:9g', 'plan:maybe', 'kind:thing', 'source:missing',
                'status:none', 'year:2001-02-29', 'date:2014-13-40', 'paths:-1'):
        run('search', 'p', '? ' + bad, '0', '100', expected=1)
    assert before == Path('p').read_bytes()
    Path('b.cci').rename('missing')
    run('search', 'p', '? sources:1', '0', '20', expected=1)
    run('report', 'p', 'jsonl', '--search', query, expected=1)
    os.chdir('/')
print('Compound offline search, project counts, full-result export and literal bytes passed')
