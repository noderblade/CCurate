#!/usr/bin/env bash
# Stage, relocate, validate and sign a self-contained macOS application.
set -euo pipefail

out=$1
archive=$2
identity=${CCURATE_SIGN_IDENTITY:--}
profile=${CCURATE_NOTARY_PROFILE:-}
if [[ -n "$profile" && "$identity" == "-" ]]; then
    echo "Notarization requires a Developer ID signing identity." >&2
    exit 1
fi
stage=$(mktemp -d "${TMPDIR:-/tmp}/ccurate-bundle.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
app="$stage/CCurate.app"
bin="$app/Contents/MacOS"
resources="$app/Contents/Resources"
mkdir -p "$bin" "$resources/share/ccurate" "$(dirname "$archive")"
install -m 644 vendor/Raven/third_party/roboto-mono/{RobotoMono-Regular-subset.ttf,LICENSE} "$resources/share/ccurate/"
plutil -lint packaging/macos/Info.plist
install -m 644 packaging/macos/Info.plist "$app/Contents/Info.plist"
install -m 644 README.md THIRD_PARTY.md packaging/macos/fonts.conf "$resources/"
cp -R docs/nextgen "$resources/"
for tool in ccurate ccurate-media ccurate-gui; do
    install -m 755 "$out/$tool" "$bin/$tool"
done
python3 packaging/macos/bundle.py "$app"

sign=(codesign --force --sign "$identity")
if [[ "$identity" != "-" ]]; then
    sign+=(--timestamp --options runtime)
fi
for library in "$app"/Contents/Frameworks/*; do
    "${sign[@]}" "$library"
done
for tool in ccurate ccurate-media; do
    "${sign[@]}" "$bin/$tool"
done
"${sign[@]}" "$app"
codesign --verify --deep --strict "$app"
if [[ -n "$profile" ]]; then
    ditto -c -k --keepParent "$app" "$stage/notary.zip"
    xcrun notarytool submit "$stage/notary.zip" --keychain-profile "$profile" --wait
    xcrun stapler staple "$app"
    xcrun stapler validate "$app"
fi
COPYFILE_DISABLE=1 tar -czf "$stage/package.tar.gz" -C "$stage" CCurate.app
mv -f "$stage/package.tar.gz" "$archive"
