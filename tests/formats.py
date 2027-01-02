"""Catalog signatures, full-digest identity and offline location details."""
import hashlib
import json
import struct
import zlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


def run(*args, fail=False):
    result = subprocess.run([exe, *args], text=True, capture_output=True, timeout=30)
    assert (result.returncode != 0) == fail, (args, result)
    return [line.split('\t') for line in result.stdout.splitlines()]


samples = {
    'jpeg': b'\xff\xd8\xff', 'png': b'\x89PNG\r\n\x1a\n', 'gif': b'GIF89a',
    'webp': b'RIFF\x10\x00\x00\x00WEBP', 'tiff': b'MM\x00*', 'pdf': b'%PDF-1.6',
    'wav': b'RIFF\x00\x00\x00\x00WAVE', 'avi': b'RIFF\x00\x00\x00\x00AVI ',
    'flac': b'fLaC', 'ogg': b'OggS\0', 'mp4': b'\0\0\0\x18ftypisom',
    'mov': b'\0\0\0\x18ftypqt  ', 'avif': b'\0\0\0\x18ftypavif',
    'heif': b'\0\0\0\x18ftypheic', 'zip': b'PK\3\4',
    'gzip': b'\x1f\x8b\x08', 'xz': b'\xfd7zXZ\0', 'zstd': b'\x28\xb5\x2f\xfd',
    '7z': b'7z\xbc\xaf\x27\x1c', 'rar': b'Rar!\x1a\x07\x01\x00',
    'ebml': b'\x1a\x45\xdf\xa3', 'bmp': b'BM' + bytes(12), 'psd': b'8BPS\0\1',
    'jxl': b'\0\0\0\x0cJXL \r\n\x87\n', 'aiff': b'FORM\0\0\0\0AIFF',
    'm4a': b'\0\0\0\x18ftypM4A ', 'cr3': b'\0\0\0\x18ftypcrx ',
    'cr2': b'II*\0\0\0\0\0CR\2\0', 'bzip2': b'BZh9',
    'unknown': b'\x89PNG\r\n', 'empty': b'',
}
with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    for folder in ('a', 'b'):
        Path(folder).mkdir()
    for kind, prefix in samples.items():
        Path('a', kind + '.txt').write_bytes(prefix)
    Path('b', 'alias.jpg').write_bytes(samples['png'])
    Path('a', 'other.jpg').write_bytes(samples['png'] + bytes(1024 * 1024 + 1))
    run('init', 'p', 'Signatures')
    a = run('scan', 'p', 'a.cci', 'a', 'Photos', '')[0][0]
    b = run('scan', 'p', 'b.cci', 'b', 'b', '')[0][0]
    run('verify', 'a.cci')
    run('incremental', 'p', a)
    for start in (0, 1, 257, 1024 * 1024):
        page, = run('hex', 'p', a, 'other.jpg', str(start))
        payload = Path('a/other.jpg').read_bytes()
        assert page == ['bytes', str(len(payload)), str(start), 'same-attributes',
                        payload[start:start + 256].hex()], page
    assert run('hex', 'p', a, 'empty.txt', '0')[0][4] == ''
    for invalid in ('-1', '18446744073709551615', '8'):
        run('hex', 'p', a, 'png.txt', invalid, fail=True)
    Path('a/png.txt').rename('a/away')
    Path('a/png.txt').symlink_to('away')
    run('hex', 'p', a, 'png.txt', '0', fail=True)
    Path('a/away').replace('a/png.txt')
    Path('a').rename('detached')
    Path('b').rename('offline')
    run('hex', 'p', a, 'other.jpg', '0', fail=True)

    def detail(kind):
        return run('locations', 'p', a, kind + '.txt', '0', '100', '--details')

    for kind, prefix in samples.items():
        info, observed, *matches = detail(kind)
        assert info[0] == 'row' and info[4] == '1', info
        assert info[9] == hashlib.sha512(prefix).hexdigest(), info
        assert observed[:2] == ['observed', kind] and len(observed) == 6, observed
        assert len(matches) == (2 if kind == 'png' else 1)
    assert detail('png')[0][5:7] == ['2', '2']
    assert detail('png')[-1][1:3] == [b, 'alias.jpg']
    assert detail('png')[2:] == run('locations', 'p', a, 'png.txt')
    usage = run('usage-groups', 'p', a, '', 'format', '0', '100')
    assert set(row[1] for row in usage[1:]) == (samples.keys() - {'empty'}) | {'Empty files'}
    query = '? format:pNg,JPEG ext:txt'
    search = run('search', 'p', query, 'name', '0', '100')
    assert [row[2] for row in search[1:]] == ['jpeg.txt', 'png.txt'], search
    assert len(run('search', 'p', '? format:unknown', '0', '100')) == 1
    assert run('search', 'p', '? format:unobserved', '0', '100') == []
    for arg in ('', 'absent', 'png,', ',jpeg', 'jpeg,,pdf'):
        run('search', 'p', '? format:' + arg, '0', '100', fail=True)
    Path('b.cci').rename('missing.cci')
    run('locations', 'p', a, 'png.txt', fail=True)
    limited = detail('png')
    assert len(limited) == 3 and limited[0][15] == 'partial-coverage', limited
    assert limited[0][5:7] == ['1', '1']
    Path('missing.cci').rename('b.cci')
    Path('detached').rename('a')
    Path('a/png.txt').write_bytes(samples['zip'])
    assert run('hex', 'p', a, 'png.txt', '0')[0][3] == 'changed'
    run('refresh', 'p', a)
    assert detail('png')[1][1] == 'zip'
    assert detail('png')[0][5:7] == ['2', '1']
    run('verify', 'a.cci')
    print('Offline format groups, queries, details, missing sources and rehash passed.')


