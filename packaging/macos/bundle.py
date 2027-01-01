"""Build and validate a relocatable app using only the local Homebrew toolchain."""

import argparse
from collections import deque
from pathlib import Path
import re
import shutil
import subprocess


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def system(name):
    return name.startswith(('/System/Library/', '/usr/lib/', '/Library/Apple/System/Library/'))


def commands(text):
    """Read command names without splitting paths on whitespace."""
    command = None
    for line in text.splitlines():
        fields = line.strip().split(maxsplit=1)
        if len(fields) != 2:
            continue
        key, value = fields
        if key == 'cmd':
            command = value
        elif command and key in ('name', 'path') and ' (offset ' in value:
            if command in ('LC_LOAD_DYLIB', 'LC_LOAD_WEAK_DYLIB', 'LC_REEXPORT_DYLIB',
                           'LC_LOAD_UPWARD_DYLIB', 'LC_LAZY_LOAD_DYLIB', 'LC_RPATH', 'LC_ID_DYLIB'):
                yield command, value.rsplit(' (offset ', 1)[0]
            command = None


def inspect(path):
    return list(dict.fromkeys(commands(output('otool', '-l', path))))


def expand(name, loader, executable):
    return Path(name.replace('@loader_path', str(loader.parent))
                    .replace('@executable_path', str(executable.parent)))


def resolve(name, loader, executable, search):
    if name.startswith('@rpath/'):
        candidates = [folder / name[7:] for folder in search]
    else:
        candidates = [expand(name, loader, executable)]
    for path in candidates:
        if path.is_absolute() and path.is_file():
            return path.resolve()
    raise RuntimeError(f'{loader} references an unresolved dependency {name}')


def verify(app):
    contents = app / 'Contents'
    libraries = contents / 'Frameworks'
    executables = contents / 'MacOS'
    for folder in (executables, libraries):
        for binary in folder.iterdir():
            if binary.is_symlink() or not binary.is_file():
                raise RuntimeError(f'Unexpected nested file {binary}')
            for kind, name in inspect(binary):
                if kind == 'LC_ID_DYLIB':
                    if name != '@rpath/' + binary.name:
                        raise RuntimeError(f'Unexpected library ID in {binary} for {name}')
                elif system(name):
                    continue
                elif kind == 'LC_RPATH' or not name.startswith('@loader_path/'):
                    raise RuntimeError(f'External reference in {binary} to {name}')
                else:
                    target = expand(name, binary, binary).resolve()
                    if target.parent != libraries.resolve() or not target.is_file():
                        raise RuntimeError(f'{binary} cannot load {target} from Frameworks')
    resources = contents / 'Resources'
    for item in ('share/glib-2.0/schemas/gschemas.compiled',
                 'share/ccurate/RobotoMono-Regular-subset.ttf', 'fonts.conf',
                 'loaders.in', 'build-packages.txt'):
        if not (resources / item).is_file():
            raise RuntimeError(f'Missing resource {item}')
    for module in re.findall(r'^"@CCURATE_MODULES@/([^"]+)"',
                             (resources / 'loaders.in').read_text(), re.MULTILINE):
        if not (libraries / module).is_file():
            raise RuntimeError(f'Missing image loader {module}')


