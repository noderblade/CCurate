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
    CC_TEST_DOCKS=1 CC_DESKTOP_TIMEOUT=45 G_DEBUG=fatal-criticals \
        timeout --kill-after=3s 55s "$bin/desktop-jobs" "$runtime/project.ccp" \
        >"$runtime/docking.log" 2>&1
    grep -F 'Detached, restored and redocked' "$runtime/docking.log"

    # Headless Weston has no pointer seat. Give a second Weston a private
    # virtual screen and input device. The client still uses Wayland only.
    xvfb-run -a -s '-screen 0 1800x1100x24' bash -euo pipefail -c '
        runtime=$1
        bin=$2
        unset WAYLAND_DISPLAY
        export LIBGL_ALWAYS_SOFTWARE=1
        weston --no-config --backend=x11 --shell=kiosk-shell.so --width=1600 --height=960 \
            --socket=wayland-menu --idle-time=0 >"$runtime/menu-server.log" 2>&1 &
        compositor=$!
        trap "kill $compositor 2>/dev/null || true" EXIT
        export WAYLAND_DISPLAY=wayland-menu
        for i in {1..100}; do
            [[ -S $runtime/$WAYLAND_DISPLAY ]] && break
            kill -0 "$compositor"
            sleep 0.1
        done
        log=$runtime/appearance.log
        CC_TEST_APPEARANCE=1 CC_TEST_APPEARANCE_POINTER=1 CC_DESKTOP_TIMEOUT=20 \
            G_DEBUG=fatal-criticals WAYLAND_DEBUG=client timeout --kill-after=3s 25s \
            "$bin/desktop-jobs" "$runtime/project.ccp" >"$log" 2>"$runtime/menu-client.log" &
        client=$!
        for i in {1..150}; do
            grep -q "^Appearance target " "$log" 2>/dev/null && break
            kill -0 "$client"
            sleep 0.1
        done
        read -r _ _ x y < <(grep "^Appearance target " "$log")
        xdotool mousemove "$x" "$y" sleep 0.25 click 1
        wait "$client"
        grep -F "Appearance opened" "$log"
        # The GTK test verifies that the settings page is mapped inside
        # the workspace. The pointer event must have reached this client.
        grep -Eq "wl_pointer[@#][0-9]+\.button\(" "$runtime/menu-client.log"
    ' _ "$runtime" "$bin"
fi
