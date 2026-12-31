#!/usr/bin/env bash
# Run only the staged application. A missing transitive DLL must fail CI.
set -euo pipefail
bundle=$(realpath "$1")
file=$(cygpath -aw "$2")
cd "$bundle"
unset GSK_RENDERER GTK_PATH GTK_DATA_PREFIX GSETTINGS_SCHEMA_DIR XDG_DATA_DIRS
export GTK_A11Y=none G_DEBUG=fatal-criticals
system=$(cygpath -S)
windows=$(cygpath -W)
export PATH="$system:$windows"
./bin/ccurate-reader.exe verify "$file"
./bin/ccurate-gui.exe --smoke
