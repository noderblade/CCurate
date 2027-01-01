#!/usr/bin/env bash
# Relocate to a path containing spaces and exercise the bundled siblings.
set -euo pipefail
stage=$(mktemp -d "${TMPDIR:-/tmp}/ccurate-test.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
mkdir "$stage/Installed application" "$stage/home"
tar -xzf "$1" -C "$stage/Installed application"
app="$stage/Installed application/CCurate.app"
bin="$app/Contents/MacOS"
codesign --verify --deep --strict "$app"
python3 packaging/macos/bundle.py --verify "$app"
test -s "$app/Contents/Resources/build-packages.txt"
test -s "$app/Contents/Resources/share/glib-2.0/schemas/gschemas.compiled"
test -s "$app/Contents/Resources/share/ccurate/RobotoMono-Regular-subset.ttf"
for tool in ccurate ccurate-gui ccurate-media; do
    test -x "$bin/$tool"
    otool -L "$bin/$tool"
done
export HOME="$stage/home" XDG_CONFIG_HOME="$stage/home/config" XDG_STATE_HOME="$stage/home/state"
# Neither GUI nor helper can depend on the build shell's data paths.
unset DYLD_LIBRARY_PATH DYLD_FRAMEWORK_PATH GDK_PIXBUF_MODULE_FILE GDK_PIXBUF_MODULEDIR
export XDG_DATA_DIRS="$stage/empty" GSETTINGS_SCHEMA_DIR="$stage/empty"
export DYLD_FALLBACK_LIBRARY_PATH=/usr/lib
export GTK_A11Y=none GSK_RENDERER=cairo
"$bin/ccurate" help >/dev/null
python3 tests/media.py "$bin/ccurate"
# Route through the command line to detect a missed or misplaced GUI companion.
"$bin/ccurate" gui --smoke
# Registration of image loaders, fonts and settings must not modify signed resources.
codesign --verify --deep --strict "$app"
