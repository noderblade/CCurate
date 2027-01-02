"""Two PDF pages with distinct solid colors, generated in memory."""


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