class Bundle:
    def __init__(self, app):
        self.bin = app / 'Contents/MacOS'
        self.lib = app / 'Contents/Frameworks'
        self.resources = app / 'Contents/Resources'
        self.lib.mkdir()
        self.prefix = Path(output('brew', '--prefix'))
        self.cellar = Path(output('brew', '--cellar')).resolve()
        self.pending = deque()
        self.sources = {}
        self.formulae = set()

    def remember(self, path):
        origin = path.resolve()
        if self.cellar in origin.parents:
            parts = origin.relative_to(self.cellar).parts
            self.formulae.add(self.cellar.joinpath(*parts[:2]))

    def add(self, source, executable, search):
        target = self.lib / source.name
        key = source.name.casefold()
        if key in self.sources:
            if self.sources[key] != source:
                raise RuntimeError(f'Ambiguous library name {source.name}')
            return target
        self.sources[key] = source
        self.remember(source)
        shutil.copyfile(source, target)
        target.chmod(0o755)
        self.pending.append((source, target, executable, search))
        return target

    def link(self):
        for exe in self.bin.iterdir():
            self.pending.append((exe, exe, exe, []))
        while self.pending:
            source, target, exe, inherited = self.pending.popleft()
            entries = inspect(source)
            local = [expand(value, source, exe) for kind, value in entries if kind == 'LC_RPATH']
            paths = [*local, *inherited, source.parent, self.prefix / 'lib']
            edits = []
            for kind, value in entries:
                if kind == 'LC_ID_DYLIB':
                    edits.extend(['-id', '@rpath/' + target.name])
                elif system(value):
                    continue
                elif kind == 'LC_RPATH':
                    edits.extend(['-delete_rpath', value])
                else:
                    dependency = resolve(value, source, exe, paths)
                    if self.cellar not in dependency.parents:
                        raise RuntimeError(f'Unexpected non-Homebrew dependency {dependency}')
                    nested = self.add(dependency, exe, [*local, *inherited])
                    prefix = '@loader_path/../Frameworks/' if target.parent == self.bin else '@loader_path/'
                    rewritten = prefix + nested.name
                    if rewritten != value:
                        edits.extend(['-change', value, rewritten])
            if edits:
                subprocess.run(['install_name_tool', *edits, target], check=True)

    def pixbuf(self):
        base = self.prefix / 'lib/gdk-pixbuf-2.0'
        modules = sorted({p.resolve() for p in base.glob('*/loaders/*')
                          if p.suffix in ('.so', '.dylib') and p.is_file()})
        cache = []
        if modules:
            query = self.prefix / 'bin/gdk-pixbuf-query-loaders'
            text = output(query, *modules)
            for module in modules:
                target = self.add(module, self.bin / 'ccurate-media', [])
                text = text.replace(f'"{module}"', f'"@CCURATE_MODULES@/{target.name}"')
            for line in text.splitlines():
                if not line.startswith('#'):
                    cache.append(line)
            if sum(s.startswith('"@CCURATE_MODULES@/') for s in cache) != len(modules):
                raise RuntimeError('Some pixbuf loaders are missing from the generated cache')
        (self.resources / 'loaders.in').write_text('\n'.join(cache) + '\n')

    def data(self):
        share = self.resources / 'share'
        schemas = share / 'glib-2.0/schemas'
        schemas.mkdir(parents=True)
        for source in (self.prefix / 'share/glib-2.0/schemas').glob('org.*.xml'):
            if source.name.startswith(('org.gtk.', 'org.gnome.desktop.')):
                self.remember(source)
                shutil.copyfile(source, schemas / source.name)
        subprocess.run([self.prefix / 'bin/glib-compile-schemas', '--strict', schemas], check=True)
        for name in ('icons/Adwaita', 'icons/hicolor', 'mime', 'poppler'):
            source = self.prefix / 'share' / name
            if source.is_dir():
                self.remember(source)
                shutil.copytree(source, share / name, dirs_exist_ok=True, ignore_dangling_symlinks=True)
        for name in ('hicolor-icon-theme', 'adwaita-icon-theme', 'shared-mime-info', 'poppler-data'):
            keg = self.prefix / 'opt' / name
            if keg.is_dir():
                self.remember(keg)

    def notices(self):
        packages = []
        for keg in sorted(self.formulae):
            package = keg.parent.name + '-' + keg.name
            packages.append(package)
            for source in keg.iterdir():
                if source.name.upper().startswith(('COPYING', 'LICENSE', 'LICENCE', 'NOTICE')) and source.is_file():
                    folder = self.resources / 'licenses' / package
                    folder.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(source, folder / source.name)
        (self.resources / 'build-packages.txt').write_text('\n'.join(packages) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('app', type=Path)
    parser.add_argument('--verify', action='store_true')
    args = parser.parse_args()
    app = args.app.resolve(strict=True)
    if not args.verify:
        bundle = Bundle(app)
        bundle.pixbuf()
        bundle.link()
        bundle.data()
        bundle.notices()
    verify(app)


if __name__ == '__main__':
    main()
