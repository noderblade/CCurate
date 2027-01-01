"""Run with xdotool in a dedicated Xvfb session.

Use 1280x720 for --home, 1280x800 or 1920x1200 for --scale and 1600x900 otherwise.
"""

import base64
import configparser
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def command(*args):
    return subprocess.check_output(args, text=True, timeout=12).strip()


def wait_for(predicate, seconds=10):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.1)
    raise RuntimeError("The expected desktop state did not appear")


def click(x, y):
    command("xdotool", "mousemove", str(x), str(y), "sleep", "0.12", "click", "1")
    time.sleep(0.25)


def key(key_name):
    command("xdotool", "key", key_name)
    time.sleep(0.3)


def workspace(engine, project):
    state = configparser.ConfigParser(interpolation=None)
    state.read_string(base64.b64decode(command(engine, "layout-load", project)).decode())
    return state


def exercise_layouts(engine, project):
    plan = command(engine, "plan", project)
    position = workspace(engine, project)["group0"].getint("pos")
    grip = position + 51
    command("xdotool", "mousemove", str(grip), "180", "mousedown", "1", "sleep", "0.2",
            "mousemove", str(grip + 52), "180", "sleep", "0.2", "mousemove", str(grip + 90), "180",
            "sleep", "0.2", "mouseup", "1")
    key("ctrl+alt+s")
    wait_for(lambda: workspace(engine, project)["group0"].getint("pos") > position)
    key("ctrl+alt+z")
    key("ctrl+alt+s")
    wait_for(lambda: workspace(engine, project)["group0"].getint("pos") == position)
    for count, name in enumerate(["Files", "Overview"], start=1):
        if count == 2:
            key("ctrl+b")
        # Focus the live field even while the menu is being laid out.
        key("ctrl+alt+n")
        command("xdotool", "type", "--delay", "60", name)
        key("Return")
        wait_for(lambda: workspace(engine, project)["ui"].getint("presets") == count)
        assert workspace(engine, project)[f"preset{count - 1}"]["name"] == name
    # Anchor to the focused name entry. The popover's position and row
    # height vary across fonts, GTK versions and desktop scaling settings.
    key("ctrl+alt+n")
    key("Tab")  # Save
    key("Tab")  # Apply the first name in sorted order
    key("Return")
    key("ctrl+alt+s")
    wait_for(lambda: workspace(engine, project)["group0"].getint("active") == 1)
    assert workspace(engine, project)["ui"].getint("presets") == 2
    key("ctrl+alt+z")
    key("ctrl+alt+s")
    wait_for(lambda: workspace(engine, project)["group0"].getint("active") == 0)
    key("ctrl+alt+n")
    key("Tab")
    key("Tab")
    key("Tab")  # Delete the first name
    key("Return")
    assert workspace(engine, project)["ui"].getint("presets") == 2
    key("Return")
    wait_for(lambda: workspace(engine, project)["ui"].getint("presets") == 1)
    assert workspace(engine, project)["preset0"]["name"] == "Overview"
    assert command(engine, "plan", project) == plan


def exercise_splits(engine, project):
    plan = command(engine, "plan", project)
    key("ctrl+b")
    key("ctrl+alt+Right")
    key("ctrl+alt+Down")
    key("ctrl+alt+Left")
    key("ctrl+alt+Up")
    key("ctrl+alt+g")
    # Stay within the Xvfb screen, even on GTK versions that cap window sizes.
    command("xdotool", "windowsize", "--sync", command("xdotool", "getwindowfocus"),
            "1220", "730")
    time.sleep(0.6)
    key("ctrl+alt+s")
    wait_for(lambda: workspace(engine, project)["ui"].getint("groups") == 7)
    state = workspace(engine, project)
    assert 1150 < state["ui"].getint("window-width") < 1350, dict(state["ui"])
    assert state["ui"].getint("active") == 6
    for i, (anchor, edge) in enumerate([(0, 1), (3, 3), (4, 0), (5, 2)], start=3):
        group = state[f"group{i}"]
        assert group.getint("anchor") == anchor and group.getint("edge") == edge
        assert group.getint("tabs") == 1
        assert state[f"tab{i}.0"].getint("view") == 0
    assert state["group6"].getboolean("locked")
    assert command(engine, "plan", project) == plan


