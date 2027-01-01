#!/usr/bin/env bash
# Run only against our own compositor, even on a developer's desktop.
set -euo pipefail

gui=${1:-out/ccurate-gui}
runtime=$(mktemp -d /tmp/ccurate-wayland.XXXXXXXX)
server=
cleanup() {
    local status=$?
    if [[ -n $server ]]; then
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    fi
    if (( status != 0 )); then
        tail -n 100 "$runtime"/*.log >&2 || true
    fi
    rm -rf -- "$runtime"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
unset DISPLAY WAYLAND_SOCKET WAYLAND_DISPLAY
export XDG_RUNTIME_DIR="$runtime" XDG_CONFIG_HOME="$runtime/config" XDG_CACHE_HOME="$runtime/cache"
socket=wayland-ccurate
timeout --kill-after=3s 100s weston --no-config --backend=headless --socket="$socket" \
    --idle-time=0 >"$runtime/weston.log" 2>&1 &
server=$!
for _ in {1..100}; do
    if [[ -S $runtime/$socket ]] || ! kill -0 "$server" 2>/dev/null; then
        break
    fi
    sleep 0.1
done
if [[ ! -S $runtime/$socket ]]; then
    echo "Weston did not start its private Wayland socket" >&2
    exit 1
fi

export XDG_STATE_HOME="$runtime/state" XDG_DATA_HOME="$runtime/data"
export WAYLAND_DISPLAY="$socket" GDK_BACKEND=wayland GSK_RENDERER=cairo GTK_A11Y=none
WAYLAND_DEBUG=client G_DEBUG=fatal-criticals \
    timeout --kill-after=3s 20s "$gui" --smoke 2>"$runtime/client.log"
# A clean exit alone would miss a no-op smoke mode. Require a real frame.
if ! grep -Eq 'wl_surface[@#][0-9]+\.attach\(wl_buffer[@#]' "$runtime/client.log"; then
    echo "The GUI did not submit a buffer to Wayland" >&2
    exit 1
fi
echo "Native Wayland smoke test passed"

if [[ ${2:-} == --docking ]]; then
    bin=$(dirname "$gui")
    mkdir "$runtime/source"
    printf 'sample\n' >"$runtime/source/original"
    "$bin/ccurate" init "$runtime/project.ccp" "Wayland project"
    "$bin/ccurate" scan "$runtime/project.ccp" "$runtime/volume.cci" "$runtime/source" "Volume" ""
    # Exercise the menu on the native Wayland backend with a real
    # compositor. No physical display or global keyboard injection.
    CC_TEST_APPEARANCE=1 CC_DESKTOP_TIMEOUT=15 G_DEBUG=fatal-criticals \
        timeout --kill-after=3s 18s "$bin/desktop-jobs" "$runtime/project.ccp" \
        >"$runtime/appearance.log" 2>&1
    grep -F 'Appearance opened' "$runtime/appearance.log"
    CC_TEST_DOCKS=1 CC_DESKTOP_TIMEOUT=45 G_DEBUG=fatal-criticals \
        timeout --kill-after=3s 55s "$bin/desktop-jobs" "$runtime/project.ccp" \
        >"$runtime/docking.log" 2>&1
    grep -F 'Detached, restored and redocked' "$runtime/docking.log"
fi
