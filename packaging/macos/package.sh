#!/usr/bin/env bash
# Development bundle. The three programs use the installed Homebrew libraries.
set -euo pipefail

out=$1
archive=$2
stage=$(mktemp -d "${TMPDIR:-/tmp}/ccurate-bundle.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
app="$stage/CCurate.app"
bin="$app/Contents/MacOS"
resources="$app/Contents/Resources"
mkdir -p "$bin" "$resources" "$(dirname "$archive")"
install -m 644 vendor/Raven/third_party/roboto-mono/{RobotoMono-Regular-subset.ttf,LICENSE} "$bin/"
plutil -lint packaging/macos/Info.plist
install -m 644 packaging/macos/Info.plist "$app/Contents/Info.plist"
install -m 644 README.md THIRD_PARTY.md "$resources/"
cp -R docs/nextgen "$resources/"
for tool in ccurate ccurate-media ccurate-gui; do
    install -m 755 "$out/$tool" "$bin/$tool"
    codesign --force --sign - "$bin/$tool"
done
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
COPYFILE_DISABLE=1 tar -czf "$stage/package.tar.gz" -C "$stage" CCurate.app
mv -f "$stage/package.tar.gz" "$archive"