def exercise_restored_splits(engine, project):
    plan = command(engine, "plan", project)
    small = workspace(engine, project)
    key("ctrl+alt+s")
    wait_for(lambda: workspace(engine, project)["ui"].getint("window-width") > 1400)
    wide = workspace(engine, project)
    assert wide["ui"].getint("window-height") > small["ui"].getint("window-height")
    assert wide["group0"].getint("pos") == small["group0"].getint("pos")
    for group, axis in [(3, "width"), (4, "height"), (5, "width"), (6, "height")]:
        before = small[f"group{group}"].getint("pos") / small["ui"].getint(f"dock-{axis}")
        after = wide[f"group{group}"].getint("pos") / wide["ui"].getint(f"dock-{axis}")
        assert before > 0.02 and abs(before - after) < 0.02, (group, before, after)
    print("Nested split proportions survived a restart at a different window size.")

    def verify(shortcut, test):
        key(shortcut)
        key("ctrl+alt+s")
        wait_for(lambda: test(workspace(engine, project)))

    verify("ctrl+alt+space", lambda w: w["ui"].getint("maximized") == 7)
    assert workspace(engine, project)["group6"].getboolean("locked")
    verify("ctrl+alt+space", lambda w: w["ui"].getint("maximized") == 0)
    verify("ctrl+alt+Return", lambda w: w["group5"].getint("tabs") == 2)
    verify("ctrl+alt+z", lambda w: w["group6"].getint("tabs") == 1)
    verify("ctrl+alt+r", lambda w: w["ui"].getint("groups") == 3)
    verify("ctrl+alt+z", lambda w: w["ui"].getint("groups") == 7)
    assert workspace(engine, project)["group6"].getboolean("locked")
    verify("ctrl+w", lambda w: w["group6"].getint("tabs") == 0)
    # Close a group in the middle and reuse its slot under a different leaf.
    key("ctrl+b")
    verify("ctrl+alt+Page_Up", lambda w: w["ui"].getint("active") == 5)
    key("ctrl+alt+Page_Up")
    verify("ctrl+alt+Page_Up", lambda w: w["ui"].getint("active") == 3)
    verify("ctrl+w", lambda w: w["group3"].getint("tabs") == 0)
    key("ctrl+b")
    verify("ctrl+alt+Down", lambda w: w["group3"].getint("edge") == 3)
    assert workspace(engine, project)["ui"].getint("groups") == 7
    assert command(engine, "plan", project) == plan


def exercise_group_lock(engine, project):
    plan = command(engine, "plan", project)

    def active_view(state, group):
        index = state[f"group{group}"].getint("active")
        return state[f"tab{group}.{index}"].getint("view") if index >= 0 else None

    def saved_view(group, view):
        key("ctrl+alt+s")
        wait_for(lambda: active_view(workspace(engine, project), group) == view)

    # Main was locked in a previous process. Find gets the next available group.
    key("ctrl+k")
    saved_view(1, 9)
    state = workspace(engine, project)
    assert state["group0"].getboolean("locked")
    assert active_view(state, 0) == 0
    # A user move overrides a lock. Undo returns the original live Find tab.
    key("ctrl+m")
    saved_view(2, 9)
    key("ctrl+m")
    saved_view(0, 9)
    key("ctrl+alt+z")
    saved_view(2, 9)
    assert active_view(workspace(engine, project), 0) == 0
    key("ctrl+w")
    key("ctrl+alt+s")
    wait_for(lambda: active_view(workspace(engine, project), 2) != 9)
    key("ctrl+alt+z")
    saved_view(2, 9)
    # Lock lower, then open Jobs. The last unlocked group must remain available.
    key("ctrl+alt+g")
    key("ctrl+l")
    saved_view(1, 7)
    key("ctrl+alt+g")
    key("ctrl+alt+s")
    state = workspace(engine, project)
    assert state["group2"].getboolean("locked")
    assert not state["group1"].getboolean("locked")
    key("ctrl+alt+r")
    key("ctrl+alt+s")
    wait_for(lambda: not workspace(engine, project)["group0"].getboolean("locked"))
    key("ctrl+alt+z")
    key("ctrl+alt+s")
    wait_for(lambda: workspace(engine, project)["group0"].getboolean("locked"))
    assert workspace(engine, project)["group2"].getboolean("locked")
    assert command(engine, "plan", project) == plan


