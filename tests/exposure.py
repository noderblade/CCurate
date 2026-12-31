"""Exact offline loss and donor ranking for multi-source overlap."""
import hashlib
import os
from pathlib import Path
import tempfile
from urllib.parse import unquote_to_bytes

from system import first_copy, rows, run, scan


def totals(record):
    return {r[0]: tuple(map(int, r[1:])) for r in record
            if r[0] not in ("donor", "archive", "example")}


def check():
    run("init", "project", "Offline reports")
    for folder in "ABC":
        Path(folder).mkdir()
    for path, data in {
        "A/only\t%": b"a", "A/alias": b"a",
        "A/pair": b"ab", "B/other": b"ab",
        "A/three": b"abc", "B/three": b"abc", "C/three": b"abc",
        "C/only": b"cccc", "B/shared": b"bcdef", "C/shared": b"bcdef",
        "B/empty": b"",
    }.items():
        Path(path).write_bytes(data)
    a, b, c = [scan("project", name) for name in "ABC"]
    for folder in "ABC":
        Path(folder).rename(folder + ".offline")
    for source, path in ((a, "only\t%"), (a, "three"), (c, "only"), (c, "shared"), (b, "empty")):
        run("add", "project", source, path, source + "/" + path)

    def state():
        return [Path(name).read_bytes() for name in ("project", "A.ccs", "B.ccs", "C.ccs")]

    before = state()
    loss = rows("exposure", "project", a, b)
    assert totals(loss) == {
        "total": (5, 15), "lost": (2, 3), "reduced": (2, 8), "unaffected": (1, 4),
        "planned-lost": (1, 1), "lost-after-plan": (1, 2), "unverified": (0, 0)
    }, loss
    examples = [r for r in loss if r[0] == "example"]
    assert len(examples) == 4
    for _, kind, sha, length, source, path in examples:
        root = {a: b"A.offline", b: b"B.offline"}[source]
        with open(root + b"/" + unquote_to_bytes(path), "rb") as f:
            payload = f.read()
        assert hashlib.sha512(payload).hexdigest() == sha and len(payload) == int(length)
        assert kind == ("lost" if int(length) <= 2 else "reduced")
    assert totals(rows("exposure", "project", a, b, c))["lost"] == (5, 15)
    assert totals(rows("exposure", "project", b))["lost"] == (0, 0)
    run("exposure", "project", a, a, expected=1)
    run("exposure", "project", "missing", expected=1)
    donors = rows("donors", "project")
    assert totals(donors) == {
        "planned": (4, 13), "available": (0, 0), "offline": (4, 13), "unavailable": (0, 0),
        "sole": (2, 5), "replaceable": (2, 8)
    }, donors
    order = [r for r in donors if r[0] == "donor"]
    assert [r[1] for r in order] == [c, a, b], donors
    assert [r[-3:] for r in order] == [["1", "3", "12"], ["2", "1", "1"], ["0", "0", "0"]]
    assert before == state()
    run("bind", "project", b, "B.offline")
    online = rows("donors", "project")
    assert totals(online)["available"] == (2, 8)
    assert totals(online)["offline"] == (2, 5)
    assert [r[1] for r in online if r[0] == "donor"] == [b, c, a]
    assert sum(int(r[-1]) for r in online if r[0] == "donor") == 13
    assert before[1:] == state()[1:]
    run("exclude", "project", a, "only\t%")
    run("exclude", "project", a, "alias")
    assert totals(rows("donors", "project"))["unavailable"] == (1, 1)
    Path("B.ccs").rename("missing")
    run("donors", "project", expected=1)
    run("exposure", "project", a, expected=1)
    print("Source loss, hypothetical coverage, supplier order and offline alternatives passed")


with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    check()

with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path("drive").mkdir()
    Path("out").mkdir()
    Path("drive/kept").write_bytes(b"abc")
    Path("drive/lost").write_bytes(b"other")
    run("init", "p", "Measured archive coverage")
    source = scan("p", "drive")
    run("add", "p", source, "kept", "renamed")
    run("approve", "p")
    run("exposure", "p", "--verify", "out", source, expected=1)
    first_copy("p", "out")
    run("remove", "p", "renamed")
    Path("drive").rename("offline")
    snapshot = Path("p").read_bytes()
    loss = rows("exposure", "p", "--verify", "out", source)
    assert totals(loss)["lost-after-plan"] == (2, 8)
    assert totals(loss)["verified-lost"] == (1, 3)
    assert totals(loss)["lost-after-verified"] == (1, 5)
    assert [r for r in loss if r[0] == "archive"][0][-1] == "0"
    detail = rows("exposure", "p", "--verify", "out", "--details", "0", "100", source)
    facts = {r[5]: r[6:] for r in detail if r[0] == "affected"}
    assert facts == {"kept": ["outside", "verified"], "lost": ["outside", "uncovered"]}, facts
    Path("out/renamed").write_bytes(b"bad")
    run("exposure", "p", "--verify", "out", source, expected=1)
    assert ["archive", "unknown"] in rows("exposure", "p", source)
    assert Path("p").read_bytes() == snapshot
    print("Verified archive protection, independent plan edits and tamper rejection passed")

with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    Path("A").mkdir()
    Path("B").mkdir()
    for i in range(132):
        Path(f"A/name%{i}").write_text(f"value {i}")
        if i % 3 == 0:
            Path(f"B/other{i}").write_text(f"value {i}")
    run("init", "p", "Loss report")
    a, b = [scan("p", name) for name in "AB"]
    run("add", "p", a, "name%17", "saved")
    before = Path("p").read_bytes()
    first = rows("exposure", "p", "--details", "0", "100", a)
    second = rows("exposure", "p", "--details", "100", "100", a)
    groups = [row for row in first + second if row[0] == "affected"]
    assert len(groups) == len({row[2] for row in groups}) == 132
    assert sum(row[1] == "reduced" for row in groups) == 44
    assert [row[5] for row in groups if row[6] == "planned"] == ["name%2517"]
    assert all(row[7] == "unknown" for row in groups)
    run("exposure", "p", "--details", "-1", "3", a, expected=1)
    run("exposure", "p", "--details", "0", "x", a, expected=1)
    assert Path("p").read_bytes() == before
    print("Every affected key available across source-loss pages without project edits")
