"""A stable correction is a proposal. Only an explicit edit changes the plan."""
import os
from pathlib import Path
import tempfile

from system import first_copy, rows, run, scan


def check():
    Path('A').mkdir()
    Path('B').mkdir()
    Path('out').mkdir()
    Path('wrong').mkdir()
    Path('A/f').write_bytes(b'old')
    Path('A/unchanged').write_bytes(b'match')
    Path('A/duplicate').write_bytes(b'orig')
    Path('A/alternate').write_bytes(b'equal')
    Path('B/alias').write_bytes(b'equal')
    run('init', 'p', 'Corrected sources')
    a = scan('p', 'A')
    scan('p', 'B')
    run('add', 'p', a, 'f', 'folder/result', 'unchanged', 'kept%',
        'duplicate', 'dup', 'alternate', 'other')
    run('approve', 'p')
    Path('A/f').write_bytes(b'changed')
    Path('A/duplicate').write_bytes(b'match')
    Path('A/alternate').write_bytes(b'not-eligible')
    first_copy('p', 'out', expected=2)
    assert Path('out/kept%').read_bytes() == b'match'
    assert Path('out/other').read_bytes() == b'equal'
    assert not Path('out/folder/result').exists()
    frozen = Path('p').read_bytes()
    run('replacement', 'p', 'folder/result', expected=1)
    run('replacement', 'p', 'folder/result', 'wrong', expected=1)
    run('replacement', 'p', 'other', 'out', expected=1)
    run('replacement', 'p', 'kept%', 'out', expected=1)
    duplicate, = rows('replacement', 'p', 'dup', 'out')
    assert duplicate[10] == 'kept%25' and duplicate[4:6] == ['17', '13'], duplicate
    run('replace-current', 'p', 'dup', duplicate[1], 'out', expected=1)
    current, = rows('replacement', 'p', 'folder/result', 'out')
    assert current[2:6] == ['3', '7', '17', '21'], current
    run('replace-current', 'p', 'folder/result', 'wrong', 'out', expected=1)
    Path('out/folder').mkdir()
    Path('out/folder/result').touch()
    run('replace-current', 'p', 'folder/result', current[1], 'out', expected=1)
    Path('out/folder/result').unlink()
    assert frozen == Path('p').read_bytes()
    run('remove', 'p', 'dup')
    run('replace-current', 'p', 'folder/result', current[1], 'out', expected=1)
    current, = rows('replacement', 'p', 'folder/result', 'out')
    run('replace-current', 'p', 'folder/result', current[1], 'out')
    assert rows('status', 'p')[0][2] == '0'
    assert rows('plan', 'p')[0][2] == '7'
    run('execute', 'p', 'out', expected=1)
    run('undo', 'p')
    assert rows('plan', 'p')[0][2] == '3'
    run('redo', 'p')
    assert rows('plan', 'p')[0][2] == '7'
    run('validate', 'p')
    run('approve', 'p')
    # A correction by this job keeps its binding current. A second verified
    # change requires another review even when the target is already bound.
    assert rows('status', 'p')[1][13] == 'current'
    Path('A/f').write_bytes(b'changed twice')
    run('execute', 'p', 'out', expected=2)
    assert rows('status', 'p')[1][13] == 'current'
    assert not Path('out/folder/result').exists()
    second, = rows('replacement', 'p', 'folder/result', 'out')
    assert second[2:4] == ['7', '13'], second
    run('replace-current', 'p', 'folder/result', current[1], 'out', expected=1)
    run('replace-current', 'p', 'folder/result', second[1], 'out')
    run('approve', 'p')
    run('execute', 'p', 'out')
    assert Path('out/folder/result').read_bytes() == b'changed twice'
    run('verify-migration', 'p', 'out')
    run('verify', 'p')
    print('Changed source proposal, duplicate effect, target guards, undo and renewed approval passed')


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    os.environ['XDG_STATE_HOME'] = str(Path(work, 'state'))
    check()