def exercise_folder(engine, project, split):
    plan = command(engine, "plan", project)
    key("slash")
    command("xdotool", "type", "--delay", "60", "story")
    key("Return")
    key("ctrl+t")
    key("ctrl+shift+s")
    # Wait for the worker to replace the original three rows and GTK to lay
    # out the filtered row before addressing its checkbox by screen position.
    time.sleep(0.65)
    click(split + 79, 199)
    key("ctrl+alt+s")
    def saved_story():
        tab = workspace(engine, project)["tab0.1"]
        return tab.get("filter") == "story" and tab.get("marks")

    wait_for(saved_story)
    tab = workspace(engine, project)["tab0.1"]
    assert tab.getboolean("created") and tab.getint("sort") == -1, dict(tab)
    assert base64.b64decode(tab["marks"]) == b"story.txt\0", dict(tab)
    assert tab["marked-catalog"] == command(engine, "status", project).splitlines()[1].split("\t")[20]
    assert command(engine, "plan", project) == plan


def focus_app(proc):
    window = command("xdotool", "search", "--sync", "--onlyvisible",
                     "--pid", str(proc.pid), "--name", "CCurate").splitlines()[0]
    command("xdotool", "windowfocus", window)
    time.sleep(1.0)


def exercise_home(root, bin_dir):
    engine = bin_dir / "ccurate"
    source = root / "mount"
    source.mkdir()
    project = root / "keyboard.ccp"
    recent = root / "config" / "ccurate" / "last-project"
    env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"),
               XDG_STATE_HOME=str(root / "state"), GTK_A11Y="none",
               GDK_BACKEND="x11", GSK_RENDERER="cairo", G_DEBUG="fatal-criticals")
    proc = subprocess.Popen([bin_dir / "ccurate-gui"], env=env)
    try:
        focus_app(proc)
        window = command("xdotool", "getwindowfocus")
        screen = list(map(int, command("xdotool", "getdisplaygeometry").split()))

        def fits():
            geometry = command("xdotool", "getwindowgeometry", "--shell", window)
            size = dict(line.split("=", 1) for line in geometry.splitlines())
            assert int(size["WIDTH"]) <= screen[0] and int(size["HEIGHT"]) <= screen[1]

        fits()
        key("F1")
        key("Escape")
        key("ctrl+3")
        command("xdotool", "type", str(source))
        key("Return")
        fits()
        key("ctrl+w")
        assert not recent.exists() and not list(source.iterdir())
        key("ctrl+2")
        key("Escape")
        key("ctrl+1")
        for text in [str(source), "Quick index"]:
            command("xdotool", "type", text)
            key("Return")
        assert not project.exists() and not recent.exists()
        command("xdotool", "type", str(project))
        key("Return")
        wait_for(lambda: recent.exists() and recent.read_text() == str(project))

        def review_ready():
            if command(engine, "layout-load", project):
                return True
            key("ctrl+alt+s")
            return False

        wait_for(review_ready)
        fits()
        key("F10")
        assert proc.wait(timeout=10) == 0
        state = workspace(engine, project)
        active = state["group0"].getint("active")
        assert state[f"tab0.{active}"].getint("view") == 8
        assert not list(root.glob("*.cci")) and not list(source.iterdir())
        assert len(command(engine, "status", project).splitlines()) == 1
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=5)