def tagged_png(key, value):
    def chunk(name, data):
        return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))

    return (samples['png'] + chunk(b'IHDR', struct.pack('>IIBBBBB', 1, 1, 8, 2, 0, 0, 0))
            + chunk(b'tEXt', key + b'\0' + value) + chunk(b'IDAT', zlib.compress(bytes(4)))
            + chunk(b'IEND', b''))


def jpeg_segment(marker, data):
    return b'\xff' + bytes([marker]) + struct.pack('>H', len(data) + 2) + data


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    source = Path('photos')
    source.mkdir()
    Path('archive').mkdir()
    captured = b'2013:11:12 15:10:04\0'
    exif = (b'II*\0' + struct.pack('<IH', 8, 2) + struct.pack('<HHII', 0x10f, 2, 4, 0x434241)
            + struct.pack('<HHII', 0x8769, 4, 1, 38) + bytes(4)
            + struct.pack('<HHHIII', 1, 0x9003, 2, len(captured), 56, 0) + captured)
    jpeg = (b'\xff\xd8' + jpeg_segment(225, b'Exif\0\0' + exif)
            + jpeg_segment(225, b'http://ns.adobe.com/xap/1.0/\0<private/>')
            + jpeg_segment(237, b'Photoshop 3.0\0\x01\x02') + b'\xff\xd9')
    encoded = tagged_png(b'Author', b'Jane\t%07\nSmith')
    (source / 'img').write_bytes(jpeg)
    (source / 'tiff').write_bytes(exif)
    (source / 'note').write_bytes(encoded)
    (source / 'bad').write_bytes(jpeg[:-9])
    (source / 'oversize').write_bytes(tagged_png(b'Description', b'x' * 65536))
    (source / 'long').write_bytes(tagged_png(b'Description', b'x' * 17000))
    (source / 'late').write_bytes(b'\xff\xd8' + jpeg_segment(224, bytes(60000)) * 6
                                  + jpeg_segment(254, b'Late comment') + b'\xff\xd9')
    (source / 'picture').write_bytes(b'GIF89a\x03\x00\x02\x00\x00\x00\x00!\xfe\x05Hello\0;')
    (source / 'song').write_bytes(b'FORM' + struct.pack('>I', 18) + b'AIFFNAME'
                                  + struct.pack('>I', 5) + b'Hello\0')

    def atom(key, data):
        return struct.pack('>I', len(data) + 8) + key + data

    title = atom(b'\xa9nam', atom(b'data', struct.pack('>II', 1, 0) + b'Trip'))
    (source / 'movie').write_bytes(atom(b'ftyp', b'isom' + bytes(8)) +
                                   atom(b'moov', atom(b'meta', bytes(4) + atom(b'ilst', title))))
    tags = struct.pack('<I', 4) + b'Test' + struct.pack('<II', 1, 12) + b'ARTIST=Alice'
    (source / 'sound').write_bytes(b'fLaC\x84' + len(tags).to_bytes(3, 'big') + tags)
    os.symlink('img', source / 'shortcut')
    have_xattr = False
    if hasattr(os, 'setxattr') and sys.platform == 'linux':
        try:
            os.setxattr(source / 'img', 'user.note', b'kept independently')
            have_xattr = True
        except OSError:
            pass
    run('init', 'p', 'Fields')
    uid = run('scan', 'p', 'a.cci', 'photos', 'Camera', '')[0][0]
    run('incremental', 'p', uid)
    run('verify', 'a.cci')
    source.rename('offline')

    def metadata(name):
        lines = run('locations', 'p', uid, name, '0', '1', '--embedded')
        return {key: (kind, value, raw) for row, kind, key, value, raw in
                (r for r in lines if r[0] == 'embedded')}

    def observations(name):
        lines = run('locations', 'p', uid, name, '0', '1', '--embedded')
        return {key: (kind, value, raw) for row, kind, key, value, raw in
                (r for r in lines if r[0] == 'attribute')}

    assert observations('shortcut')['Link target'][1] == 'img'
    if have_xattr:
        assert observations('img')['user.note'][2] == b'kept independently'.hex()
    details = metadata('img')
    assert details['Make'] == ('text', 'ABC', '41424300')
    assert details['DateTimeOriginal'][2] == captured.hex()
    assert details['XMP'][1] == '<private/>'
    assert details['APP13 (Photoshop / IPTC)'][0] == 'binary'
    assert metadata('tiff')['DateTimeOriginal'] == details['DateTimeOriginal']
    assert metadata('note')['Author'][1] == 'Jane%09%2507%0ASmith'
    assert metadata('sound')['ARTIST'][1] == 'Alice'
    assert metadata('bad')['Coverage'][0] == 'partial'
    assert 'limit' in metadata('oversize')['Coverage'][1]
    assert metadata('oversize')['Description'][0] == 'unavailable'
    assert '65,535' in metadata('oversize')['Coverage'][1]
    assert metadata('long')['Coverage'][0] == 'scope' and 'Description' in metadata('long')
    assert metadata('picture')['Comment'][1] == 'Hello'
    assert metadata('song')['NAME'][1] == 'Hello'
    assert metadata('movie')['Title'][1] == 'Trip'
    assert any(v[1] == 'Late comment' for v in metadata('late').values())
    pending = run('unverified', 'p', uid, '0', '--details')
    assert {row[2] for row in pending} == {'bad', 'oversize'}, pending
    assert all(row[0] == 'metadata' for row in pending)
    assert not run('unverified', 'p', uid, '0')
    run('add', 'p', uid, 'img', 'preserved')
    run('add', 'p', uid, 'bad', 'partial')
    run('approve', 'p')
    Path('offline').rename(source)
    subprocess.run([exe, 'execute', 'p', 'archive', '--interactive'], input=b'COPY\n',
                   capture_output=True, check=True, timeout=30)
    run('archive-verify', 'archive')
    assert Path('archive/preserved').read_bytes() == jpeg
    if have_xattr:
        assert os.getxattr('archive/preserved', 'user.note') == b'kept independently'
    report = [json.loads('\t'.join(row)) for row in run('export', 'archive')]
    approved = next(row for row in report if row['path'] == 'img')
    assert captured.hex() in approved['embedded_hex'] and not approved['embedded_issue']
    assert captured.hex() not in approved['metadata_hex']
    failed = next(row for row in report if row['path'] == 'bad')
    assert failed['embedded_issue'] and failed['metadata_partial']
    (source / 'bad').write_bytes(tagged_png(b'Author', b'Replacement'))
    assert run('retry', 'p', uid, 'bad') == [['resolved', '1', '1']]
    assert metadata('bad')['Author'][1] == 'Replacement'
    assert 'Make' not in metadata('bad')
    import fcntl
    with open(source / 'oversize', 'rb') as busy:
        fcntl.flock(busy, fcntl.LOCK_EX)
        run('retry', 'p', uid, 'oversize', fail=True)
        unread, = run('unverified', 'p', uid, '0', '--details')
        assert unread[2] == 'oversize' and 'Locked' in unread[3]
        assert observations('oversize')['File read'][1] == unread[3]
        assert observations('oversize')['Attributes'][1] == unread[4]
        assert run('locations', 'p', uid, 'oversize', '0', '1', '--embedded')[0][4] == '0'
    (source / 'oversize').unlink()
    run('retry', 'p', uid, 'oversize', fail=True)
    missing, = run('unverified', 'p', uid, '0', '--details')
    assert missing[2] == 'oversize' and 'Missing' in missing[3]
    assert run('locations', 'p', uid, 'oversize', '0', '1', '--embedded')[0][4] == '0'
    (source / 'oversize').write_bytes(encoded)
    assert run('retry', 'p', uid, 'oversize') == [['verified', '1', '0']]
    assert not run('unverified', 'p', uid, '0', '--details')
    run('verify', 'a.cci')
    print('Independent offline header fields, optional failures, retry and archive facts passed.')


