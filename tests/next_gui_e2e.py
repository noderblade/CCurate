"""Optional Linux desktop exercise. Run under a dedicated 1600x900 Xvfb with xdotool."""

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
    for count, name in enumerate(["Files", "Overview"], start=1):
        if count == 2:
            key("ctrl+b")
        click(420, 26)
        click(327, 184)
        command("xdotool", "type", name)
        click(642, 183)
        wait_for(lambda: workspace(engine, project)["ui"].getint("presets") == count)
    click(420, 26)
    click(584, 226)
    key("ctrl+s")
    wait_for(lambda: workspace(engine, project)["group0"].getint("active") == 1)
    assert workspace(engine, project)["ui"].getint("presets") == 2
    click(420, 26)
    click(649, 226)
    assert workspace(engine, project)["ui"].getint("presets") == 2
    click(649, 226)
    wait_for(lambda: workspace(engine, project)["ui"].getint("presets") == 1)
    assert workspace(engine, project)["preset0"]["name"] == "Overview"
    assert command(engine, "plan", project) == plan


def exercise_folder(engine, project):
    plan = command(engine, "plan", project)
    key("slash")
    command("xdotool", "type", "--delay", "60", "story")
    key("Return")
    key("ctrl+t")
    key("ctrl+shift+s")
    click(360, 237)
    key("ctrl+s")
    wait_for(lambda: workspace(engine, project)["tab0.1"].get("filter") == "story")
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
        click(400, 628)
        click(400, 628)
        for y in [237, 270, 304]:
            click(360, y)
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
            key("ctrl+s")
            return False

        wait_for(workspace_saved)
        state = workspace(engine, project)
        assert state["tab0.1"]["id"] == source_id
        assert state["group0"].getint("active") == 1
        if "--layouts" in sys.argv[2:]:
            exercise_folder(engine, project)
            proc.terminate()
            proc.wait(timeout=5)
            proc = subprocess.Popen([gui, project], env=env)
            focus_app(proc)
            # One toggle clears the single mark only if the tab actually restored it.
            click(360, 237)
            key("ctrl+s")
            wait_for(lambda: "marks" not in workspace(engine, project)["tab0.1"])
            assert workspace(engine, project)["tab0.1"].get("filter") == "story"
            print("Offline filter, date choice and checked paths survived restart.")
            exercise_layouts(engine, project)
            print("Named layout save, apply and delete passed.")
        key("F2")
        command("xdotool", "type", "--delay", "60", "Field drive")
        time.sleep(0.35)
        assert proc.poll() is None
        print("Action search with shortcut hints passed.")
    finally:
        proc.terminate()
        proc.wait(timeout=5)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ccurate-desktop-") as directory:
        exercise(Path(directory), Path(sys.argv[1] if len(sys.argv) > 1 else "out").resolve())
    print("Offline selection preview, batch deduplication and layout save passed.")