def exercise_scale(root, bin_dir):
    engine = bin_dir / "ccurate"
    project = root / "zoom.ccp"
    source = root / "test-drive"
    source.mkdir()
    (source / "sample").write_bytes(b"test")
    command(engine, "init", project, "Compact")
    uid = command(engine, "scan", project, root / "first.cci", source, "Media drive", "")
    command(engine, "unbind", project, uid)
    env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"),
               XDG_STATE_HOME=str(root / "state"), GTK_A11Y="none",
               GDK_BACKEND="x11", GSK_RENDERER="cairo", G_DEBUG="fatal-criticals")
    width, height = map(int, command("xdotool", "getdisplaygeometry").split())
    for scale in (100, 150, 200, 400):
        layout = (f"[ui]\ngroups=3\nactive=0\nscale={scale}\n"
                  f"[group0]\ntabs=1\nactive=0\npos=270\n[tab0.0]\nview=1\nid={uid}\npath=\n")
        command(engine, "layout-save", project, base64.b64encode(layout.encode()).decode())
        proc = subprocess.Popen([bin_dir / "ccurate-gui", project], env=env)
        try:
            focus_app(proc)
            win = command("xdotool", "getwindowfocus")
            command("xdotool", "windowsize", win, str(width), str(height))
            key("ctrl+alt+s")
            wait_for(lambda: "window-width" in workspace(engine, project)["ui"])
            state = workspace(engine, project)
            assert state["ui"].getint("scale") == scale
            assert state["tab0.0"]["id"] == uid
            geometry = command("xdotool", "getwindowgeometry", "--shell", win)
            size = dict(line.split("=", 1) for line in geometry.splitlines())
            assert int(size["WIDTH"]) <= width and int(size["HEIGHT"]) <= height, size
            key("F1")
            wait_for(lambda: "Keyboard help" in command("xdotool", "getwindowname", win))
            key("End")
            key("Home")
            key("Escape")
            wait_for(lambda: command("xdotool", "getwindowname", win) == "CCurate")
            key("ctrl+0")
            key("F10")
            assert proc.wait(timeout=10) == 0
            assert workspace(engine, project)["ui"].getint("scale") == 100
            assert not command(engine, "plan", project)
            print(f"Files at {width} x {height}, {scale}% zoom, reset and save passed.")
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=5)


def exercise_navigation(root, bin_dir):
    engine = bin_dir / "ccurate"
    project = root / "browse.ccp"
    source = root / "drive"
    folder = source / "Travel"
    folder.mkdir(parents=True)
    (folder / "landscape.txt").write_text("one photograph", encoding="utf-8")
    command(engine, "init", project, "Browse")
    uid = command(engine, "scan", project, root / "source.cci", source, "Field drive", "")
    command(engine, "unbind", project, uid)
    layout = (f"[ui]\ngroups=3\nactive=0\nscale=150\n"
              f"[group0]\ntabs=1\nactive=0\npos=270\n[tab0.0]\nview=1\nid={uid}\npath=\n")
    command(engine, "layout-save", project, base64.b64encode(layout.encode()).decode())
    env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"),
               XDG_STATE_HOME=str(root / "state"), GTK_A11Y="none",
               GDK_BACKEND="x11", GSK_RENDERER="cairo", G_DEBUG="fatal-criticals")
    proc = subprocess.Popen([bin_dir / "ccurate-gui", project], env=env)

    def state():
        key("ctrl+alt+s")
        time.sleep(0.35)
        return workspace(engine, project)

    def path():
        return base64.b64decode(state()["tab0.0"]["path"])

    try:
        focus_app(proc)
        key("Home")
        key("Right")
        assert path() == b"Travel"
        key("Home")
        # Explorer shortcuts must not change the file selected in the background.
        rows = command(engine, "search", project, "landscape", "0", "10")
        key("ctrl+alt+j")
        key("F5")
        key("F8")
        key("ctrl+p")
        key("ctrl+x")
        assert state()["ui"].getint("active") == 0
        assert command(engine, "search", project, "landscape", "0", "10") == rows
        assert not command(engine, "plan", project)
        key("Escape")
        key("alt+Right")
        tab = state()["tab0.0"]
        assert tab.getfloat("scroll-x") > 0, dict(tab)
        assert base64.b64decode(tab["path"]) == b"Travel"
        key("alt+Left")
        key("F3")
        assert state()["ui"].getint("active") != 0
        key("Escape")
        assert state()["ui"].getint("active") == 0
        key("ctrl+d")
        assert state()["ui"].getint("active") != 0
        key("Escape")
        assert state()["ui"].getint("active") == 0
        key("Left")
        assert path() == b""
        key("alt+shift+Right")
        assert path() == b"Travel"
        key("ctrl+alt+j")
        key("shift+F10")
        key("Escape")
        assert path() == b"Travel"
        key("Return")
        assert path() == b""
        key("alt+shift+Left")
        assert path() == b"Travel"
        key("alt+shift+Right")
        assert path() == b""
        key("ctrl+k")
        command("xdotool", "type", "discard")
        key("ctrl+a")
        key("ctrl+x")
        command("xdotool", "type", "landscape")
        key("ctrl+shift+s")  # Do not discard an unapplied query.
        key("Return")
        for expected in (-1, 1):
            key("ctrl+shift+s")
            tab = state()["tab0.1"]
            assert base64.b64decode(tab["path"]) == b"landscape", dict(tab)
            assert tab.getint("sort") == expected, dict(tab)
        assert not command(engine, "plan", project)
        key("F10")
        assert proc.wait(timeout=10) == 0
        print("Folder navigation, Explorer focus, inspector return, Cut and Find sorting passed.")
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=5)


