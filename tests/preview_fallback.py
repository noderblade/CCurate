"""Real single-color fixtures. Decode without external pixbuf readers or savers."""
import base64
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import tempfile
import zlib

from pdf_fixture import pdf

images = {
    "bmp": (
        "Qk22AQAAAAAAADYAAAAoAAAAEAAAAAgAAAABABgAAAAAAIABAADEDgAAxA4AAAAAAAAAAAAAAF33AF33AF33AF33"
        "AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33"
        "AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33"
        "AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33"
        "AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33"
        "AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33"
        "AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33AF33"
    ),
    "gif": (
        "R0lGODdhEAAIAIEAAPddAAAAAAAAAAAAACwAAAAAEAAIAAAIFQABCBxIsKDBgwgTKlzIsKHDhwgDAgA7"
    ),
    "tiff": (
        "SUkqAAgAAAAKAAABBAABAAAAEAAAAAEBBAABAAAACAAAAAIBAwADAAAAhgAAAAMBAwABAAAAAQAAAAYBAwABAAAA"
        "AgAAABEBBAABAAAAjAAAABUBAwABAAAAAwAAABYBBAABAAAACAAAABcBBAABAAAAgAEAABwBAwABAAAAAQAAAAAA"
        "AAAIAAgACAD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3"
        "XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3"
        "XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3"
        "XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3"
        "XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3"
        "XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQD3XQA="
    ),
    "webp": (
        "UklGRhwAAABXRUJQVlA4TBAAAAAvD8ABAAfQrt5H/wMR0f8A"
    ),
    "jpeg": (
        "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIs"
        "IxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIy"
        "MjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAAIABADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAA"
        "AAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAk"
        "M2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKT"
        "lJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QA"
        "HwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdh"
        "cRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hp"
        "anN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk"
        "5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwAooor8/P0w/9k="
    ),
    "png": (
        "iVBORw0KGgoAAAANSUhEUgAAABAAAAAICAIAAAB/FOjAAAAAFUlEQVR4nGP8HstAEmAiTfmoBuIAABTVAWThoMp4"
        "AAAAAElFTkSuQmCC"
    ),
}

reader = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as work:
    def inspect(name, content, ok=True):
        item = Path(work) / name
        item.write_bytes(content)
        cp = subprocess.run([reader, "inspect", item, "0"], capture_output=True, timeout=7,
                            env=dict(os.environ, GDK_PIXBUF_MODULE_FILE=os.devnull))
        if not ok:
            assert cp.returncode == 1 and not cp.stdout and b"FFmpeg" in cp.stderr, cp.stderr
            return
        assert cp.returncode == 0, (name, cp.stderr)
        header, payload = cp.stdout.split(b"\n", 1)
        fields = header.split(b"\t")
        assert fields[0] == b"CCPV1" and fields[2:4] == [b"0", b"1"]
        assert payload.startswith(b"\x89PNG\r\n\x1a\n")
        return base64.b64decode(fields[4]), payload

    for kind, blob in images.items():
        facts, image = inspect("image." + kind, base64.b64decode(blob))
        assert struct.unpack_from(">II", image, 16) == (1024, 512), (kind, facts)
        if kind in ("webp", "bmp", "gif", "tiff"):
            assert b"FFmpeg / " + kind.encode() in facts
        # The leftmost RGB sample on row zero is independent of the PNG filter.
        offset = 8
        chunks = []
        while offset < len(image):
            size = struct.unpack_from(">I", image, offset)[0]
            if image[offset + 4:offset + 8] == b"IDAT":
                chunks.append(image[offset + 8:offset + 8 + size])
            offset += size + 12
        data = zlib.decompress(b"".join(chunks))
        assert data[1] > 220 and 70 <= data[2] <= 110 and data[3] < 20, (kind, data[:5])
    inspect("broken.gif", b"GIF89a", ok=False)
    inspect("test.txt", b"CCurate preview")
print("Local PNG output and JPEG, PNG, GIF, WebP, TIFF, BMP without pixbuf codecs passed")


def changed_pdf(replace):
    with tempfile.TemporaryDirectory() as work:
        folder = Path(work) / "current"
        folder.mkdir()
        item = folder / "pages.pdf"
        item.write_bytes(pdf())
        with subprocess.Popen([reader, "inspect", item, "1"], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              env=dict(os.environ, CC_TEST_PAUSE_PDF="1")) as child:
            try:
                assert select.select([child.stdout], [], [], 10)[0], "PDF render did not finish"
                assert child.stdout.read(1) == b"!", "Missing PDF render marker"
                if replace:
                    # Preserve the open inode, even its ctime, but bind the same
                    # path to another regular file of identical size and content.
                    folder.rename(Path(work) / "previous")
                    folder.mkdir()
                    item.write_bytes(pdf())
                else:
                    with item.open("ab") as stream:
                        stream.write(b"\n")
                output, error = child.communicate(b"x", timeout=10)
                assert child.returncode == 1 and not output, (child.returncode, error)
                assert b"PDF    Source changed during decoding" in error, error
            finally:
                if child.poll() is None:
                    child.kill()


changed_pdf(False)
changed_pdf(True)
print("PDF preview discarded after in-place modification and path replacement")
