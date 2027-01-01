"""Stage offline manuals and point source references at the build revision."""
import os
from pathlib import Path
import re
import shutil
import sys
from urllib.parse import quote, unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]
FONT = Path('assets/roboto-mono')
LINK = re.compile(r'\]\(([^\s()]+)\)')


def stage(platform, output):
    revision = os.environ.get('GITHUB_SHA', '')
    if not re.fullmatch('[a-f0-9]{40}', revision):
        revision = 'nextgen'
    fonts = {'linux': Path('.'), 'macos': Path('share/ccurate'), 'windows': Path('bin')}
    moved = {FONT: fonts[platform]}
    if platform == 'windows':
        moved[Path('engine/windows/README.md')] = Path('README.md')
        moved[Path('README.md')] = Path('Build.md')
    documents = [Path(name) for name in ('README.md', 'THIRD_PARTY.md', 'engine/catalog/FORMAT.md',
                                        'engine/project/FORMAT.md', 'engine/windows/README.md',
                                        'packaging/macos/README.md')]
    documents.extend(p.relative_to(ROOT) for p in (ROOT / 'docs/nextgen').rglob('*')
                     if p.is_file() and p.suffix.lower() in ('.md', '.pdf', '.png'))
    for src in [*documents, FONT / 'LICENSE', FONT / 'RobotoMono-Regular-subset.ttf']:
        if src.parent == FONT:
            moved[src] = fonts[platform] / src.name
        else:
            moved.setdefault(src, src)

    def destination(match):
        url = urlsplit(match[1])
        if url.scheme or url.netloc or not url.path:
            return match[0]
        path = (ROOT / src.parent / unquote(url.path)).resolve()
        target = path.relative_to(ROOT)
        if not path.exists():
            raise ValueError(f'{src}: missing {target}')
        if target in moved:
            link = Path(os.path.relpath(moved[target], moved[src].parent)).as_posix()
        else:
            kind = 'tree' if path.is_dir() else 'blob'
            link = f'https://github.com/noderblade/CCurate/{kind}/{revision}/{target.as_posix()}'
        return '](' + quote(link, safe='/:') + ('#' + url.fragment if url.fragment else '') + ')'

    for src, relative in moved.items():
        dest = output / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        if src == FONT:
            continue
        if src.suffix == '.md':
            text = (ROOT / src).read_text(encoding='utf-8')
            dest.write_text(LINK.sub(destination, text), encoding='utf-8')
        else:
            shutil.copyfile(ROOT / src, dest)


if __name__ == '__main__':
    stage(sys.argv[1], Path(sys.argv[2]))