def exercise_launch(root, bin_dir):
    """Use a real GIO association, with only a local argument recorder available."""
    engine = bin_dir / "ccurate"
    project = root / "launch.ccp"
    source = root / "Test volume"
    source.mkdir()
    first = source / "A #100% first.txt"
    second = source / "B second.txt"
    first.write_bytes(b"first")
    second.write_bytes(b"second")

    # Hide system and user applications, desktop portals and the host session bus.
    # Only non-application resources (icons, schemas and MIME types) are shared.
    env = dict(os.environ, GSETTINGS_BACKEND="memory", GDK_BACKEND="x11",
               GTK_A11Y="none", GSK_RENDERER="cairo", G_DEBUG="fatal-criticals",
               GTK_USE_PORTAL="0", GIO_USE_VFS="local", GDK_SCALE="1", GDK_DPI_SCALE="1",
               DBUS_SESSION_BUS_ADDRESS=f"unix:path={root}/no-session-bus")
    env.setdefault("XAUTHORITY", str(Path.home() / ".Xauthority"))
    for name in ("HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CONFIG_DIRS",
                 "XDG_STATE_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR", "XDG_DATA_DIRS"):
        (root / name).mkdir(mode=0o700)
        env[name] = str(root / name)
    for resource in ("icons", "glib-2.0", "mime"):
        system = Path("/usr/share") / resource
        if system.is_dir():
            (root / "XDG_DATA_DIRS" / resource).symlink_to(system, target_is_directory=True)
    apps = root / "XDG_DATA_HOME" / "applications"
    apps.mkdir()
    handler = root / "record.py"
    calls = root / "record.calls"
    calls.touch()
    handler.write_text(
        "import os, sys\n"
        "from pathlib import Path\n"
        "with Path(__file__).with_suffix('.calls').open('ab') as out:\n"
        "    out.write(b'\\0'.join(map(os.fsencode, sys.argv[1:])) + b'\\0')\n",
        encoding="utf-8")
    (apps / "ccurate-test.desktop").write_text(
        "[Desktop Entry]\nType=Application\nName=CCurate launch test\n"
        f'Exec="{sys.executable}" -I -B "{handler}" %f\n'
        "MimeType=text/plain;application/octet-stream;\n", encoding="utf-8")
    (root / "XDG_CONFIG_HOME" / "mimeapps.list").write_text(
        "[Default Applications]\ntext/plain=ccurate-test.desktop;\n"
        "application/octet-stream=ccurate-test.desktop;\n", encoding="utf-8")

    def cli(*args):
        return subprocess.check_output((engine, *args), cwd=root, env=env,
                                       text=True, timeout=12).strip()

    def logged(text):
        return any(text in log.read_text(encoding="utf-8")
                   for log in (root / "XDG_STATE_HOME" / "ccurate").glob("*.log"))

    def opened(*paths):
        return calls.read_bytes() == b"".join(os.fsencode(path) + b"\0" for path in paths)

    cli("init", project, "Open original")
    uid = cli("scan", project, root / "source.cci", source, "Field drive", "")
    layout = (f"[ui]\ngroups=3\nactive=0\nscale=100\n"
              f"[group0]\ntabs=1\nactive=0\npos=270\n[tab0.0]\nview=1\nid={uid}\npath=\n")
    # A saved selection can outlive its catalog entry. Leave a real decoy
    # at that name so a launch that trusts only the saved path is observable.
    unknown = source / "Never indexed.txt"
    unknown.write_bytes(b"decoy")
    selected = base64.b64encode(unknown.name.encode()).decode()
    layout += f"selection-id={uid}\nselection={selected}\n"
    for offline in (False, True):
        if offline:
            # The old mounted path still exists but is no longer a trusted binding.
            cli("unbind", project, uid)
        cli("layout-save", project, base64.b64encode(layout.encode()).decode())
        proc = subprocess.Popen([bin_dir / "ccurate-gui", project], cwd=root, env=env)
        try:
            focus_app(proc)
            if not offline:
                key("ctrl+Return")
                wait_for(lambda: logged("Choose a visible file or folder first"))
                assert opened()
            key("Home")
            key("ctrl+Return")
            if offline:
                wait_for(lambda: logged("Source unavailable. Connect the original drive"))
            else:
                wait_for(lambda: opened(first))
                assert logged("The external application can edit this file.")
                # Plain Enter focuses the preview, never the default application.
                key("Return")
                key("ctrl+alt+s")
                wait_for(lambda: workspace(engine, project)["ui"].getint("active") == 2)
                assert opened(first)
                key("ctrl+Return")
                wait_for(lambda: opened(first, first))
                key("Escape")
                command("xdotool", "mousemove", "440", "228", "sleep", "0.12",
                        "click", "--repeat", "2", "--delay", "90", "1")
                wait_for(lambda: opened(first, first, second))
                # A stale indexed name must never hand off a substituted link.
                second.rename(root / "held")
                second.symlink_to(first)
                key("ctrl+Return")
                wait_for(lambda: logged("Cannot confirm this regular file"))
                second.unlink()
                (root / "held").rename(second)
                # The list requests hex even when the viewer is already in hex.
                # Inside Preview the same shortcut toggles back to normal.
                for shortcut in ("ctrl+x", "F2"):
                    key(shortcut)
                    if shortcut == "F2":
                        command("xdotool", "type", "Hex view")
                        key("Return")
                    key("ctrl+alt+s")
                    saved = workspace(engine, project)
                    assert saved["ui"].getint("active") == 2
                    viewer = saved["tab2.0"]
                    assert viewer.getboolean("hex-view"), dict(viewer)
                    assert base64.b64decode(viewer["selection"]) == second.name.encode()
                    if shortcut == "ctrl+x":
                        key("Escape")
                key("ctrl+x")
                key("ctrl+alt+s")
                assert not workspace(engine, project)["tab2.0"].getboolean("hex-view")
            key("F10")
            assert proc.wait(timeout=12) == 0
            assert opened(first, first, second), calls.read_bytes()
            assert not cli("plan", project)
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=5)
    assert first.read_bytes() == b"first" and second.read_bytes() == b"second"
    assert unknown.read_bytes() == b"decoy"
    print("Private application handler, selection, hex preview, double click and offline guards passed.")


