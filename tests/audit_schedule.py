"""Audit history is local, scoped and opt-in. All test files are disposable."""
from pathlib import Path
import os
import tempfile

from system import first_copy, run, scan


def rows(*args, expected=0):
    return [line.split("\t") for line in run(*args, expected=expected).splitlines()]


def check_state():
    Path('A').mkdir()
    Path('out').mkdir()
    Path('other').mkdir()
    Path('A/first').write_bytes(b'1234')
    Path('A/second').write_bytes(b'5')
    Path('A/third').write_bytes(b'678')
    run('init', 'p', 'Checks')
    source = scan('p', 'A')
    run('add', 'p', source, 'first', 'photos/one%', 'second', 'photos2/two')
    run('approve', 'p')
    first_copy('p', 'out')
    ledger = Path('out/.ccurate/archive.ccr')
    original = ledger.read_bytes()
    run('audit-status', 'calendar', expected=1)
    run('audit-plan', 'out/local', 'out', '5', expected=1)
    run('audit-plan', 'A/local', 'out', '5', expected=1)
    assert not Path('out/local').exists() and not Path('A/local').exists()
    for days in ('0', '36501', '-1', 'no'):
        run('audit-plan', 'bad', 'out', days, expected=1)
    run('audit-plan', 'bad', 'out', '5', '../unsafe', expected=1)
    run('audit-plan', 'bad', 'out', '5', 'none', expected=1)
    assert not Path('bad').exists()
    planned = rows('audit-plan', 'calendar', 'out', '7')
    assert planned[0][0] == 'schedule' and len(planned[0][1]) == 36
    assert planned[0][2:] == ['7', '', '2', '2', '0', '0', '0']
    assert planned[1][1:] == ['photos/one%25', 'due', '0', '0', '0', '4']
    assert planned[2][1:] == ['photos2/two', 'due', '0', '0', '0', '1']
    assert rows('audit-status', 'calendar', '1', '1') == [planned[0], planned[2]]
    assert rows('audit-status', 'calendar', '0', '0') == planned[:1]
    initial = rows('audit-status', 'calendar', '1', '1', 'attention')
    assert initial[1][:2] == ['run', 'configured'] and initial[1][9:] == ['2', '0', '0', '0', '0', '0']
    assert initial[2][1:3] == ['photos2/two', 'due']
    assert len(rows('audit-status', 'calendar', '0', '100', 'upcoming')) == 2
    prior = Path('calendar').read_bytes()
    run('audit-status', 'calendar', '0', '10', 'unknown', expected=1)
    for invalid in ('photos', '../outside', 'missing', ''):
        run('audit-run', 'calendar', 'out', 'path', invalid, expected=1)
    run('audit', 'out')
    run('verify-migration', 'p', 'out')
    run('audit-plan', 'calendar', 'out', '7', 'photos', expected=1)
    run('audit-run', 'calendar', 'other', expected=1)
    run('audit-run', 'calendar', 'out', 'auto', expected=1)
    assert Path('calendar').read_bytes() == prior
    Path('out').rename('offline')
    run('audit-run', 'calendar', 'out', expected=1)
    assert rows('audit-status', 'calendar') == planned
    Path('offline').rename('out')
    verified = rows('audit-run', 'calendar', 'out')
    assert verified[0][4:] == ['2', '0', '0', '0', '2']
    assert verified[1][2] == 'verified' and verified[1][3] == verified[1][4]
    assert int(verified[1][5]) == int(verified[1][3]) + 7 * 86400
    complete = rows('audit-status', 'calendar', '0', '100', 'all')[1]
    assert int(complete[3]) > 0 and complete[13:] == [complete[3], complete[3]]
    assert rows('audit-run', 'calendar', 'out', 'due') == verified
    upcoming = rows('audit-status', 'calendar', '0', '100', 'upcoming')
    assert upcoming[1][13:] == complete[13:] and upcoming[1][4] == '0'
    assert [r[:7] for r in upcoming[2:]] == verified[1:]
    scoped = rows('audit-plan', 'subset', 'out', '2', 'photos')
    assert len(scoped) == 2 and scoped[0][3:5] == ['photos', '1']
    changed = rows('audit-plan', 'calendar', 'out', '1')
    assert changed[1][3] == verified[1][3]
    assert int(changed[1][5]) == int(verified[1][3]) + 86400
    path = Path('out/photos/one%')
    st = path.stat()
    path.write_bytes(b'4321')
    result = rows('audit-run', 'calendar', 'out', 'all', expected=2)
    assert result[0][4:] == ['2', '0', '1', '0', '1']
    assert result[1][2:4] == ['failed', verified[1][3]]
    assert result == rows('audit-status', 'calendar')
    detail = rows('audit-status', 'calendar', '0', '100', 'failed')
    assert len(detail) == 3 and detail[0] == result[0]
    assert detail[1][:2] == ['run', 'all']
    assert detail[1][4:10] == ['2', '2', '1', '0', '0', '1']
    assert detail[1][10:13] == [result[2][5], '2', min(result[1][3], result[2][3])]
    assert detail[1][13:] == complete[13:]
    assert rows('audit-status', 'calendar', '0', '100', 'upcoming')[2][1] == 'photos2/two'
    assert detail[2][:7] == result[1] and detail[2][7:9] == ['content', verified[1][3]]
    assert rows('audit-status', 'calendar', '0', '100', 'verified')[2][:7] == result[2]
    assert path.read_bytes() == b'4321' and ledger.read_bytes() == original
    path.write_bytes(b'1234')
    os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))
    path.chmod(st.st_mode ^ 0o100)
    single = rows('audit-run', 'calendar', 'out', 'path', 'photos/one%', expected=2)
    assert single[2] == result[2]
    detail = rows('audit-status', 'calendar', '0', '1', 'attention')
    assert detail[1][:2] == ['run', 'path'] and detail[1][4:6] == ['1', '1']
    assert detail[2][7:9] == ['metadata', single[1][4]]
    assert detail[2][3] == verified[1][3]
    path.chmod(st.st_mode)
    retry = rows('audit-run', 'calendar', 'out', 'due')
    assert retry[1][2] == 'verified'
    assert retry[2] == result[2]
    assert len(rows('audit-status', 'calendar', '0', '1', 'attention')) == 2
    path.rename('away')
    rows('audit-run', 'calendar', 'out', 'path', 'photos/one%', expected=2)
    assert rows('audit-status', 'calendar', '0', '1', 'failed')[2][7] == 'inaccessible'
    Path('away').rename(path)
    retry = rows('audit-run', 'calendar', 'out', 'path', 'photos/one%')
    assert retry[1][2] == 'verified' and retry[2] == result[2]
    # A partial retry can make all individual items current, but cannot
    # claim another successful pass over the entire scope.
    upcoming = rows('audit-status', 'calendar', '0', '100', 'upcoming')
    assert upcoming[1][13:] == complete[13:]
    assert upcoming[2:] == sorted(upcoming[2:], key=lambda r: (int(r[5]), int(r[9])))
    assert rows('audit-status', 'calendar', '1', '1', 'upcoming')[2:] == upcoming[3:]
    # Appending archive operations must retain previous observations.
    run('add', 'p', source, 'third', 'extra')
    run('approve', 'p')
    run('execute', 'p', 'out')
    extended = rows('audit-run', 'calendar', 'out', 'due')
    assert extended[0][4:] == ['3', '0', '0', '0', '3']
    assert extended[1:3] == retry[1:]
    assert extended[3][1:3] == ['extra', 'verified']
    assert rows('audit-status', 'calendar', '0', '0', 'all')[1][13:] == ['0', '0']
    path.chmod(st.st_mode ^ 0o100)
    rows('audit-run', 'calendar', 'out', 'all', expected=2)
    read = rows('audit-status', 'calendar', '0', '0', 'all')[1]
    assert read[13] == '0' and read[14] == read[3] and int(read[14]) > 0
    path.chmod(st.st_mode)
    rows('audit-run', 'calendar', 'out', 'all')
    read = rows('audit-status', 'calendar', '0', '0', 'all')[1]
    assert read[13:] == [read[3], read[3]]
    assert rows('audit-run', 'subset', 'out')[0][4:] == ['1', '0', '0', '0', '1']
    Path('alias').symlink_to('calendar')
    run('audit-plan', 'alias', 'out', '2', expected=1)
    Path('foreign').write_bytes(b'nonempty')
    run('audit-plan', 'foreign', 'out', '1', expected=1)
    assert Path('foreign').read_bytes() == b'nonempty'
    damaged = bytearray(Path('calendar').read_bytes())
    damaged[42] ^= 1
    Path('calendar').write_bytes(damaged)
    run('audit-status', 'calendar', expected=1)
    run('audit-run', 'calendar', 'out', expected=1)
    run('audit-plan', 'calendar', 'out', '3', expected=1)
    assert Path('calendar').read_bytes() == damaged


def skipped():
    Path('d').mkdir()
    Path('d/tree').mkdir()
    Path('d/tree/item').write_bytes(b'payload')
    Path('out').mkdir()
    run('init', 'p', 'Pending')
    source = scan('p', 'd')
    run('add', 'p', source, 'tree', 'tree')
    run('approve', 'p')
    Path('d').rename('offline')
    first_copy('p', 'out', expected=2)
    run('audit-plan', 'schedule', 'out', '3')
    report = rows('audit-run', 'schedule', 'out', expected=2)
    assert report[1][2] == 'skipped' and report[0][4:] == ['1', '0', '0', '1', '0']
    assert rows('audit-status', 'schedule', '0', '1', 'skipped')[2][7] == 'pending'
    Path('offline').rename('d')
    run('execute', 'p', 'out')
    report = rows('audit-run', 'schedule', 'out', 'due')
    assert report[0][4:] == ['2', '0', '0', '0', '2']


for exercise in (check_state, skipped):
    start = os.getcwd()
    with tempfile.TemporaryDirectory() as work:
        try:
            os.chdir(work)
            exercise()
        finally:
            os.chdir(start)
print('Explicit local schedules, retry, offline checks, extension and integrity passed')
