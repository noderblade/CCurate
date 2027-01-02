"""Exercise the Scan review against exact bytes and known shared catalog links."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import unquote_to_bytes


def exclusion_review_case(binaries):
    with tempfile.TemporaryDirectory(prefix="ccurate-exclude-") as tmp:
        folder = Path(tmp).resolve()
        state = folder / "state"
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / "config"), XDG_STATE_HOME=str(state),
                   GTK_A11Y="none", G_DEBUG="fatal-criticals", GSK_RENDERER="cairo",
                   CC_TEST_EXCLUSION_REVIEW="1")

        def run(*args):
            return subprocess.check_output((binaries / "ccurate", *args), cwd=folder, env=env,
                                           timeout=30).rstrip(b"\n")

        source = folder / "drive"
        source.mkdir()
        suffix = b"\xff" if sys.platform.startswith("linux") else b""
        raw = b"clip\t%\n" + suffix
        raw_file = source / os.fsdecode(raw)
        raw_file.write_bytes(b"data")
        literal_file = source / (r"clip\x09%\x0A" + (r"\xFF" if suffix else ""))
        literal_file.write_bytes(b"literal")
        sub = b"hidden\n" + suffix
        last = b"zz\t" + suffix
        picked = folder / "picker" / os.fsdecode(sub)
        picked.mkdir(parents=True)
        for index in range(260):
            (picked / f"item{index:03d}").touch()
        (picked / os.fsdecode(last)).write_bytes(b"untouched")
        project, other, catalog = folder / "first.ccp", folder / "other.ccp", folder / "drive.cci"
        run("init", project, "Primary")
        uid = run("scan", project, catalog, source, "Disk", "").decode()
        run("init", other, "Other", "--catalog", catalog)
        for file in (project, other):
            run("add", file, uid, raw, "retained")
        untouched = other.read_bytes()
        key = uid + "-" + hashlib.sha256(bytes(catalog)).hexdigest()
        hints = state / "ccurate" / "catalog-links" / key
        hints.mkdir(mode=0o700, parents=True, exist_ok=True)
        for file in (other, folder / "missing.ccp"):
            hint = hints / hashlib.sha256(bytes(file)).hexdigest()
            hint.write_bytes(bytes(file))
            hint.chmod(0o600)
        subprocess.run((binaries / "desktop-jobs", project), cwd=folder, env=env,
                       check=True, timeout=90)
        assert not run("exclusions", project, uid)
        assert run("exclusion-impact", project, uid, raw).startswith(b"impact\t0\t0\t0\t0\t")
        assert run("exclusion-impact", project, uid, literal_file.name).startswith(
            b"impact\t1\t1\t7\t1\t0\t")
        assert raw_file.read_bytes() == b"data" and literal_file.read_bytes() == b"literal"
        assert other.read_bytes() == untouched
        rows = (line.split(b"\t") for line in run("status", project).splitlines())
        selected = next(row[1] for row in rows if row[0] == b"source" and row[1] != uid.encode())
        rule = run("exclusions", project, selected).split(b"\t")[1]
        assert unquote_to_bytes(rule) == sub + b"/" + last
        assert (picked / os.fsdecode(last)).read_bytes() == b"untouched"
        run("verify", project)
        run("verify", catalog)
        print("Scan exclusion reviews preserved exact paths, originals and linked projects.")


if __name__ == "__main__":
    exclusion_review_case(Path(sys.argv[1]).resolve())