def exercise_commands(root, bin_dir):
    engine = bin_dir / "ccurate"
    project = root / "commands.ccp"
    source = root / "drive"
    source.mkdir()
    for name in ("alpha", "beta", "gamma"):
        (source / name).write_text("different" if name == "gamma" else "repeat", encoding="utf-8")
    command(engine, "init", project, "Commands")
    uid = command(engine, "scan", project, root / "first.cci", source, "Field drive", "")
    command(engine, "unbind", project, uid)
    layout = (f"[ui]\ngroups=3\nactive=0\nscale=100\n"
              f"[group0]\ntabs=1\nactive=0\npos=270\n[tab0.0]\nview=1\nid={uid}\npath=\n")
    command(engine, "layout-save", project, base64.b64encode(layout.encode()).decode())
    env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"),
               XDG_STATE_HOME=str(root / "state"), GTK_A11Y="none",
               GDK_BACKEND="x11", GSK_RENDERER="cairo", G_DEBUG="fatal-criticals")
    proc = subprocess.Popen([bin_dir / "ccurate-gui", project], env=env)

    def save():
        key("ctrl+alt+s")
        time.sleep(0.35)
        return workspace(engine, project)

    def execute(text):
        key("F9")
        command("xdotool", "type", "--delay", "45", text)
        key("Return")

    try:
        focus_app(proc)
        key("ctrl+alt+f")
        command("xdotool", "type", "--delay", "45", "MissingTypeface")
        key("ctrl+u")
        key("F5")
        command("xdotool", "type", "--delay", "45", "Monospace")
        key("Down")
        key("Escape")
        assert save()["ui"].getint("font") == 0
        key("ctrl+alt+f")
        command("xdotool", "type", "--delay", "45", "Monospace")
        # Enter on Browse fonts refreshes the list and keeps the form open.
        key("Tab")
        key("Return")
        key("Escape")
        assert save()["ui"].getint("font") == 0
        # Open the actual Appearance tab with the pointer. The filter
        # shortcut must work immediately, before browsing installed fonts.
        click(225, 21)
        key("ctrl+u")
        command("xdotool", "type", "--delay", "45", "Monospace")
        key("Return")
        assert save()["ui"].getint("font") == 1
        key("ctrl+alt+f")
        command("xdotool", "type", "--delay", "45", "Sans")
        key("Return")
        assert save()["ui"].getint("font") == 0
        execute("scale 112.5")
        assert save()["ui"].getfloat("scale") == 112.5
        execute("scale 405")
        key("Escape")
        assert save()["ui"].getfloat("scale") == 112.5
        # The scale field has focus. Reset in the preview, then switch to
        # the filter without closing the form and confirm the new scale.
        key("ctrl+comma")
        key("F5")
        key("ctrl+0")
        key("ctrl+u")
        command("xdotool", "type", "--delay", "45", "Sans")
        key("Return")
        assert save()["ui"].getfloat("scale") == 100
        for shortcut, expected in (("ctrl+F6", -3), ("ctrl+F3", 1)):
            key(shortcut)
            assert save()["tab0.0"].getint("sort") == expected
        key("ctrl+alt+w")
        assert any(int(x) > 0 for x in save()["tab0.0"]["widths"].split(";") if x)
        key("F2")
        command("xdotool", "type", "--delay", "40", "Field drive")
        key("Return")
        execute("scale 400")
        assert save()["ui"].getfloat("scale") == 400
        key("ctrl+alt+h")
        assert save()["ui"].getboolean("tree-hidden")
        key("ctrl+alt+j")
        key("Escape")
        assert not save()["ui"].getboolean("tree-hidden")
        execute("explorer")
        assert save()["ui"].getboolean("tree-hidden")
        key("Home")
        for _ in range(3):
            key("Insert")
        assert set(base64.b64decode(save()["tab0.0"]["marks"]).split(b"\0")) == {
            b"alpha", b"beta", b"gamma", b""}
        key("F5")
        time.sleep(1)
        assert not command(engine, "plan", project)
        key("F5")
        wait_for(lambda: len(command(engine, "plan", project).splitlines()) == 2)
        key("ctrl+0")
        key("F10")
        assert proc.wait(timeout=10) == 0
        print("Font refresh, filter, preview and cancel, commands, sorting, fit and 400% keyboard review passed.")
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=5)


