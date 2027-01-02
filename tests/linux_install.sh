#!/usr/bin/env bash
# Exercise a real staged installation without touching the user's MIME database.
set -euo pipefail
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
prefix='/opt/CCurate test'
make -s OUT="$1" install DESTDIR="$stage" PREFIX="$prefix"
base=$stage$prefix
export HOME="$stage/home" XDG_CONFIG_HOME="$stage/config" XDG_STATE_HOME="$stage/state"
export XDG_DATA_HOME="$base/share" GTK_A11Y=none GSK_RENDERER=cairo G_DEBUG=fatal-criticals
export PATH="$base/bin:$PATH"
mkdir -p "$HOME"
desktop="$base/share/applications/org.ccurate.desktop.desktop"
test -s "$base/share/ccurate/RobotoMono-Regular-subset.ttf"
test -s "$base/share/ccurate/LICENSE"
test -s "$base/share/icons/hicolor/scalable/apps/org.ccurate.desktop.svg"
test -s "$base/share/mime/packages/org.ccurate.desktop.xml"
for tool in ccurate ccurate-gui ccurate-media; do
    test "$(command -v "$tool")" = "$base/bin/$tool"
    ldd "$base/bin/$tool" > "$stage/$tool.libs"
    if grep 'not found' "$stage/$tool.libs"; then exit 1; fi
done
if command -v desktop-file-validate >/dev/null; then
    desktop-file-validate "$desktop"
fi
grep -qx 'Exec=ccurate-gui %f' "$desktop"
grep -qx 'MimeType=application/x-ccurate-project;' "$desktop"
cd "$HOME"
ccurate init "Example project.ccp" Example
ccurate status "Example project.ccp" >/dev/null
if command -v update-mime-database >/dev/null && command -v gio >/dev/null; then
    update-mime-database "$XDG_DATA_HOME/mime"
    gio info -a standard::content-type "Example project.ccp" > mime.txt
    grep -q 'standard::content-type: application/x-ccurate-project' mime.txt
fi
ccurate gui --smoke
echo 'Staged Linux installation, launcher, runtime libraries and project registration passed.'