def movie_cases():
    # Put a decoy moov inside mdat. Only a framed top-level moov may provide
    # metadata, including when its 64-bit box header straddles a hash read.
    def extended(kind, data):
        return struct.pack('>I4sQ', 1, kind, len(data) + 16) + data

    def movie_title(value):
        field = atom(b'\xa9nam', atom(b'data', struct.pack('>II', 1, 0) + value))
        return atom(b'meta', bytes(4) + atom(b'ilst', field))

    payload = atom(b'moov', movie_title(b'Decoy'))
    payload += bytes(17 * 65536 - 20 - 8 - 3 - len(payload))
    media = atom(b'mdat', payload)
    details = movie_title(b'Evening')
    movie = atom(b'moov', details)
    cases = {}
    for kind, brand in [('mp4', b'isom'), ('mov', b'qt  '), ('m4a', b'M4A ')]:
        head = atom(b'ftyp', brand + bytes(8))
        cases[kind + '-first'] = head + movie + extended(b'mdat', payload)
        cases[kind + '-last'] = head + media + extended(b'moov', details)
    cases['to-end'] = head + movie + bytes(4) + b'mdat' + payload
    cases['last-movie'] = head + media + bytes(4) + b'moov' + details
    invalid = {
        'decoy': head + media,
        'truncated-media': head + movie + media[:-1],
        'truncated-header': head + movie + media + struct.pack('>I4s', 1, b'free'),
        'invalid-length': head + movie + struct.pack('>I4sQ', 1, b'mdat', 7),
        'overflow': head + movie + struct.pack('>I4sQ', 1, b'mdat', 2**64 - 1),
        'too-large': head + media + atom(b'moov', atom(b'free', bytes(1024 * 1024))),
    }
    source = Path('movies')
    source.mkdir()
    for name, content in {**cases, **invalid}.items():
        (source / name).write_bytes(content)
    run('init', 'session', 'Movies')
    uid = run('scan', 'session', 'm.cci', 'movies', 'Movies', '')[0][0]
    for cycle in range(2):
        run('verify', 'm.cci')
        problems = run('unverified', 'session', uid, '0', '--details')
        assert {r[2] for r in problems} == invalid.keys(), problems
        assert all(r[0] == 'metadata' for r in problems), problems
        for name, content in {**cases, **invalid}.items():
            rows = run('locations', 'session', uid, name, '0', '1', '--embedded')
            assert rows[0][4] == '1' and rows[0][9] == hashlib.sha512(content).hexdigest()
            titles = [r[3] for r in rows if r[0] == 'embedded' and r[2] == 'Title']
            assert 'Decoy' not in titles, (name, titles)
            if name in cases:
                assert titles == ['Evening'], (name, titles)
            if name == 'too-large':
                assert any(r[1] == 'partial' and 'limit' in r[3] for r in rows), rows
        if not cycle:
            run('incremental', 'session', uid)
            source.rename('offline')


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    movie_cases()
    print('Large early and late movie metadata, structural limits and stable reuse passed.')