def exercise(root, bin_dir):
    engine = bin_dir / "ccurate"
    gui = bin_dir / "ccurate-gui"
    project = root / "test.ccp"
    source = root / "first"
    source.mkdir()
    (source / "duplicate.jpg").write_bytes(b"0123456")
    (source / "original.jpg").write_bytes(b"0123456")
    (source / "story.txt").write_bytes(b"01234567890")
    command(engine, "init", project, "Test collection")
    source_id = command(engine, "scan", project, root / "one.cci", source, "Field drive", "")
    command(engine, "unbind", project, source_id)
    env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"),
               XDG_STATE_HOME=str(root / "state"), GTK_A11Y="none",
               GDK_BACKEND="x11", GSK_RENDERER="cairo", G_DEBUG="fatal-criticals")
    proc = subprocess.Popen([gui, project], env=env)
    try:
        focus_app(proc)
        # Locate the content area from the saved Explorer split. The rail
        # and divider occupy the same space for every Explorer width.
        key("ctrl+alt+s")
        wait_for(lambda: workspace(engine, project).has_option("group0", "pos"))
        split = workspace(engine, project)["group0"].getint("pos")
        click(split + 130, 642)
        click(split + 130, 642)
        key("ctrl+alt+s")
        wait_for(lambda: workspace(engine, project).get("tab0.1", "id", fallback="") == source_id)
        for y in [199, 228, 257]:
            click(split + 79, y)
        key("ctrl+alt+s")
        def all_marked():
            paths = base64.b64decode(workspace(engine, project)["tab0.1"].get("marks", ""))
            return set(paths.split(b"\0")) == {b"duplicate.jpg", b"original.jpg", b"story.txt", b""}

        wait_for(all_marked)
        key("F5")
        time.sleep(0.5)
        assert not command(engine, "plan", project), "Preview changed the plan"
        key("F5")
        wait_for(lambda: len(command(engine, "plan", project).splitlines()) == 2)
        rows = [line.split("\t") for line in command(engine, "plan", project).splitlines()]
        assert sorted(int(row[2]) for row in rows) == [7, 11]
        assert sorted(int(row[5]) for row in rows) == [1, 2]

        def workspace_saved():
            if command(engine, "layout-load", project):
                return True
            key("ctrl+alt+s")
            return False

        wait_for(workspace_saved)
        state = workspace(engine, project)
        assert state["tab0.1"]["id"] == source_id
        assert state["group0"].getint("active") == 1
        if "--layouts" in sys.argv[2:]:
            time.sleep(0.6)
            exercise_folder(engine, project, split)
            proc.terminate()
            proc.wait(timeout=5)
            proc = subprocess.Popen([gui, project], env=env)
            focus_app(proc)
            # One toggle clears the single mark only if the tab actually restored it.
            click(split + 79, 199)
            key("ctrl+alt+s")
            wait_for(lambda: "marks" not in workspace(engine, project)["tab0.1"])
            assert workspace(engine, project)["tab0.1"].get("filter") == "story"
            print("Offline filter, date choice and checked paths survived restart.")
            exercise_layouts(engine, project)
            print("Named layout save, apply and delete passed.")
        key("ctrl+b")
        key("ctrl+alt+g")
        key("ctrl+alt+s")
        wait_for(lambda: workspace(engine, project)["group0"].getboolean("locked"))
        proc.terminate()
        proc.wait(timeout=5)
        proc = subprocess.Popen([gui, project], env=env)
        focus_app(proc)
        exercise_group_lock(engine, project)
        print("Group locking, restart, explicit moves, tab close and layout undo passed.")
        key("F2")
        command("xdotool", "type", "--delay", "60", "Field drive")
        time.sleep(0.35)
        assert proc.poll() is None
        print("Action search with shortcut hints passed.")
        exercise_splits(engine, project)
        proc.terminate()
        proc.wait(timeout=5)
        proc = subprocess.Popen([gui, project], env=env)
        focus_app(proc)
        exercise_restored_splits(engine, project)
        print("Nested splits, independent groups, maximize, reset and merge undo passed.")
    finally:
        proc.terminate()
        proc.wait(timeout=5)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ccurate-desktop-") as directory:
        binaries = Path(sys.argv[1] if len(sys.argv) > 1 else "out").resolve()
        if "--launch" in sys.argv[2:]:
            exercise_launch(Path(directory), binaries)
        elif "--navigation" in sys.argv[2:]:
            exercise_navigation(Path(directory), binaries)
        elif "--commands" in sys.argv[2:]:
            exercise_commands(Path(directory), binaries)
        elif "--scale" in sys.argv[2:]:
            exercise_scale(Path(directory), binaries)
        elif "--home" in sys.argv[2:]:
            exercise_home(Path(directory), binaries)
            print("Keyboard navigation from Home to archive and source review passed.")
        else:
            exercise(Path(directory), binaries)
            print("Offline selection preview, batch deduplication and layout save passed.")
