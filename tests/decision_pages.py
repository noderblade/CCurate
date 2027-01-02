"""Scroll both directions through project labels, members and item decisions."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def decision_pages(binaries):
    with tempfile.TemporaryDirectory(prefix="ccurate-labels-") as tmp:
        folder = Path(tmp)
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / "config"), GTK_A11Y="none",
                   XDG_STATE_HOME=str(folder / "state"), G_DEBUG="fatal-criticals",
                   GSK_RENDERER="cairo", CC_TEST_LABELS="1")
        project = folder / "labels.ccp"

        def run(*args):
            return subprocess.check_output((binaries / "ccurate", *args), cwd=folder, env=env,
                                           timeout=30).rstrip(b"\n")

        source = folder / "source"
        source.mkdir()
        raw = "first\titem"
        for name in [raw, r"first\x09item", *(f"item-{i:03}" for i in range(320))]:
            (source / name).write_bytes(b"identical")
        run("init", project, "Many labels")
        uid = run("scan", project, folder / "a.cci", source, "Primary", "")
        for i in range(310):
            run("tag", project, uid, raw, "path", f"Tag-{i:03}", "on")
        run("collection", project, uid, raw, "content", "Verified: copies", "on")
        source.rename(folder / "offline")
        subprocess.run((binaries / "desktop-jobs", project), cwd=folder, env=env,
                       check=True, timeout=120)
        assert run("decisions", project, uid, raw).startswith(b"state\t1\t0\n")
        assert run("decisions", project, uid, r"first\x09item").startswith(b"state\t0\t0\n")


if __name__ == "__main__":
    decision_pages(Path(sys.argv[1]).resolve())
