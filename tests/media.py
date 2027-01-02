"""Exercise media handling without network or third-party fixtures."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib

from system import binary, run, scan


def chunk(name, data):
    return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))


def raster(width, height, depth, kind, pixels, extra=b'', adam7=False):
    header = struct.pack('>IIBBBBB', width, height, depth, kind, 0, 0, int(adam7))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) + extra
            + chunk(b'IDAT', zlib.compress(pixels)) + chunk(b'IEND', b''))


def png(side):
    raw = b''.join(b'\0' + bytes([x * 255 // side for x in range(side)]) for _ in range(side))
    return raster(side, side, 8, 0, raw)


# Direct PNG, JPEG and PDF paths and all output encoding must work even
# when the installed pixbuf module cache contains no compatible codecs.
no_modules = dict(os.environ, GDK_PIXBUF_MODULE_FILE=os.devnull)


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
                            check=True, stdout=subprocess.PIPE, timeout=30, env=no_modules)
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


def pdf():
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /MediaBox [0 0 96 96] >>",
        b"<< /Type /Page /Parent 2 0 R /Resources << >> /Contents 5 0 R >>",
        b"<< /Type /Page /Parent 2 0 R /Resources << >> /Contents 6 0 R >>",
    ]
    for color in (b"1 0 0", b"0 1 0"):
        stream = color + b" rg 0 0 96 96 re f\n"
        objects.append(b"<< /Length %d >>\nstream\n" % len(stream) + stream + b"endstream")
    data = b"%PDF-1.4\n"
    offsets = []
    for i, body in enumerate(objects, 1):
        offsets.append(len(data))
        data += b"%d 0 obj\n" % i + body + b"\nendobj\n"
    xref = len(data)
    data += b"xref\n0 7\n0000000000 65535 f \n"
    data += b"".join(b"%010d 00000 n \n" % off for off in offsets)
    return data + b"trailer\n<< /Size 7 /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % xref


def inspect(path, index, expect=0):
    cp = subprocess.run([binary.with_name("ccurate-media"), "inspect", path, str(index)],
                        capture_output=True, timeout=30, env=no_modules)
    assert cp.returncode == expect, cp.stderr
    if not expect:
        header, data = cp.stdout.split(b"\n", 1)
        fields = header.split(b"\t")
        assert fields[0] == b"CCPV1" and int(fields[2]) == index
        assert data.startswith(b"\x89PNG\r\n\x1a\n")
        return fields, data
    assert not cp.stdout and cp.stderr, (path, cp.stdout[:100], cp.stderr)
    return cp.stderr


import base64
import shutil
import wave

# Synthetic 16 × 8 red fields. Keep JPEG tests independent of Pillow, external
# commands, camera files and installed GdkPixbuf JPEG modules.
progressive = base64.b64decode(
    b"/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwc"
    b"KDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIy"
    b"MjIyMjIyMjIyMjIyMjIyMjIyMjL/wgARCAAIABADASIAAhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAAAAX/xAAVAQEB"
    b"AAAAAAAAAAAAAAAAAAAFBv/aAAwDAQACEAMQAAABigy4/8QAFBABAAAAAAAAAAAAAAAAAAAAEP/aAAgBAQABBQI//8QA"
    b"FBEBAAAAAAAAAAAAAAAAAAAAAP/aAAgBAwEBPwF//8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAgBAgEBPwF//8QAFBAB"
    b"AAAAAAAAAAAAAAAAAAAAEP/aAAgBAQAGPwI//8QAFBABAAAAAAAAAAAAAAAAAAAAEP/aAAgBAQABPyE//9oADAMBAAIA"
    b"AwAAABAH/8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAgBAwEBPxB//8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAgBAgEB"
    b"PxB//8QAFBABAAAAAAAAAAAAAAAAAAAAEP/aAAgBAQABPxA//9k=")
adobe = base64.b64decode(
    b"/9j/7gAOQWRvYmUAZAAAAAAA/9sAQwAIBgYHBgUIBwcHCQkICgwUDQwLCwwZEhMPFB0aHx4dGhwcICQuJyAiLCMcHCg3"
    b"KSwwMTQ0NB8nOT04MjwuMzQy/8AAFAgACAAQBEMRAE0RAFkRAEsRAP/EABYAAQEBAAAAAAAAAAAAAAAAAAAHCP/EABQQ"
    b"AQAAAAAAAAAAAAAAAAAAAAD/2gAOBEMATQBZAEsAAD8Av7P7P6/gD//Z")

def first_rgb(data, size_bytes=3):
    # The first PNG pixel has no filter neighbors.
    idat = bytearray()
    at = 8
    while at < len(data):
        size = struct.unpack_from(">I", data, at)[0]
        if data[at + 4:at + 8] == b"IDAT":
            idat.extend(data[at + 8:at + 8 + size])
        at += size + 12
    return zlib.decompress(idat)[1:1 + size_bytes]


def rgb_passes(width, height, interlaced):
    passes = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4),
              (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)] if interlaced else [(0, 0, 1, 1)]
    data = bytearray()
    for x0, y0, dx, dy in passes:
        if x0 < width:
            for y in range(y0, height, dy):
                data.append(0)
                for x in range(x0, width, dx):
                    data.extend((x % 256, y % 256, (x + y) % 256))
    return raster(width, height, 8, 2, data, adam7=interlaced)


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    path = Path("sample.png")
    for w, h in [(1, 3), (53, 17), (1537, 19)]:
        outputs = []
        for passes in (False, True):
            image = rgb_passes(w, h, passes)
            path.write_bytes(image)
            fields, data = inspect(path, 0)
            facts = base64.b64decode(fields[4])
            assert fields[1] == b"image" and b"libpng" in facts
            assert f"{w} × {h} px".encode() in facts and b"MIME by name" in facts
            assert max(struct.unpack_from(">II", data, 16)) == 1024
            assert path.read_bytes() == image
            outputs.append(data)
        assert outputs[0] == outputs[1], (w, h)

    palette = chunk(b"PLTE", b"\xff\0\0\0\xff\0") + chunk(b"tRNS", b"\x7f\xff")
    path.write_bytes(raster(1024, 1, 1, 3, b"\0" + b"\x55" * 128, palette))
    assert first_rgb(inspect(path, 0)[1], 4) == bytes([255, 0, 0, 127])
    path.write_bytes(raster(1, 1, 16, 0, b"\0\x80\x80"))
    assert first_rgb(inspect(path, 0)[1]) == bytes([128] * 3)
    pair = bytes([255, 0, 0, 255, 0, 0, 255, 0])
    path.write_bytes(raster(2048, 1, 8, 6, b"\0" + pair * 1024))
    assert first_rgb(inspect(path, 0)[1], 4) == bytes([255, 0, 0, 128])
    tiff = b"II*\0" + struct.pack("<IHHHII", 8, 1, 0x0112, 3, 1, 6) + bytes(4)
    path.write_bytes(raster(2, 1, 8, 0, b"\0\xff\0", chunk(b"eXIf", tiff)))
    assert struct.unpack_from(">II", inspect(path, 0)[1], 16) == (512, 1024)
    assert b"index 0" in inspect(path, 1, 1)
    path.write_bytes(raster(20000, 10000, 8, 0, b""))
    assert b"200000000" in inspect(path, 0, 1)
    path.write_bytes(png(16)[:-18])
    assert b"PNG / libpng" in inspect(path, 0, 1)
    print("Direct PNG, Adam7, alpha, palette, 16-bit, EXIF and decoder limits passed")

    if sys.platform.startswith("linux"):
        import random
        import signal

        # A non-compressible frame fills the unread pipe. Signal only after
        # the helper reaches the write, without spending the actual budgets.
        source = random.Random(37)
        rows = b"".join(b"\0" + source.randbytes(3072) for _ in range(1024))
        path.write_bytes(raster(1024, 1024, 8, 2, rows))
        for sig in (signal.SIGXCPU, signal.SIGALRM):
            with subprocess.Popen([binary.with_name("ccurate-media"), "inspect", path, "0"],
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  env=no_modules) as child:
                try:
                    assert child.stdout.read(1) == b"C"
                    child.send_signal(sig)
                    assert child.wait(timeout=10) == 128 + sig
                    diagnostic = child.stderr.read()
                    assert sig.name.encode() in diagnostic, diagnostic
                    assert b"Preview response write" in diagnostic, diagnostic
                finally:
                    if child.poll() is None:
                        child.kill()
        print("SIGXCPU and SIGALRM reported the active preview stage")


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    # "WAVE" at offset 8 previously dispatched this valid JPEG to FFmpeg.
    comment = b"\xff\xfe\x00\x08x:WAVE"
    tiff = b"II*\0" + struct.pack("<IHHHII", 8, 1, 0x0112, 3, 1, 6) + bytes(4)
    app1 = b"\xff\xe1" + struct.pack(">H", len(tiff) + 8) + b"Exif\0\0" + tiff
    for name, image, dimensions in [
            ("adobe.jpg", adobe, (1024, 512)),
            ("progressive.jpg", progressive, (1024, 512)),
            ("tagged.dat", progressive[:2] + comment + app1 + progressive[2:], (512, 1024))]:
        Path(name).write_bytes(image)
        fields, data = inspect(name, 0)
        facts = base64.b64decode(fields[4])
        assert fields[1] == b"image" and b"libjpeg" in facts and b"16 " in facts, fields
        assert struct.unpack_from(">II", data, 16) == dimensions
        r, g, b = first_rgb(data)
        assert r >= 250 and g < 5 and b < 5, (name, r, g, b)
        assert Path(name).read_bytes() == image
    assert b"index 0" in inspect("progressive.jpg", 1, 1)
    Path("broken.jpg").write_bytes(progressive[:-8])
    assert b"JPEG / libjpeg" in inspect("broken.jpg", 0, 1)
    large = bytearray(progressive)
    struct.pack_into(">HH", large, large.index(b"\xff\xc2") + 5, 20000, 10000)
    Path("large.jpg").write_bytes(large)
    assert b"200000000" in inspect("large.jpg", 0, 1)
    Path("empty").touch()
    assert b"Empty file" in inspect("empty", 0, 1)
    Path("binary").write_bytes(b"X\x00Y")
    assert b"binary file" in inspect("binary", 0, 1)
    Path("invalid.pdf").write_bytes(b"%PDF-1.6\n")
    assert b"Poppler" in inspect("invalid.pdf", 0, 1)
    Path("invalid.zip").write_bytes(b"PK\x03\x04")
    assert b"libarchive" in inspect("invalid.zip", 0, 1)
    print("Progressive and CMYK JPEG, EXIF rotation, pixel limits and decoder errors passed")


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path("two.pdf").write_bytes(pdf())
    first, a = inspect("two.pdf", 0)
    second, b = inspect("two.pdf", 1)
    assert first[1] == b"pdf" and second[3] == b"2" and a != b
    inspect("two.pdf", 2, 1)
    inspect("two.pdf", -1, 1)
    with wave.open("audio.wav", "wb") as w:
        w.setparams((1, 2, 8000, 0, "NONE", "NONE"))
        w.writeframes(bytes(16000))
    header, data = inspect("audio.wav", 0)
    assert header[1] == b"audio" and b"8000 Hz" in base64.b64decode(header[4])
    if shutil.which("ffmpeg"):
        subprocess.run(["ffmpeg", "-loglevel", "error", "-i", "audio.wav", "-metadata",
                        "title=Tag inspection", "tagged.flac"], check=True)
        assert b"Tag inspection" in base64.b64decode(inspect("tagged.flac", 0)[0][4])
        subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
                        "testsrc2=size=128x96:rate=3:duration=12", "-c:v", "mpeg4",
                        "-threads", "1", "sample.mp4"], check=True)
        header, initial = inspect("sample.mp4", 0)
        assert header[1] == b"video" and header[3] == b"2"
        assert inspect("sample.mp4", 1)[1] != initial
        inspect("sample.mp4", 2, 1)
        Path("clips").mkdir()
        Path("sample.mp4").rename("clips/a.mp4")
        # Distinct byte streams, identical decoded frames.
        Path("clips/b.mp4").write_bytes(Path("clips/a.mp4").read_bytes() + b"\0" * 8)
        run("init", "clips-project", "Video similarity")
        source = scan("clips-project", "clips")
        for count in (1, 3, 5, 9):
            result = run("similarity", "clips-project", "--samples", str(count), source, "")
            assert f"across {count} sample(s)" in result, result
    print("Independent PDF pages, boundary checks and audio preview passed")


def tagged_jpeg(*dates):
    # Minimal EXIF header for quality checks. No image decoder is used here.
    tiff = b'II*\0' + struct.pack('<IH', 8, len(dates))
    fields = b''
    offset = 14 + 12 * len(dates)
    for tag, text in dates:
        tiff += struct.pack('<HHII', tag, 2, 20, offset + len(fields))
        fields += text.encode('ascii') + b'\0'
    exif = b'Exif\0\0' + tiff + b'\0' * 4 + fields
    return b'\xff\xd8\xff\xe1' + struct.pack('>H', len(exif) + 2) + exif + b'\xff\xd9'


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('A/gallery').mkdir(parents=True)
    Path('B').mkdir()
    for i in range(47):
        Path(f'A/gallery/{i:02}.png').write_bytes(png(48 + i))
    Path('A/empty').touch()
    Path('A/missing.jpg').write_bytes(tagged_jpeg())
    Path('A/truncated.jpg').write_bytes(b'\xff\xd8\xff\xe1\xff\xff')
    Path('A/conflict.jpg').write_bytes(tagged_jpeg((0x9003, '2020:03:04 12:00:00'),
                                                  (0x9004, '2010:03:04 12:00:00')))
    Path('A/future.jpg').write_bytes(tagged_jpeg((0x9003, '2999:03:04 12:00:00')))
    Path('B/resized.png').write_bytes(png(120))
    Path('B/exact.png').write_bytes(png(48))
    run('init', 'session', 'Cross-source manual review')
    a, b = [scan('session', disk) for disk in ('A', 'B')]
    before = [Path(name).read_bytes() for name in ('session', 'A.ccs', 'B.ccs')]
    pair = [a, 'gallery/00.png', b, 'resized.png', a, 'gallery/00.png']
    scope = run('scope', 'session', '--analysis', 'similarity', *pair).split('\t')
    assert scope[:2] == ['manual', '2'] and scope[3:6] == ['0', '0', '2'], scope
    filtered = ['--kind', 'image', *pair]
    hint = run('scope', 'session', '--analysis', 'similarity', *filtered).split('\t')
    assert hint[1] == '2' and hint[-1] != scope[-1]
    assert 'candidate' in run('similarity', 'session', '--review', hint[-1], *filtered)
    run('similarity', 'session', '--review', hint[-1], *pair, expected=1)
    for kind in ('video', 'pdf'):
        empty = run('scope', 'session', '--analysis', 'quality', '--kind', kind, *pair)
        assert empty.startswith('manual\t0\t0\t'), empty
    run('scope', 'session', '--analysis', 'quality', '--kind', 'unknown', *pair, expected=1)
    result = run('similarity', 'session', '--review', scope[-1], *pair)
    assert 'candidate\tgallery/00.png\tresized.png\t' in result and f'\t{a}\t{b}' in result
    assert 'candidate' not in run('similarity', 'session', a, 'gallery/00.png', b, 'exact.png')
    run('quality', 'session', '--review', scope[-1], *pair, expected=1)
    run('similarity', 'session', '--review', scope[-1], a, '', expected=1)
    all_pairs = run('similarity', 'session', a, 'gallery', a, 'gallery/10.png')
    assert all_pairs.count('candidate\t') == 47 * 46 // 2, all_pairs[-150:]
    assert 'examined\t47\tfindings\t1081' in all_pairs
    findings = run('quality', 'session', a, '')
    assert 'review\tmissing.jpg\tMissing capture date' in findings
    assert 'review\tconflict.jpg\tConflicting dates' in findings
    assert 'review\tfuture.jpg\tImplausible DateTimeOriginal' in findings
    assert 'review\ttruncated.jpg\tEmbedded dates unavailable' in findings
    assert 'truncated.jpg\tMissing' not in findings
    # The worker must receive the same filtered selection as the review.
    # A changed exception cannot reuse the original token.
    marked = ['--kind', 'image', '--checks', 'embedded', '--matches', '5',
              '--except', '1', f'{a}:missing.jpg', 'search', '? ext:jpg']
    review = run('scope', 'session', '--analysis', 'quality', *marked).split('\t')
    assert review[1] == '3', review
    result = run('quality', 'session', '--review', review[-1], *marked)
    assert 'review\tconflict.jpg' in result and 'missing.jpg' not in result, result
    marked[8] = f'{a}:conflict.jpg'
    run('quality', 'session', '--review', review[-1], *marked, expected=1)
    args = ['--kind', 'image', '--checks', 'embedded', a, 'missing.jpg']
    reviewed = run('scope', 'session', '--analysis', 'quality', *args).split('\t')[-1]
    assert 'Missing capture date' in run('quality', 'session', '--review', reviewed, *args)
    args[3] = 'dates,fields'
    run('quality', 'session', '--review', reviewed, *args, expected=1)
    assert 'Missing capture date' not in run('quality', 'session', *args)
    for invalid in ('unknown', 'dates,dates', 'type,', ''):
        run('quality', 'session', '--checks', invalid, *pair, expected=1)
    run('similarity', 'session', '--checks', 'type', *pair, expected=1)
    deeper = ['--samples', '9', *pair]
    token = run('scope', 'session', '--analysis', 'similarity', *deeper).split('\t')[-1]
    assert 'candidate' in run('similarity', 'session', '--review', token, *deeper)
    run('similarity', 'session', '--review', token, '--samples', '5', *pair, expected=1)
    run('quality', 'session', *deeper, expected=1)
    for invalid in ('', '0', '2', '999', '5x'):
        run('similarity', 'session', '--samples', invalid, *pair, expected=1)
    assert before == [Path(name).read_bytes() for name in ('session', 'A.ccs', 'B.ccs')]
    Path('B').rename('B-offline')
    run('similarity', 'session', '--review', scope[-1], *pair, expected=1)
    assert 'skipped\tresized.png\tSource offline' in run('similarity', 'session', *pair)
    assert 'unavailable' in run('quality', 'session', b, 'exact.png')
    assert 'skipped\t0' in run('quality', 'session', '--checks', 'dates,fields', b, 'exact.png')
    print('Manual scopes, review tokens, evidence boundaries and 1081 image pairs passed')


def private_scope(payload, fields):
    return struct.pack('<8sQQ', b'CCMS0002', fields, len(payload)) + payload


def private_run(command, data, expected=0):
    with tempfile.TemporaryFile() as stream:
        stream.write(data)
        stream.seek(0)
        proc = subprocess.run([binary, *command, '--scope-fd'], stdin=stream, timeout=30,
                              capture_output=True)
    assert proc.returncode == expected and b'runtime error:' not in proc.stderr, proc.stderr
    if expected:
        assert b'examined\t' not in proc.stdout
    return proc.stdout.splitlines()


def check_private_input(project, uuid):
    pair = [uuid, 'small']
    args = ['--checks', 'dates', *pair]
    token = run('scope', project, '--analysis', 'quality', *args).split('\t')[-1]
    command = ['quality', project, '--review', token]
    data = b''.join(os.fsencode(s) + b'\0' for s in args)
    wire = private_scope(data, len(args))
    assert private_run(command, wire) == run(*command, *args).encode().splitlines()
    # More than 1,048,576 fields and 16 MiB. Overlapping explicit scopes
    # are deduplicated by path but every field remains bound to the review.
    repeated = b'--checks\0dates\0' + (uuid.encode() + b'\0small\0') * 524289
    assert len(repeated) > 16 * 1024 * 1024
    review = run('scope', project, '--analysis', 'quality', '--stdin0', input_data=repeated)
    large = ['quality', project, '--review', review.split('\t')[-1]]
    assert large[-1] != token
    plain = run(*command, *args)
    assert run(*large, '--stdin0', input_data=repeated) == plain
    assert private_run(large, private_scope(repeated, 2 + 2 * 524289)) == plain.encode().splitlines()
    run(*large, '--stdin0', input_data=data, expected=1)
    run('scope', project, '--analysis', 'quality', '--stdin0', input_data=data[:-1], expected=1)
    run('quality', project, '--stdin0', input_data=data, expected=1)
    print(f'Manual selection of {len(repeated)} bytes passed both input paths.')
    for broken in (wire[:-1], wire + b'\0', private_scope(data[:-1], 4), private_scope(data, 3),
                   private_scope(data, 5), private_scope(data, 2 ** 31),
                   struct.pack('<8sQQ', b'CCMS0002', 4, 2 ** 64 - 1),
                   private_scope(data.replace(b'dates', b'fields'), 4)):
        private_run(command, broken, 1)
    private_run(['quality', project], wire, 1)
    run(*command, '--scope-fd', input_data=wire, expected=1)
    named = Path('linked.scope')
    named.write_bytes(wire)
    named.chmod(0o600)
    with named.open('rb') as stream:
        proc = subprocess.run([binary, *command, '--scope-fd'], stdin=stream, timeout=20,
                              capture_output=True)
    assert proc.returncode == 1 and not proc.stdout and b'private analysis input' in proc.stderr


def interrupt_review(project, uuid, tool, scan_priority, private=False):
    # A long stream permits synchronization on actual output, with no sleep or
    # dependency on decoder throughput. The scan lock is the production signal.
    import fcntl
    import hashlib
    import select
    import signal
    path = 'small' if tool == 'similarity' else ''
    token = run('scope', project, '--analysis', tool, uuid, path).split('\t')[-1]
    command = [tool, project, '--review', token]
    if private:
        # Repeated overlapping pairs review exactly the same files. Build a
        # wire image above ARG_MAX for interruption, resume and stale checks.
        pair = os.fsencode(uuid) + b'\0' + os.fsencode(path) + b'\0'
        snapshot = run('status', project).splitlines()[0].split('\t')[-1]
        prefix = os.fsencode(snapshot) + b'\0' + os.fsencode(tool) + b'\0'
        assert hashlib.sha256(prefix + pair).hexdigest() == token
        copies = os.sysconf('SC_ARG_MAX') // len(pair) + 1
        data = pair * copies
        command[-1] = hashlib.sha256(prefix + data).hexdigest()
        wire = private_scope(data, 2 * copies)
        with tempfile.TemporaryFile() as stream:
            stream.write(wire)
            stream.seek(0)
            proc = subprocess.Popen([binary, *command, '--scope-fd'], stdin=stream,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    else:
        proc = subprocess.Popen([binary, *command, uuid, path], stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE)
    try:
        assert select.select([proc.stdout], [], [], 25)[0], tool
        first = proc.stdout.readline()
        assert first.startswith(b'review\t' if tool == 'quality' else b'candidate\t'), first
        if scan_priority:
            name = hashlib.sha256(b'scan priority').hexdigest()
            with (Path('/tmp') / f'ccurate-{os.geteuid()}' / name).open('a+b') as guard:
                fcntl.flock(guard, fcntl.LOCK_SH)
                rest, diagnostic = proc.communicate(timeout=20)
            assert b'Scan requested' in diagnostic, diagnostic
        else:
            proc.send_signal(signal.SIGINT)
            rest, diagnostic = proc.communicate(timeout=20)
            assert b'Cancelled' in diagnostic, diagnostic
        assert proc.returncode == 1 and b'incomplete\t' in rest, (tool, diagnostic, rest[-160:])
        if scan_priority:
            marker, = [line for line in rest.splitlines() if line.startswith(b'checkpoint\t')]
            checkpoint = marker.split(b'\t')[1].decode('ascii')
            previous = int(checkpoint.split(':')[2])
            bad = checkpoint[:-1] + ('1' if checkpoint[-1] == '0' else '0')
            if private:
                resumed = private_run([*command, '--resume', checkpoint], wire)
                fresh = private_run(command, wire)
                private_run([*command, '--resume', checkpoint], private_scope(pair, 2), 1)
                private_run([*command, '--resume', bad], wire, 1)
            else:
                resumed = run(*command, '--resume', checkpoint, uuid, path).splitlines()
                fresh = run(*command, uuid, path).splitlines()
                run(*command, '--resume', checkpoint, uuid, 'small' if not path else '', expected=1)
                run(*command, '--resume', bad, uuid, path, expected=1)
            assert resumed == fresh[previous:], (tool, previous, resumed[-1], fresh[-1])
        else:
            assert b'checkpoint\t' not in rest
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path('manual/small').mkdir(parents=True)
    samples = [png(side) for side in range(32, 96)]
    for i in range(1200):
        name = f'{i:05}-' + 'x' * 170 + '.jpg'
        Path('manual/small' if i < 80 else 'manual', name).write_bytes(samples[i % len(samples)])
    run('init', 'session', 'Explicit stops')
    uid = scan('session', 'manual')
    before = [Path(name).read_bytes() for name in ('session', 'manual.ccs')]
    check_private_input('session', uid)
    for tool in ('quality', 'similarity'):
        if sys.platform.startswith('linux'):
            interrupt_review('session', uid, tool, False, private=True)
            interrupt_review('session', uid, tool, True, private=True)
        interrupt_review('session', uid, tool, False)
        interrupt_review('session', uid, tool, True)
        # Reopening catalog state never resumes a partial run.
        assert 'candidate' not in run('status', 'session')
        assert run('scope', 'session', '--analysis', tool, uid, '').startswith('manual\t1200\t')
    assert before == [Path(name).read_bytes() for name in ('session', 'manual.ccs')]
    print('Both manual tools stop, require fresh reviews and resume at complete item boundaries')


def measure_manual():
    """Time both explicitly requested tools separately from normal indexing."""
    Path('gallery').mkdir()
    for i in range(128):
        ext = 'jpg' if i % 16 == 0 else 'png'
        Path(f'gallery/{i:03d}.{ext}').write_bytes(png(64 + i))
    timings = {name: [] for name in ('scan', 'similarity', 'quality')}
    for i in range(5):
        project, catalog = f'set-{i}.ccp', f'set-{i}.cci'
        run('init', project, 'Separate manual tools')
        start = time.monotonic()
        uid = run('scan', project, catalog, 'gallery', 'Gallery', '')
        timings['scan'].append(time.monotonic() - start)
        files = [Path(project), Path(catalog)]
        before = [f.read_bytes() for f in files]
        order = ('quality', 'similarity') if i % 2 else ('similarity', 'quality')
        for tool in order:
            scope = run('scope', project, '--analysis', tool, uid, '').split('\t')
            assert scope[:2] == ['manual', '128'], scope
            start = time.monotonic()
            result = run(tool, project, '--review', scope[-1], uid, '')
            timings[tool].append(time.monotonic() - start)
            findings = 8128 if tool == 'similarity' else 8
            assert f'examined\t128\tfindings\t{findings}\tskipped\t0' in result
            assert before == [f.read_bytes() for f in files]
    for name, samples in timings.items():
        print(f'{name} median of five runs {1000 * sorted(samples)[2]:.2f} ms')


if os.environ.get('CC_BENCH_MANUAL') == '1':
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        measure_manual()
