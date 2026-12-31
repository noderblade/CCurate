"""Exercise media handling without network or third-party fixtures."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zipfile
import zlib

from system import binary, run, scan


def png(side):
    def chunk(name, data):
        return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))

    raw = b''.join(b'\0' + bytes([x * 255 // side for x in range(side)]) for _ in range(side))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', side, side, 8, 0, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('A').mkdir()
    Path('A/a.png').write_bytes(png(128))
    Path('A/small.jpg').write_bytes(png(64))
    Path('A/readme.txt').write_text('Text preview\nTest')
    with zipfile.ZipFile('A/data.zip', 'w') as archive:
        archive.writestr('folder/example', b'abc')
    for file in Path('A').iterdir():
        cp = subprocess.run([binary.with_name('ccurate-media'), 'preview', file],
                            check=True, stdout=subprocess.PIPE, timeout=30)
        assert cp.stdout.startswith(b'\x89PNG\r\n\x1a\n'), file
    run('init', 'session', 'Explicit analysis')
    a = scan('session', 'A')
    before = [Path(name).read_bytes() for name in ('session', 'A.ccs')]
    assert 'candidate' in run('similarity', 'session', a, '')
    findings = run('quality', 'session', a, '').splitlines()
    mismatch = 'review\tsmall.jpg\tFile name suggests image/jpeg, signature suggests image/png'
    assert mismatch in findings, findings
    assert not any(line.startswith('review\ta.png\t') for line in findings), findings
    assert 'candidate' not in run('similarity', 'session', a, 'a.png')
    assert before == [Path(name).read_bytes() for name in ('session', 'A.ccs')]
    print('PNG, ZIP, text, manual-only image comparison and extension diagnostics passed')
