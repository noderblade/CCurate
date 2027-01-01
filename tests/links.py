"""Check local Markdown links and images against files and GitHub section names."""
from pathlib import Path
import re
import sys
from urllib.parse import unquote, urlsplit

# A linked image has two destinations, one for the image and one for the link.
DESTINATION = re.compile(
    r'\]\(\s*(<[^>]+>|(?:[^\s()]|\([^()]*\))+)(?:\s+"[^"]*")?\s*\)'
)


def read_document(path):
    anchors = set()
    links = []
    fence = None
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if fence:
            if fence.fullmatch(line):
                fence = None
            continue
        marker = re.match(r"^ {0,3}(`{3,}|~{3,})", line)
        if marker:
            fence = re.compile(r" {0,3}" + marker[1] + r"+\s*")
            continue
        heading = re.match(r"^ {0,3}#{1,6}\s+(.+)", line)
        if heading:
            title = re.sub(r"\[([^]]*)\]\([^)]+\)", r"\1", heading[1]).strip()
            base = re.sub(r"[^\w -]", "", title.lower()).replace(" ", "-")
            name = base
            index = 0
            while name in anchors:
                index += 1
                name = f"{base}-{index}"
            anchors.add(name)
        line = re.sub(r"(`+).*?\1", "", line)
        reference = re.match(r"^ {0,3}\[[^]]+\]:\s*(<[^>]+>|\S+)", line)
        if reference:
            links.append((number, reference[1].strip("<>")))
        for match in DESTINATION.finditer(line):
            links.append((number, match[1].strip("<>")))
    return anchors, links


def check(root):
    # Keep source tarballs checkable without Git or a network connection.
    paths = list(root.glob("*.md"))
    for directory in ("docs", "engine", "assets", "include", "packaging", "tests", ".github"):
        paths.extend((root / directory).rglob("*.md"))
    documents = {p: read_document(p) for p in sorted(paths)}
    checked = 0
    errors = 0
    for source, (_, links) in documents.items():
        for number, link in links:
            url = urlsplit(link)
            if url.scheme or url.netloc:
                continue
            checked += 1
            path = unquote(url.path)
            parent = root if path.startswith("/") else source.parent
            target = (parent / path.lstrip("/")).resolve() if path else source
            if (root != target and root not in target.parents) or not target.exists():
                reason = "missing local target"
            elif url.fragment and target.suffix == ".md":
                headings = documents[target][0] if target in documents else read_document(target)[0]
                if unquote(url.fragment) in headings:
                    continue
                reason = "missing heading"
            else:
                continue
            errors += 1
            print(f"{source.relative_to(root)}:{number}: {reason}: {link}", file=sys.stderr)
    print(f"{len(documents)} Markdown files, {checked} local links, {errors} errors")
    return int(bool(errors))


if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
    sys.exit(check(root))
