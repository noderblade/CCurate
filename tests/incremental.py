"""Check real Make dependencies without changing the source tree."""
import os
from pathlib import Path
import subprocess
import tempfile


with tempfile.TemporaryDirectory(dir=".", prefix="build-check-") as directory:
    out = Path(directory)
    header = out / "settings.h"
    obj = out / "engine/base/base.o"
    gui = out / "engine/desktop/widgets.o"
    header.write_text("#define CC_BUILD_CHECK 1\n")

    def build(target, *extra, level=0, success=True):
        result = subprocess.run(
            [os.environ.get("MAKE", "make"), "-j2", f"OUT={out}", *extra,
             f"CFLAGS=-O{level} -include {header}", str(target)],
            text=True, capture_output=True, timeout=90)
        if (result.returncode == 0) != success:
            raise AssertionError((result.stdout, result.stderr))
        return result.stdout + result.stderr

    # A CLI object has no GTK or media dependencies.
    build(obj, "PKG_CONFIG=false")
    assert obj.exists()
    assert "Install the development packages" in build(gui, "PKG_CONFIG=false", success=False)
    build(obj)
    first = obj.stat().st_mtime_ns
    build(obj)
    assert obj.stat().st_mtime_ns == first, "A no-op invocation rebuilt the object"
    header.write_text("#define CC_BUILD_CHECK 2\n")
    build(obj)
    second = obj.stat().st_mtime_ns
    assert second > first, "An included header did not invalidate its consumer"
    build(obj, level=1)
    assert obj.stat().st_mtime_ns > second, "New flags reused stale code"
    build(gui, level=1)
    steady = obj.stat().st_mtime_ns, gui.stat().st_mtime_ns
    build(gui, level=1)
    assert steady == (obj.stat().st_mtime_ns, gui.stat().st_mtime_ns)
    # Simulate the recorded GTK version changing without touching the SDK.
    (out / "gtk-configuration").write_text("previous version\n")
    build(gui, level=1)
    build(obj, level=1)
    assert gui.stat().st_mtime_ns > steady[1]
    assert obj.stat().st_mtime_ns == steady[0]

print("Header, flag and GTK invalidation, no-op rebuild and CLI isolation passed")
