#!/usr/bin/env bash
# Assemble a new directory. Never merge DLLs from different toolchains.
set -euo pipefail

out=$1
package=$2
if [[ $MSYSTEM != UCRT64 || $MINGW_PREFIX != /ucrt64 ]]; then
    echo 'Build the Windows bundle from the MSYS2 UCRT64 shell.' >&2
    exit 1
fi
if [[ -e $package ]]; then
    echo "Choose a new package directory or move the existing $package first." >&2
    exit 1
fi
mkdir -p "$(dirname "$package")"
stage=$(mktemp -d "$package.tmp.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
mkdir -p "$stage/bin" "$stage/share/glib-2.0/schemas" "$stage/share/icons"
cp "$out/ccurate-reader.exe" "$out/ccurate-gui.exe" "$stage/bin/"
cp engine/windows/README.md THIRD_PARTY.md "$stage/"
cp vendor/Raven/third_party/roboto-mono/{RobotoMono-Regular-subset.ttf,LICENSE} "$stage/bin/"

# Only import libraries resolved from this UCRT64 installation. The
# Windows loader supplies system components. Read each import table once.
declare -A seen=()
queue=("$stage/bin/ccurate-reader.exe" "$stage/bin/ccurate-gui.exe")
for ((i=0; i<${#queue[@]}; ++i)); do
    objdump -p "${queue[i]}" >"$stage/imports.txt"
    while read -r name; do
        [[ -n $name && $name != *'/'* && $name != *'\'* ]] || exit 1
        key=${name,,}
        if [[ -v seen[$key] || ! -f $MINGW_PREFIX/bin/$name ]]; then
            continue
        fi
        seen[$key]=1
        cp "$MINGW_PREFIX/bin/$name" "$stage/bin/$name"
        queue+=("$stage/bin/$name")
    done < <(awk '/DLL Name:/ { sub(/\r$/, "", $3); print $3 }' "$stage/imports.txt")
done
rm "$stage/imports.txt"
test -f "$stage/bin/libgtk-4-1.dll"
cp "$MINGW_PREFIX/share/glib-2.0/schemas/gschemas.compiled" "$stage/share/glib-2.0/schemas/"
for theme in Adwaita hicolor; do
    if [[ -d $MINGW_PREFIX/share/icons/$theme ]]; then
        cp -R "$MINGW_PREFIX/share/icons/$theme" "$stage/share/icons/"
    fi
done
# Keep the toolchain's third-party notices and exact package versions
# with the artifact. No downloaded binaries are added to the repository.
cp -R "$MINGW_PREFIX/share/licenses" "$stage/share/"
pacman -Q | awk '/^mingw-w64-ucrt-x86_64-/ { print }' >"$stage/build-packages.txt"
mv "$stage" "$package"
trap - EXIT
