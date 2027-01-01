#!/usr/bin/env bash
# Test the files as shipped. Only use the archive from the current build.
set -euo pipefail

stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
bin="$stage/Installed application"
mkdir "$bin" "$stage/home"
tar -xzf "$1" -C "$bin"
for tool in ccurate ccurate-gui ccurate-media; do
    test -x "$bin/$tool"
    ldd "$bin/$tool" >"$stage/$tool.libs"
    if grep -Ei 'not found|libsqlite[0-9]*\.so' "$stage/$tool.libs"; then
        echo "Check the runtime dependencies of $tool." >&2
        exit 1
    fi
done
test -s "$bin/RobotoMono-Regular-subset.ttf"
test -s "$bin/LICENSE"
test -s "$bin/THIRD_PARTY.md"
test -s "$bin/docs/nextgen/Status.md"
test -s "$bin/packaging/linux/org.ccurate.desktop.desktop"
export HOME="$stage/home" XDG_CONFIG_HOME="$stage/home/config" XDG_STATE_HOME="$stage/home/state"
export GTK_A11Y=none GSK_RENDERER=cairo G_DEBUG=fatal-criticals
"$bin/ccurate" help >/dev/null
"$bin/ccurate" gui --smoke
python3 tests/media.py "$bin/ccurate"
echo "Relocated Linux application, GUI launcher and media helper passed"
