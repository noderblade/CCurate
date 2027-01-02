"""Review removal against protected plan entries, a shared catalog and an absent catalog."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def remove_source_case(binaries):
    with tempfile.TemporaryDirectory(prefix="ccurate-detach-") as tmp:
        folder = Path(tmp)
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / "config"), GTK_A11Y="none",
                   XDG_STATE_HOME=str(folder / "state"), G_DEBUG="fatal-criticals",
                   GSK_RENDERER="cairo", CC_TEST_REMOVE_SOURCE="1")

        def run(*args, expected=0, data=None):
            proc = subprocess.run((binaries / "ccurate", *args), cwd=folder, env=env, input=data,
                                  capture_output=True, timeout=30, text=True)
            assert proc.returncode == expected, (args, proc)
            return proc.stdout.rstrip("\n")

        project = folder / "first.ccp"
        other = folder / "other.ccp"
        run("init", project, "Detach")
        run("init", other, "Other")
        for disk in ("A", "B"):
            source = folder / disk
            source.mkdir()
            (source / "same").write_bytes(b"identical")
        catalog = folder / "B.cci"
        a = run("scan", project, "A.cci", "A", "Disk A", "")
        b = run("scan", project, catalog, "B", "Disk B", "")
        run("attach", other, catalog)
        run("review", project, b, "same", "on")
        run("add", project, a, "same", "nested/original")
        run("approve", project)
        target = folder / "archive"
        target.mkdir()
        run("execute", project, target, "--interactive", data="COPY\n")
        ledger = target / ".ccurate" / "archive.ccr"
        original = project.read_bytes()
        untouched = {f: f.read_bytes() for f in (other, catalog, folder / "B" / "same", ledger)}
        run("detach", project, a, expected=1)
        assert original == project.read_bytes()
        subprocess.run((binaries / "desktop-jobs", project), cwd=folder, env=env,
                       check=True, timeout=90)
        assert all(f.read_bytes() == prior for f, prior in untouched.items())
        status = run("status", project)
        assert a in status and b not in status and status.startswith("project\tDetach\t0\t")
        assert "nested/original" in run("plan", project) and b in run("status", other)
        assert b in run("export", target)
        run("verify", project)

        # A stale shared publication can orphan decisions outside the removed
        # source. The read-only review must match the eventual project edit.
        stale = folder / "stale.ccp"
        run("init", stale, "Stale")
        run("attach", stale, "A.cci")
        run("attach", stale, catalog)
        run("review", stale, a, "same", "on")
        run("tag", stale, a, "same", "content", "Now orphaned", "on")
        run("exclude", project, a, "same")
        before = stale.read_bytes()
        assert run("impact-detach", stale, b) == "removal\t0\t0\t2\t0\t"
        assert stale.read_bytes() == before
        run("detach", stale, b)
        assert "Now orphaned" not in run("labels", stale)
        run("verify", stale)

        # Remove the last link when its catalog file is unreachable.
        run("tag", other, b, "same", "content", "Orphan", "on")
        saved = folder / "stored"
        catalog.rename(saved)
        subprocess.run((binaries / "desktop-jobs", other), cwd=folder, env=env,
                       check=True, timeout=90)
        assert b not in run("status", other) and "Orphan" not in run("labels", other)
        assert saved.read_bytes() == untouched[catalog]
        run("verify", other)
        print("Source removal preserved the shared catalog, originals, plan and archive evidence.")


if __name__ == "__main__":
    remove_source_case(Path(sys.argv[1]).resolve())
