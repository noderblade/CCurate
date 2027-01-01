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
for tool in ccurate ccurate-gui ccurate-media; do
    test -x "$bin/$tool"
    otool -L "$bin/$tool"
done
export HOME="$stage/home" XDG_CONFIG_HOME="$stage/home/config" XDG_STATE_HOME="$stage/home/state"
export GTK_A11Y=none GSK_RENDERER=cairo
"$bin/ccurate" help >/dev/null
python3 tests/media.py "$bin/ccurate"
# Route through the command line to detect a missed or misplaced GUI companion.
"$bin/ccurate" gui --smoke