def audio_comments(*fields):
    return (struct.pack('<I', 4) + b'Test' + struct.pack('<I', len(fields))
            + b''.join(struct.pack('<I', len(f)) + f for f in fields))


def ogg_page(flags, seq, lacing, data, stream=17):
    # Structural fixture only. No audio packets, playback or checksum validation.
    assert sum(lacing) == len(data)
    return (struct.pack('<5sBQIIIB', b'OggS\0', flags, 0, stream, seq, 0, len(lacing))
            + bytes(lacing) + data)


with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    source = Path('inputs')
    source.mkdir()
    opus = b'OpusHead' + struct.pack('<BBHIhB', 1, 2, 312, 44100, 0, 0)
    head = ogg_page(2, 0, [len(opus)], opus)
    comments = b'OpusTags' + audio_comments(b'TITLE=' + b't' * 255, b'ARTIST=A\0B', b'ARTIST=Z')
    split = head + ogg_page(0, 1, [255], comments[:255])
    split += ogg_page(2, 0, [6], b'IGNORE', stream=99)
    tail = comments[255:]
    vorbis = b'\x01vorbis' + struct.pack('<IBIiiiBB', 0, 1, 48000, 0, 0, 0, 0xb8, 1)
    tags = b'\x03vorbis' + audio_comments(b'TITLE=Example') + b'\x01'
    info = bytes(10) + struct.pack('>I', (96000 << 12) | (1 << 9) | (23 << 4)) + bytes(20)
    flac_tags = audio_comments(b'ALBUM=Collection')
    bitmap = (b'BM' + struct.pack('<III', 70, 0, 54)
              + struct.pack('<IiiHHI', 40, 2, -2, 1, 24, 0) + bytes(36))
    psd = b'8BPS\0\1' + bytes(6) + struct.pack('>HIIHHI', 4, 17, 25, 16, 3, 0)
    resource = b'8BIM\x04\x24\x03abc' + struct.pack('>I', 5) + b'<X/> \0'
    image = psd + struct.pack('>I', len(resource)) + resource
    webp = b'WEBPVP8X' + struct.pack('<I', 10) + b'\x10\0\0\0\x02\0\0\x03\0\0'
    jfif = b'JFIF\0' + bytes([1, 2, 1]) + struct.pack('>HH', 300, 240) + bytes(2)
    good = {
        'opus': split + ogg_page(1, 2, [len(tail)], tail),
        'vorbis': ogg_page(2, 0, [len(vorbis)], vorbis) + ogg_page(0, 1, [len(tags)], tags),
        'flac': b'fLaC\0\0\0\x22' + info + b'\x84' + len(flac_tags).to_bytes(3, 'big') + flac_tags,
        'bitmap': bitmap,
        'layers': image,
        'webp': b'RIFF' + struct.pack('<I', len(webp)) + webp,
        'jfif': b'\xff\xd8' + jpeg_segment(224, jfif) + b'\xff\xd9',
        'untagged': b'\xff\xd8\xff\xd9',
    }
    overflow = b'OpusTags' + struct.pack('<II', 0, 0xffffffff)
    many = audio_comments(*(f'KEY{i}=ok'.encode() for i in range(300)))
    bad = {
        'broken-sequence': split + ogg_page(1, 3, [len(tail)], tail),
        'missing-continuation': split + ogg_page(0, 2, [len(tail)], tail),
        'truncated-page': split + ogg_page(1, 2, [len(tail)], tail)[:-1],
        'tag-length': head + ogg_page(0, 1, [len(overflow)], overflow),
        'comment-count': b'fLaC\x84' + len(many).to_bytes(3, 'big') + many,
        'bad-bitmap': bitmap[:27],
        'missing-padding': image[:-1],
        'bad-resource': psd + struct.pack('>I', len(resource)) + resource[:10]
                        + bytes.fromhex('ffffffff') + resource[14:],
    }
    for name, payload in {**good, **bad}.items():
        (source / name).write_bytes(payload)
    run('init', 'session', 'Structural fields')
    uid = run('scan', 'session', 'inputs.cci', 'inputs', 'Inputs', '')[0][0]
    run('incremental', 'session', uid)
    run('verify', 'inputs.cci')
    source.rename('offline')
    pending = run('unverified', 'session', uid, '0', '--details')
    assert {row[2] for row in pending} == bad.keys(), pending
    assert not run('unverified', 'session', uid, '0')
    indexed = {}
    for name, payload in {**good, **bad}.items():
        rows = run('locations', 'session', uid, name, '0', '1', '--embedded')
        assert rows[0][4] == '1' and rows[0][9] == hashlib.sha512(payload).hexdigest()
        indexed[name] = {r[2]: r[3] for r in rows if r[0] == 'embedded'}
        if name == 'opus':
            assert [r[4] for r in rows if r[2] == 'ARTIST'] == ['410042', '5a']
    assert indexed['opus']['Input sample rate'] == '44100'
    assert indexed['opus']['TITLE'] == 't' * 255 and indexed['opus']['Channels'] == '2'
    assert indexed['vorbis']['TITLE'] == 'Example' and indexed['vorbis']['Sample rate'] == '48000'
    assert indexed['flac']['ALBUM'] == 'Collection' and indexed['flac']['Bits per sample'] == '24'
    assert indexed['flac']['Sample rate'] == '96000' and indexed['flac']['Channels'] == '2'
    assert indexed['bitmap']['Height'] == '2' and indexed['bitmap']['Top-down rows'] == '1'
    assert indexed['layers']['Width'] == '25' and indexed['layers']['XMP'] == '<X/> '
    assert indexed['webp']['Width'] == '3' and indexed['webp']['Height'] == '4'
    assert indexed['jfif']['JFIF X density'] == '300'
    assert indexed['untagged']['Coverage'].startswith('No supported fields')
    assert '256 fields' in indexed['comment-count']['Coverage']
    assert len(indexed['comment-count']) == 257
    assert indexed['truncated-page']['Codec'] == 'Opus'
    print('Offline Ogg, FLAC, BMP, PSD, WebP and JFIF fields and incomplete metadata passed.')
