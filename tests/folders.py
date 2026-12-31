"""Independent offline folder comparisons. No source media is available."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


def run(*args, expected=0):
    cp = subprocess.run([exe, args[0], 'p', *args[1:]], capture_output=True,
                        text=True, timeout=30)
    assert cp.returncode == expected, (args, cp)
    return [line.split('\t') for line in cp.stdout.splitlines()]


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('A/ref', 'A/left/vacant', 'B/target', 'B/right/vacant',
                   'C/partial', 'B/target2', 'B/backup/deep'):
        Path(folder).mkdir(parents=True)
    for i in range(10):
        data = bytes([i]) * (i + 1)
        Path(f'A/ref/original{i}').write_bytes(data)
        if i < 9:
            Path(f'B/target/other{i}').write_bytes(data)
        else:
            Path('C/partial/only').write_bytes(data)
    Path('B/target/extra1').write_bytes(b'1234')
    Path('B/target/extra2').write_bytes(b'5678')
    Path('B/target2/duplicate').write_bytes(b'\0')
    Path('B/backup/deep/duplicate').write_bytes(b'\0')
    for subdir in ('first', 'middle-empty', 'last/deep'):
        Path('A/depth', subdir).mkdir(parents=True)
    Path('A/depth/first/image').write_bytes(b'\0')
    Path('A/depth/last/deep/image').write_bytes(b'\0')
    for folder in ('A/left', 'B/right'):
        Path(folder, 'same').write_text('same bytes')
        Path(folder, 'marker').touch()
        Path(folder, 'conflict').write_text(folder)
    Path('A/left/before').write_text('same bytes')
    Path('B/right/after').write_text('same bytes')
    os.utime('A/left/before', (1000000000, 1000000000))
    os.utime('B/right/after', (1100000000, 1100000000))
    Path('A/left/before2').write_text('same bytes')
    Path('A/left/zero').touch()
    Path('B/right/another-zero').touch()
    Path('A/left/link').symlink_to('before')
    Path('B/right/skipped').write_bytes(b'not in scope')
    run('init', 'Compare')
    a, b, c = [run('scan', s + '.cci', s, s, '', *(['right/skipped'] if s == 'B' else []))[0][0]
               for s in 'ABC']
    for s in 'ABC':
        Path(s).rename(s + '-offline')
    before = Path('p').read_bytes()

    reference, *ranking = run('folder-rank', a, 'ref', '0', '100')
    assert reference == ['reference', '10', '55', '0', str(len(ranking))], reference
    assert ranking[0] == ['candidate', b, 'target', '9', '45', '11', '53', '0'], ranking
    assert ['candidate', c, 'partial', '1', '10', '1', '10', '0'] in ranking
    for folder in ('backup', 'backup/deep', 'target2'):
        assert ['candidate', b, folder, '1', '1', '1', '1', '0'] in ranking
    assert ['candidate', b, '', '9', '45'] in [r[:5] for r in ranking]
    assert run('folder-rank', a, 'ref', '1', '1') == [reference, ranking[1]]
    summary, *details = run('folder-diff', a, 'ref', b, 'target', '0', '100')
    assert summary == ['summary', '10', '11', '9', '55', '53', '45',
                       '10', '11', '0', '0', '12'], summary
    assert sum(r[1] == 'renamed' for r in details) == 9
    assert sum(r[1] == 'missing' for r in details) == 1
    assert sum(r[1] == 'extra' for r in details) == 2

    args = ['folder-diff', a, 'left', b, 'right']
    summary, *details = run(*args, '0', '100')
    assert summary[1:4] == ['2', '2', '1'], summary
    assert summary[7:] == ['8', '6', '3', '2', str(len(details))], summary
    by_path = {r[2] or r[3]: r for r in details}
    assert by_path['same'][1] == 'same'
    assert by_path['conflict'][1] == 'conflict'
    assert by_path['marker'][1] == 'same'
    assert by_path['link'][1] == 'unknown'
    assert by_path['vacant'][1] == 'same'
    assert by_path['before'][1:4] == ['renamed', 'before', 'after']
    assert by_path['before'][6:] == ['1000000000000000000', '1100000000000000000', '1']
    assert by_path['before2'][1] == 'missing'
    assert by_path['zero'][1] == 'missing'
    assert by_path['another-zero'][1] == 'extra'
    assert run(*args, '1', '3') == [summary, *details[1:4]]
    assert run(*args, '0', '0') == [summary]
    assert run('folder-diff', a, '', a, '', '0', '0')[0][1:4] == ['12', '12', '12']
    nested = run('folder-diff', a, 'depth', b, 'backup', '0', '100')
    assert nested[0][1:10] == ['1', '1', '1', '1', '1', '1', '6', '2', '0'], nested
    run('folder-rank', a, '../bad', '0', '1', expected=1)
    run('folder-diff', a, 'left/same', b, '', '0', '0', expected=1)
    Path('C.cci').rename('C-away')
    run('folder-rank', a, 'left', '0', '1', expected=1)
    assert run(*args, '0', '100') == [summary, *details]
    assert Path('p').read_bytes() == before
    os.chdir('/')
print('Offline candidate ranking, independent coverage, renames, metadata and conflicts passed')
