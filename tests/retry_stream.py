"""Check an explicit retry selection across evicted batches in a real Scan tab."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def retry_stream_case(binaries):
    if not sys.platform.startswith("linux"):
        return
    import fcntl
    from contextlib import ExitStack
    with tempfile.TemporaryDirectory(prefix="ccurate-retry-") as tmp:
        folder = Path(tmp)
        source = folder / "input"
        source.mkdir()
        (source / "anchor").write_bytes(b"identity")
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / "config"), GTK_A11Y="none",
                   XDG_STATE_HOME=str(folder / "state"), G_DEBUG="fatal-criticals",
                   GSK_RENDERER="cairo", CC_TEST_RETRY_STREAM="1")
        project = folder / "pending.ccp"

        def run(*args, data=None, expected=0):
            proc = subprocess.run((binaries / "ccurate", *args), cwd=folder, env=env, input=data,
                                  capture_output=True, timeout=90)
            assert proc.returncode == expected, (args, proc.stderr[-1000:])
            return proc.stdout.decode().rstrip("\n")

        run("init", project, "Pending reads")
        with ExitStack() as stack:
            for i in range(263):
                item = source / f"locked-{i:03}"
                item.write_text(str(i))
                stream = stack.enter_context(item.open("rb"))
                fcntl.flock(stream, fcntl.LOCK_EX)
            uid = run("scan", project, folder / "input.cci", source, "Source", "")

        def pending():
            names = []
            offset = "0"
            while offset:
                records = run("unverified", project, uid, offset, "--details")
                offset = None
                for row in records.splitlines():
                    fields = row.split("\t")
                    if fields[0] == "next":
                        offset = fields[1]
                    else:
                        assert fields[0] == "pending", fields
                        names.append(fields[2])
            return names

        paths = pending()
        assert len(paths) == 263
        (folder / "paths").write_text("\n".join(paths))
        subprocess.run((binaries / "desktop-jobs", project), cwd=folder, env=env,
                       check=True, timeout=120)
        left = paths[65:-1]
        assert pending() == left
        args = ["retry", "--stdin0", project, uid]
        raw = b"".join(os.fsencode(name) + b"\0" for name in left)
        for malformed in (b"", raw[:-1], raw + raw, raw + b"anchor\0", raw + b"\0"):
            run(*args, data=malformed, expected=1)
            assert pending() == left
        assert run(*args, data=raw) == f"verified\t{len(left)}\t0"
        assert not pending()
        print("Retry selection survives recycling, partial resolution and a NUL-delimited retry.")


if __name__ == "__main__":
    retry_stream_case(Path(sys.argv[1]).resolve())
