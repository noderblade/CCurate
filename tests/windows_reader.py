"""Produce a catalog, project and closed ledger on Linux and read the same files on Windows."""

import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from urllib.parse import unquote_to_bytes

payload = bytes(range(256)) * 513 + b"\x1a\x00\r\n"
original = "Family/Żaba:2026.jpg"
alternate = "Alias.bin"
raw_path = b"Linux-\xff-\t-\n-%"
digest = hashlib.sha512(payload).hexdigest()


def run(binary, *args, fail=False, reason=None):
    result = subprocess.run([binary, *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            check=False, timeout=30)
    assert result.returncode == int(fail), (args, result.returncode, result.stderr[-500:])
    assert b"runtime error:" not in result.stderr, result.stderr
    if fail:
        assert result.stderr
    if reason is not None:
        assert fail and reason in result.stderr, (args, result.stderr[-500:], result.stdout[-500:])
    return [s.split("\t") for s in result.stdout.decode("ascii").splitlines()]


def create(cli, directory):
    directory.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory() as work:
        root = Path(work) / "source"
        project = Path(work) / "project"
        (root / "Family").mkdir(parents=True)
        (root / original).write_bytes(payload)
        (root / alternate).write_bytes(payload)
        # Distinct primary data with an incomplete optional header.
        (root / "alias.bin").write_bytes(b"\x89PNG\r\n\x1a\ncase matters")
        (root / "empty").touch()
        (root / "empty2").touch()
        (root / "skip").write_bytes(b"excluded")
        (root / "dir").mkdir()
        for i in range(300):
            (root / "dir" / f"photo-{i:03d}").write_bytes(str(i).encode("ascii"))
        with open(os.path.join(os.fsencode(root), raw_path), "xb") as stream:
            stream.write(b"POSIX only")
        run(cli, "init", project, "Read-only fixture")
        catalog = Path(work) / "offline.cci"
        source = run(cli, "scan", project, catalog, root, "Łąka", "100%\tchecked", "skip")[0][0]
        run(cli, "verify", catalog)
        shutil.copyfile(catalog, directory / "offline.cci")
        second = Path(work) / "second"
        second.mkdir()
        (second / "other").write_bytes(payload)
        run(cli, "scan", project, Path(work) / "other.cci", second, "Shared", "Backup")
        shutil.copyfile(Path(work) / "other.cci", directory / "other.cci")
        run(cli, "set-notes", project, "No drives\nneeded.")
        run(cli, "review", project, source, original, "on")
        run(cli, "tag", project, source, original, "content", "Summer", "on")
        run(cli, "add", project, source, original, "Pictures/100%.jpg", "dir", "Pictures/Chosen",
            "empty", "marker", raw_path, raw_path)
        run(cli, "mkdir", project, "Blank")
        run(cli, "approve", project)
        target = Path(work) / "archive"
        target.mkdir()
        subprocess.run([cli, "execute", project, target, "--interactive"], input=b"COPY\n",
                       check=True, stdout=subprocess.PIPE, timeout=120)
        # Freeze the approved project after binding, before a ledger-only move.
        shutil.copyfile(project, directory / "offline.ccp")
        before, after = "Pictures/Chosen/photo-299", "Pictures/Chosen/renamed-photo"
        approval = run(cli, "archive-manage", project, target, "review-relocate", before, after)
        run(cli, "archive-manage", project, target, "relocate", before, after, approval[0][1])
        detached = Path(work) / "offline.ccr"
        run(cli, "archive-index", target, detached)
        shutil.copyfile(detached, directory / "offline.ccr")
    print("Created the offline fixture with real byte hashes, exclusions and POSIX names.")


def check_project(reader, directory):
    with tempfile.TemporaryDirectory() as work:
        project = Path(work) / "Plan 🌷.ccp"
        shutil.copyfile(directory / "offline.ccp", project)
        pristine = project.read_bytes()
        info = dict(run(reader, "project-info", project))
        run(reader, "new-draft", Path(work) / "blocked.ccp", "Blocked", "--from", project,
            info["publication"], fail=True)
        assert not (Path(work) / "blocked.ccp").exists() and project.read_bytes() == pristine
        assert info["label"] == "Read-only fixture" and info["state"] == "approved", info
        assert info["sources"] == "2" and info["placements"] == "305", info
        assert info["additional_originals"] == "2" and info["decisions"] == "2"
        assert unquote_to_bytes(info["notes"]) == b"No drives\nneeded."
        bound = ("--publication", info["publication"])
        assert run(reader, *bound, "project-verify", project) == [["Project verified"]]
        run(reader, "--publication", "wrong", "project-info", project, fail=True)
        roots = run(reader, *bound, "project-plan", project)
        assert roots[0] == ["page", "4", "0"], roots
        assert roots[1] == ["dir", "Blank", "0", "1", "planned"]
        raw = next(r[1] for r in roots[1:] if unquote_to_bytes(r[1]) == raw_path)
        assert dict(run(reader, "project-show", project, raw))["original"] == raw
        assert run(reader, "project-plan", project, "Blank") == [["page", "0", "0"]]
        assert [r[1] for r in run(reader, "project-plan", project, "Pictures")[1:]] == [
            "Pictures/100%25.jpg", "Pictures/Chosen"]
        rows = run(reader, "project-plan", project, "Pictures/Chosen", "124", "2")
        assert rows[0] == ["page", "300", "124"] and rows[2][1] == "Pictures/Chosen/photo-125"
        item = "Pictures/100%25.jpg"
        copies = run(reader, "project-repeats", project)
        assert copies[0][1] == "1" and copies[1][1:4] == [item, str(len(payload)), "3"]
        hits = run(reader, "project-find", project, "other")
        assert hits[0][1] == "1" and hits[1][1] == item and hits[1][-1] == "other"
        detail = dict(run(reader, "project-show", project, item))
        assert detail["SHA-512"] == digest and detail["recorded_origins"] == "3", detail
        aliases = run(reader, "project-origins", project, item)
        assert aliases[0] == ["page", "3", "0"] and aliases[1][0] == "preferred"
        assert {unquote_to_bytes(r[3]).decode() for r in aliases[1:]} == {original, alternate, "other"}
        assert run(reader, "project-origins", project, item, "1", "1")[1:] == aliases[2:3]
        src = run(reader, "project-sources", project)
        assert src[0] == ["page", "2", "0"] and src[1][5] == "304", src
        assert int(src[1][8]) - int(src[1][9]) == len(payload)
        assert src[2][5:] == ["0", "0", "1", str(len(payload)), "0"]
        choices = run(reader, "project-decisions", project)
        assert choices[1][0] == "review"
        assert choices[2] == ["tag", "content", digest, "Summer", str(len(payload))]
        run(reader, "project-show", project, "Pictures", fail=True)
        run(reader, "project-plan", project, "%2E%2E", fail=True)
        run(reader, "project-sources", project, "-1", "1", fail=True)
        run(reader, "project-origins", project, raw, "0", "0", fail=True)
        assert project.read_bytes() == pristine and len(list(Path(work).iterdir())) == 1
        if os.name == "nt":
            run(reader, "project-info", f"{project}::$DATA", fail=True)
        else:
            link = project.with_suffix(".link")
            link.symlink_to(project)
            run(reader, "project-info", link, fail=True)
        for data in (pristine[:-1], b"bad", pristine[:-32] + bytes(32)):
            project.write_bytes(data)
            run(reader, "project-plan", project, fail=True)
    print("Detached project, virtual folders, origins, source totals and decisions passed.")


def check_archive(reader, directory):
    with tempfile.TemporaryDirectory() as work:
        ledger = Path(work) / "Archive 🌷.ccr"
        shutil.copyfile(directory / "offline.ccr", ledger)
        pristine = ledger.read_bytes()
        info = dict(run(reader, "archive-info", ledger))
        assert len(info["publication"]) == 64 and len(info["archive"]) == 36
        assert info["placements"] == info["completed"] == "305" and info["pending"] == "0"
        assert info["files"] == "303" and info["directories"] == "2"
        assert info["originals"] == "306" and info["mapping_events"] == "1"
        assert run(reader, "--publication", info["publication"], "archive-verify", ledger) == [
            ["Archive ledger verified"]]
        run(reader, "--publication", "0" * 64, "archive-list", ledger, fail=True)
        page = run(reader, "archive-list", ledger)
        assert page[0] == ["page", "4", "0"] and page[3][1:2] == ["Pictures"]
        assert page[3][4] == "implicit" and unquote_to_bytes(page[2][1]) == raw_path
        assert run(reader, "archive-list", ledger, "Blank") == [["page", "0", "0"]]
        nested = run(reader, "archive-list", ledger, "Pictures/Chosen", "124", "2")
        assert nested[0] == ["page", "300", "124"]
        assert nested[1][:2] == ["file", "Pictures/Chosen/photo-124"]
        item = "Pictures/100%25.jpg"
        details = dict(run(reader, "archive-show", ledger, item))
        assert details["state"] == "complete" and details["SHA-512"] == digest
        assert int(details["completed_unix"]) > 0 and details["recorded_origins"] == "3"
        assert unquote_to_bytes(details["original"]).decode() == original
        aliases = run(reader, "archive-origins", ledger, item)
        assert aliases[0] == ["page", "3", "0"]
        assert [x[1] for x in aliases[1:] if x[4] == "supplier"] == [details["supplier"]]
        assert run(reader, "archive-origins", ledger, item, "1", "1")[1:] == aliases[2:3]
        assert run(reader, "archive-repeats", ledger)[1][1:4] == [item, str(len(payload)), "3"]
        assert run(reader, "archive-find", ledger, "other")[1][5] == "other"
        moved = "Pictures/Chosen/renamed-photo"
        old = "Pictures/Chosen/photo-299"
        assert dict(run(reader, "archive-show", ledger, moved))["executed"] == old
        assert run(reader, "archive-events", ledger)[1][:3] == ["move", old, moved]
        totals = run(reader, "archive-sources", ledger)
        assert totals[0] == ["page", "2", "0"]
        assert sum(int(x[4]) for x in totals[1:]) == 306
        assert sum(int(x[6]) for x in totals[1:]) == int(info["logical_bytes"])
        run(reader, "archive-show", ledger, old, fail=True)
        run(reader, "archive-list", ledger, "%2E%2E", fail=True)
        run(reader, "archive-origins", ledger, item, "-1", "10", fail=True)
        assert ledger.read_bytes() == pristine and len(list(Path(work).iterdir())) == 1
        if os.name == "nt":
            run(reader, "archive-info", f"{ledger}::$DATA", fail=True)
        else:
            link = ledger.with_suffix(".link")
            link.symlink_to(ledger)
            run(reader, "archive-info", link, fail=True)
        damaged = bytearray(pristine)
        damaged[len(damaged) // 2] ^= 1
        for data in (pristine[:-1], pristine + b"!", damaged):
            ledger.write_bytes(data)
            run(reader, "archive-verify", ledger, fail=True)
    print("Detached ledger decoding, mapping history and byte-exact aliases passed.")


def reconcile(reader, *args):
    rows = run(reader, *args)
    assert rows[0][0] == "page", rows[:3]
    return ({r[0]: r[1:] for r in rows if r[0] != "entry"},
            [r[1:] for r in rows if r[0] == "entry"])


def check_payload_scope(reader, ledger, root, publication):
    archive = ["archive-payloads", ledger, root]
    chosen = [*archive, "--folder", "Pictures/Chosen"]
    for folder in ("Pictures/Cho", "Pictures/Chosen/photo-000", "Blank", "marker", ".ccurate",
                   "Pictures/%2E%2E", "", "%00", ".", "pictures"):
        assert not run(reader, *archive, "--folder", folder, "--details", fail=True)
    for malformed in (["--folder"], ["--details", "--details"], ["Pictures/Chosen"]):
        assert not run(reader, *archive, *malformed, fail=True)

    def details(*args, fail):
        rows = run(reader, "--publication", publication, *args, "--details", fail=fail)
        summary = dict(row for row in rows if row[0] != "file")
        outcomes = {r[3]: r[1:3] for r in rows if r[0] == "file"}
        assert len(outcomes) + len(summary) == len(rows)
        assert len(outcomes) == int(summary["matched"]) + int(summary["failed"])
        return summary, outcomes

    item = root / "Pictures" / "100%.jpg"
    item.write_bytes(b"!" + payload[1:])
    # A same-length mismatch in a sibling must not affect the nested scope.
    summary, outcomes = details(*chosen, fail=False)
    assert summary["matched"] == "300" and summary["folder"] == "Pictures/Chosen"
    assert outcomes["Pictures/Chosen/renamed-photo"] == ["matched", "3"]
    assert "Pictures/Chosen/photo-299" not in outcomes
    missing = item.parent / "Chosen" / "photo-001"
    shorter = item.parent / "Chosen" / "photo-002"
    missing.unlink()
    shorter.write_bytes(b"")
    summary, outcomes = details(*archive, "--folder", "%50ictures", fail=True)
    assert summary["matched"] == "298" and summary["failed"] == "3"
    assert summary["folder"] == "Pictures" and outcomes[summary["first_failure"]][0] != "matched"
    assert outcomes["Pictures/100%25.jpg"] == ["different", str(len(payload))]
    assert outcomes["Pictures/Chosen/photo-001"] == ["unavailable", "1"]
    assert outcomes["Pictures/Chosen/photo-002"] == ["length", "1"]
    assert not missing.exists() and not shorter.read_bytes()
    missing.write_bytes(b"1")
    shorter.write_bytes(b"2")
    item.write_bytes(payload)
    if os.name == "nt":
        with item.open("r+b"):
            summary, outcomes = details(*chosen, fail=False)
            assert summary["matched"] == "300"
            summary, outcomes = details(*archive, "--folder", "Pictures", fail=True)
            assert summary["failed"] == "1"
            assert outcomes["Pictures/100%25.jpg"] == ["unavailable", str(len(payload))]
    summary, outcomes = details(*archive, fail=True)
    assert "folder" not in summary and summary["matched"] == "302"
    assert outcomes["marker"] == ["matched", "0"]
    assert unquote_to_bytes(summary["first_failure"]) == raw_path
    assert outcomes[summary["first_failure"]] == ["unavailable", "10"]


def check_native_file_times(reader, catalog, name, restored):
    record = run(reader, "show", catalog, name)
    # Catalog timestamps may have higher precision than Windows FILETIME.
    modified = int(record[0][8])
    created = int(dict(record[1:])["btime_ns"])
    actual = restored.stat()
    assert actual.st_mtime_ns == modified // 100 * 100, (restored, actual, modified)
    if created and hasattr(actual, "st_birthtime_ns"):
        assert actual.st_birthtime_ns == created // 100 * 100, (restored, actual, created)


def check_native_restore(reader, directory, ledger, active, root):
    source = dict(run(reader, "info", directory / "offline.cci"))["source"]
    working = root.parent / "Restored"
    working.mkdir()
    review = ["archive-restore-check", active, root, source, working]
    execute = ["archive-restore", active, root, source, working]
    run(reader, "archive-restore-check", ledger, root, source, working, alternate, fail=True)
    run(reader, *review[:-1], root, alternate, fail=True)
    run(reader, *review, "%2E%2E", fail=True)
    run(reader, *review, "Family", fail=True)  # colon in a recorded POSIX name
    checked = dict(run(reader, *review, alternate))
    assert checked["files"] == "1" and checked["required_bytes"] == str(len(payload))
    assert checked["conflicts"] == "0" and checked["missing"] == "0"
    assert not list(working.iterdir())
    run(reader, *execute, checked["review"], "empty", fail=True)
    run(reader, *execute, "old", alternate, fail=True)
    assert not list(working.iterdir())
    existing = working / alternate
    existing.write_bytes(b"untouched")
    run(reader, *execute, checked["review"], alternate, fail=True)
    assert existing.read_bytes() == b"untouched"
    existing.unlink()
    done = dict(run(reader, *execute, checked["review"], alternate))
    assert existing.read_bytes() == payload and "verified" in done["result"]
    check_native_file_times(reader, directory / "offline.cci", alternate, existing)
    checked = dict(run(reader, *review, "empty"))
    assert checked["empty_files"] == "1"
    run(reader, *execute, checked["review"], "empty")
    assert (working / "empty").read_bytes() == b""
    check_native_file_times(reader, directory / "offline.cci", "empty", working / "empty")
    print("Native restore, alias data, empty file, preview and no-overwrite guards passed.")


def check_payloads(reader, directory):
    ledger = directory / "offline.ccr"
    info = dict(run(reader, "archive-info", ledger))
    project = directory / "offline.ccp"
    saved = dict(run(reader, "project-info", project))
    assert saved["archive"] == info["archive"]
    query = ["--publication", info["publication"], "archive-reconcile", ledger, project]
    run(reader, *query, "--project-publication", "old", fail=True)
    run(reader, *query, "0", "0", fail=True)
    run(reader, "--publication", "wrong", *query[2:], fail=True)
    query.extend(["--project-publication", saved["publication"]])
    report, issues = reconcile(reader, *query)
    assert report["complete_records"][0] == "304" and report["recorded"][0] == "304", report
    assert report["matched"] == ["0", "0"] and report["issues"] == ["2"], report
    assert {r[0] for r in issues} == {"pending", "extra_record"}, issues
    assert next(r for r in issues if r[0] == "extra_record")[-1] == "Pictures/Chosen/photo-299"
    assert reconcile(reader, *query, "1", "1")[1] == issues[1:]
    report, first = reconcile(reader, *query, "--all", "0", "2")
    assert report["page"] == ["306", "0"] and len(first) == 2, report
    assert first[0][0] == "recorded" and first[0][4] == "offline", first
    with tempfile.TemporaryDirectory() as work:
        root = Path(work) / "Archive 🌷"
        control = root / ".ccurate"
        control.mkdir(parents=True)
        pictures = root / "Pictures"
        chosen = pictures / "Chosen"
        chosen.mkdir(parents=True)
        item = pictures / "100%.jpg"
        item.write_bytes(payload)
        marker = root / "marker"
        marker.touch()
        active = control / "archive.ccr"
        one = ["archive-payload", ledger, "Pictures/100%25.jpg", root]
        run(reader, *one, fail=True)
        live = [*query, "--live", root]
        run(reader, *live, fail=True)
        shutil.copyfile(ledger, control / "unchecked.ccr")
        run(reader, *one, fail=True)
        (control / "unchecked.ccr").rename(active)
        if os.name == "nt":
            check_native_restore(reader, directory, ledger, active, root)
        run(reader, "--publication", "0" * 64, *one, fail=True)
        result = dict(run(reader, "--publication", info["publication"], *one))
        assert result["archive"] == info["archive"] and result["matched"] == "1"
        assert result["destination"] == "Pictures/100%25.jpg" and "bytes only" in result["evidence"]
        run(reader, "archive-payload", ledger, "marker", root)
        run(reader, "archive-payload", ledger, "Blank", root, fail=True)
        run(reader, "archive-payload", ledger, "%2E%2E/outside", root, fail=True)
        run(reader, "archive-payload", ledger, "Pictures/Chosen/photo-299", root, fail=True)
        extra = root / "extra"
        extra.mkdir()
        (extra / "a").write_bytes(b"extra")
        item.write_bytes(b"!" + payload[1:])
        report, issues = reconcile(reader, *live, "0", "1000")
        assert report["matched"] == ["1", "0"] and report["directory"][0] == "1", report
        assert report["changed"] == ["1", str(len(payload))], report
        assert report["untracked"] == ["2", "5"] and int(report["missing"][0]) >= 299, report
        assert any(r[:2] == ["untracked", "extra/a"] for r in issues)
        assert any(r[:2] == ["changed", "Pictures/100%25.jpg"] for r in issues)
        assert any(r[:2] == ["missing", "Blank"] for r in issues)
        (extra / "a").unlink()
        extra.rmdir()
        assert dict(run(reader, *one, fail=True))["failed"] == "1"
        item.write_bytes(payload[:-1])
        run(reader, *one, fail=True)
        item.write_bytes(payload)
        if os.name == "nt":
            with item.open("r+b"):
                run(reader, *one, fail=True)
        archive = Path(work) / "outside"
        pictures.rename(archive)
        if os.name == "nt":
            subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", "Pictures", "..\\outside"],
                           cwd=root, check=True, stdout=subprocess.PIPE)
            run(reader, *one, fail=True)
            report, _ = reconcile(reader, *live)
            assert int(report["unreadable"][0]) >= 300 and report["matched"][0] == "1"
            pictures.rmdir()
        else:
            pictures.symlink_to(archive)
            run(reader, *one, fail=True)
            report, _ = reconcile(reader, *live)
            assert int(report["unreadable"][0]) >= 300 and report["matched"][0] == "1"
            pictures.unlink()
        archive.rename(pictures)
        (root / "Blank").mkdir()
        for i in range(300):
            name = "renamed-photo" if i == 299 else f"photo-{i:03d}"
            (chosen / name).write_bytes(str(i).encode("ascii"))
        run(reader, "archive-payload", ledger, "Pictures/Chosen/renamed-photo", root)
        check_payload_scope(reader, ledger, root, info["publication"])
        all_files = ["archive-payloads", ledger, root]
        report = dict(run(reader, *all_files, fail=True))
        assert report["matched"] == "302" and report["failed"] == "1", report
        assert unquote_to_bytes(report["first_failure"]) == raw_path
        if os.name != "nt":
            with open(os.path.join(os.fsencode(root), raw_path), "xb") as stream:
                stream.write(b"POSIX only")
            assert dict(run(reader, *all_files))["matched"] == "303"
            report, issues = reconcile(reader, *live)
            assert report["matched"][0] == "302" and report["directory"][0] == "2", report
            assert report["issues"] == ["2"] and len(issues) == 2, report
            item.unlink()
            item.symlink_to(marker)
            report, _ = reconcile(reader, *live)
            assert report["unreadable"][0] == "1"
            run(reader, *one, fail=True)
            item.unlink()
            item.write_bytes(payload)
        assert ledger.read_bytes() == active.read_bytes()
        damaged = bytearray(active.read_bytes())
        damaged[len(damaged) // 2] ^= 1
        active.write_bytes(damaged)
        run(reader, *live, fail=True)
        run(reader, *one, fail=True)
        assert not run(reader, *all_files, "--folder", "Pictures", "--details", fail=True)
    print("Live payload checks, subtrees, individual outcomes, exact ledger and links passed.")


def check_native_retry(reader):
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / "source"
        album = source / "Żaba"
        album.mkdir(parents=True)
        selected = album / "100%"
        pending = source / "pending"
        unrelated = source / "unrelated"
        selected.write_bytes(payload)
        pending.write_bytes(payload)
        unrelated.write_bytes(payload)
        original_catalog = Path(work) / "original.cci"
        result = Path(work) / "result.cci"
        with selected.open("r+b"), pending.open("r+b"):
            run(reader, "scan", original_catalog, source, "Retry", "", "--exclude", "skip")
        pristine = original_catalog.read_bytes()
        info = dict(run(reader, "info", original_catalog))
        assert info["unverified"] == "2"
        tag = ["--publication", info["publication"]]
        base = [original_catalog, source, result]
        preview = [*tag, "review-refresh", *base, "--retry"]
        confirm = [*tag, "refresh", *base, "--retry"]
        path = "Żaba/100%25"
        for invalid in ("unrelated", "Żaba", "../outside", "pending:stream", "absent"):
            run(reader, *preview, invalid, fail=True)
        with selected.open("r+b"):
            run(reader, *preview, path, fail=True)
        if info["windows_refresh"] != "incremental or rehash":
            run(reader, *preview, path, fail=True)
            assert not result.exists()
            return
        # The retry must not enumerate the root or replace its prior observations.
        (source / "new").write_bytes(b"added")
        unrelated.write_bytes(b"changed")
        review = dict(run(reader, *preview, path))
        assert unquote_to_bytes(review["File"]).decode() == "Żaba/100%"
        assert "Locked" in review["Last issue"] and review["File bytes"] == str(len(payload))
        ticket = review["review"]
        run(reader, *confirm, "pending", ticket, fail=True)
        run(reader, *tag, "refresh", *base, "--incremental", ticket, fail=True)
        run(reader, *confirm, path, "0" * 64, fail=True)
        with selected.open("r+b"):
            run(reader, *confirm, path, ticket, fail=True)
        assert not result.exists() and original_catalog.read_bytes() == pristine
        ticket = dict(run(reader, *preview, path))["review"]
        with unrelated.open("r+b"):
            rows = run(reader, *confirm, path, ticket)
        assert rows[0][3:] == ["1", "1"], rows
        run(reader, "verify", result)
        fresh = dict(run(reader, "info", result))
        assert fresh["publication"] != info["publication"]
        for field in ("source", "scanned_unix", "files", "excluded", "root"):
            assert fresh[field] == info[field], field
        assert run(reader, "show", result, path)[0][4] == digest
        assert run(reader, "show", result, "unrelated")[0][4] == digest
        assert run(reader, "locations", result, path)[0] == ["page", "2", "0"]
        assert run(reader, "issues", result)[1][1] == "pending"
        run(reader, "show", result, "new", fail=True)
        saved = result.read_bytes()
        run(reader, *confirm, path, ticket, fail=True)
        assert result.read_bytes() == saved and original_catalog.read_bytes() == pristine
        result.unlink()
        ticket = dict(run(reader, *preview, path))["review"]
        selected.write_bytes(b"different length")
        run(reader, *confirm, path, ticket, fail=True)
        run(reader, *preview, path, fail=True)
        assert not result.exists() and original_catalog.read_bytes() == pristine
    print("Reviewed exact-file retry, locked writers and preserved offline rows passed.")


def check_native_copy(reader):
    with tempfile.TemporaryDirectory() as work:
        base = Path(work)
        source = base / "Source"
        target = base / "Archive"
        other = base / "Other"
        for root in (source, target, other):
            root.mkdir()
        (source / "photo").write_bytes(payload)
        os.utime(source / "photo", ns=(1500000000000000000, 1500000000123456700))
        (source / "blank").touch()
        catalog, draft, approved, bound = [base / f for f in ("one.cci", "draft", "approved", "bound")]
        run(reader, "scan", catalog, source, "Primary", "", "--whole")
        info = dict(run(reader, "info", catalog))
        if info["windows_refresh"] != "incremental or rehash":
            run(reader, "verify", catalog)
            print("Volume identity unavailable for Windows physical copy.")
            return
        pub = info["publication"]
        link = ["--catalog", catalog, pub]
        run(reader, "new-draft", draft, "Export", *link, "--place", "photo", "Photos/file",
            "--place", "blank", "zero")
        request = [draft, dict(run(reader, "project-info", draft))["publication"], approved]
        ticket = run(reader, "review-approval", *request, *link)[-1][1]
        run(reader, "approve-draft", *request, ticket, *link)
        first = [approved, dict(run(reader, "project-info", approved))["publication"], target, bound]
        live = ["--source", catalog, pub, source]
        offline = live[:-1] + ["-"]
        run(reader, "review-copy", *first, *live[:-1], other, fail=True)
        run(reader, "review-copy", *first[:2], source, bound, *live, fail=True)
        run(reader, "review-copy", *first[:2], source, bound, *offline, fail=True)
        run(reader, "review-copy", *first[:3], target / "zero", *live, fail=True)
        run(reader, "review-copy", *first[:3], source / "bound", *offline, fail=True)
        assert not (source / "bound").exists() and not (source / ".ccurate").exists()
        # The aliases are both absent until the first publication. Reject
        # them during preview, including conflicts in an implicit folder.
        for i, second in enumerate(("Żaba/FILE", "żaba/other", "Żaba/File/nested")):
            collision = base / f"case-draft-{i}"
            conflict = base / f"case-approved-{i}"
            run(reader, "new-draft", collision, "Case", *link, "--place", "photo", "Żaba/file",
                "--place", "blank", second)
            step = [collision, dict(run(reader, "project-info", collision))["publication"], conflict]
            ticket = run(reader, "review-approval", *step, *link)[-1][1]
            run(reader, "approve-draft", *step, ticket, *link)
            current = dict(run(reader, "project-info", conflict))["publication"]
            run(reader, "review-copy", conflict, current, target, bound, *live, fail=True)
            assert not list(target.iterdir()) and not bound.exists()
        ticket = dict(run(reader, "review-copy", *first, *live))["review"]
        assert not list(target.iterdir()) and not bound.exists()
        run(reader, "execute-copy", *first[:2], other, bound, ticket, *live, fail=True)
        # Keep the original creation time but change the path on the same
        # volume. A sibling substituted at the old name must also invalidate
        # the previous review even if the two creation times are identical.
        parked = base / "Parked"
        source.rename(parked)
        run(reader, "review-copy", *first, *live[:-1], parked, fail=True)
        run(reader, "--publication", pub, "review-refresh", catalog, parked, base / "changed.cci",
            "--rehash", fail=True)
        other.rename(source)
        run(reader, "execute-copy", *first, ticket, *live, fail=True)
        source.rename(other)
        parked.rename(source)
        assert not list(target.iterdir()) and not bound.exists()
        run(reader, "execute-copy", *first, "wrong", *live, fail=True)
        assert not bound.exists() and not list(other.iterdir()) and not list(target.iterdir())
        ticket = dict(run(reader, "review-copy", *first, *offline))["review"]
        waiting = dict(run(reader, "execute-copy", *first, ticket, *offline, fail=True,
                           reason=b"Reconnect a verified supplier"))
        assert waiting["waiting"] == "1" and waiting["completed"] == "1", waiting
        assert bound.is_file() and (target / "zero").read_bytes() == b""
        assert not (target / "Photos/file").exists()
        link_info = dict(run(reader, "project-info", bound))
        assert link_info["archive"]
        resume = [bound, link_info["publication"], target, "-"]
        ticket = dict(run(reader, "review-copy", *resume, *live))["review"]
        result = dict(run(reader, "execute-copy", *resume, ticket, *live))
        assert result["completed"] == "2" and result["waiting"] == "0", result
        assert (target / "Photos/file").read_bytes() == payload
        ledger = target / ".ccurate/archive.ccr"
        run(reader, "archive-verify", ledger)
        run(reader, "archive-payloads", ledger, target)
        check_native_file_times(reader, catalog, "blank", target / "zero")
        file = target / "Photos/file"
        check_native_file_times(reader, catalog, "photo", file)
        audit = ["archive-payloads", ledger, target]
        single = ["archive-payload", ledger, "Photos/file", target]
        assert dict(run(reader, *audit, "--times"))["matched"] == "2"
        assert dict(run(reader, *single, "--times"))["matched"] == "1"
        before = ledger.read_bytes()
        saved = file.stat()
        os.utime(file, ns=(saved.st_atime_ns, saved.st_mtime_ns + 1000000000))
        assert dict(run(reader, *audit))["matched"] == "2"
        run(reader, *single, "--times", fail=True)
        mismatches = run(reader, *audit, "--folder", "Photos", "--times", "--details", fail=True)
        assert ["file", "times", str(len(payload)), "Photos/file"] in mismatches, mismatches
        run(reader, "review-copy", *resume, *live, fail=True)
        assert before == ledger.read_bytes() and file.read_bytes() == payload
        os.utime(file, ns=(saved.st_atime_ns, saved.st_mtime_ns))
        assert dict(run(reader, *audit, "--times"))["matched"] == "2"
        ticket = dict(run(reader, "review-copy", *resume, *offline))["review"]
        run(reader, "execute-copy", *resume, ticket, *offline)
        assert before == ledger.read_bytes()
        old_name, new_name = "Photos/file", "Photos/new"
        publication = dict(run(reader, "archive-info", ledger))["publication"]
        move = [target, publication, old_name, new_name]
        ticket = dict(run(reader, "review-relocate", *move))["review"]
        assert before == ledger.read_bytes() and (target / old_name).is_file()
        run(reader, "relocate", *move, "wrong", fail=True)
        (target / new_name).write_bytes(b"preserve")
        run(reader, "relocate", *move, ticket, fail=True)
        assert (target / new_name).read_bytes() == b"preserve"
        (target / new_name).unlink()
        run(reader, "relocate", *move, ticket)
        assert (target / new_name).read_bytes() == payload and not (target / old_name).exists()
        run(reader, "archive-verify", ledger)
        run(reader, "archive-payloads", ledger, target)
        run(reader, "review-relocate", *move, fail=True)
        run(reader, "review-copy", *resume, *live, fail=True)
        assert not (target / old_name).exists()
        (target / new_name).rename(target / old_name)
        current = dict(run(reader, "archive-info", ledger))["publication"]
        move = [target, current, new_name, old_name]
        preview = dict(run(reader, "review-relocate", *move))
        assert preview["action"] == "recover", preview
        run(reader, "relocate", *move, preview["review"])
        run(reader, "archive-payloads", ledger, target)
        (target / "Photos/file").write_bytes(b"changed")
        run(reader, "review-copy", *resume, *live, fail=True)
        assert (target / "Photos/file").read_bytes() == b"changed"
    print("Native Windows review, wrong-target guards, ledger creation, resume and payload checks passed.")


def check_native_scan(reader):
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / "Źródło"
        (source / "Żaba").mkdir(parents=True)
        (source / "skip").mkdir()
        (source / "skip" / "ignored").write_bytes(payload)
        (source / "Żaba" / "100%.jpg").write_bytes(payload)
        (source / "busy").write_bytes(b"busy")
        (source / "alias").write_bytes(payload)
        (source / "empty").touch()
        (source / ".hidden").mkdir()
        for i in range(260):
            (source / ".hidden" / f"part-{i:03d}").write_bytes(bytes([i % 256]))
        target = Path(work) / "nowy katalog.cci"
        run(reader, "scan", target, source, "Żaba", "", fail=True)
        run(reader, "scan", source / "invalid.cci", source, "Żaba", "", "--whole", fail=True)
        run(reader, "scan", target, source, "Żaba", "", "--exclude", "../outside", fail=True)
        run(reader, "scan", str(target) + ":candidate", source, "Żaba", "", "--whole", fail=True)
        assert not target.exists() and not (source / "invalid.cci").exists()
        scope = run(reader, "scope", source, ".", "0")
        assert ["folder", "skip", "visible"] in scope
        assert run(reader, "scope", source, ".hidden", "0")[-1] == ["next", "128"]
        assert len(run(reader, "scope", source, ".hidden", "256")) == 4
        with (source / "busy").open("r+b"):
            result = run(reader, "scan", target, source, "Żaba", "Test", "--exclude", "skip")
        assert result[0][0:2] == ["scan", "264"] and result[0][3] == "1", result
        data = target.read_bytes()
        run(reader, "scan", target, source, "Existing", "", "--whole", fail=True)
        assert data == target.read_bytes()
        run(reader, "verify", target)
        info = dict(run(reader, "info", target))
        assert info["files"] == "264" and info["unverified"] == "1", info
        problems = run(reader, "issues", target)
        assert info["issues"] == "1" and problems[1][1] == "busy", problems
        assert "Locked" in problems[1][3] and problems[1][4:] == ["", ""], problems
        assert info["excluded"] == "skip" and info["empty"] == "1"
        assert unquote_to_bytes(info["label"]).decode() == "Żaba"
        record = run(reader, "show", target, "Żaba/100%25.jpg")
        assert record[0][4] == digest and dict(record[1:])["owner_policy"] == "local"
        assert "Locked" in dict(run(reader, "show", target, "busy")[1:])["verification"]
        run(reader, "show", target, "skip/ignored", fail=True)
        second = Path(work) / "full.cci"
        run(reader, "scan", second, source, "All", "", "--whole")
        run(reader, "verify", second)
        second_info = dict(run(reader, "info", second))
        assert second_info["unverified"] == "0"
        overlap = run(reader, "compare-catalogs", "0", "24", "--catalog", target,
                      info["publication"], "--catalog", second, second_info["publication"])
        assert ["scope", "2", "0", "no_plan", "partial"] in overlap
        assert ["unverified", "1"] in overlap
        assert ["overlap", second_info["source"], info["source"]] in overlap
        tree = run(reader, "disk-usage", "3", "bytes", "-", info["source"], ".",
                   "--catalog", target, info["publication"])
        assert next(row for row in tree if row[0] == "balance")[6] == "1"
        unresolved = run(reader, "search-catalogs", "? status:unverified", "0", "10",
                         "--catalog", target, info["publication"])
        busy = next(row for row in unresolved if row[0] == "match")
        assert busy[2] == "busy" and busy[4:7] == ["", "0", "0"], busy
        assert busy[10] == "unverified" and "Locked" in busy[11], busy
        assert unresolved[-2] == ["results", "1", "0", "1", "1", "0"]
        assert len(list(Path(work).iterdir())) == 3
        updated = Path(work) / "updated.cci"
        checked = Path(work) / "checked.cci"
        prefix = ["--publication", info["publication"]]
        run(reader, "review-refresh", target, source, updated, "--rehash", fail=True)
        run(reader, *prefix, "review-refresh", target, source, target, "--rehash", fail=True)
        run(reader, *prefix, "review-refresh", second, source, updated, "--rehash", fail=True)
        run(reader, *prefix, "review-refresh", target, source, source / "bad", "--rehash",
            fail=True)
        review = dict(run(reader, *prefix, "review-refresh", target, source, updated, "--rehash"))
        assert review["Exclude"] == "skip" and review["Source"] == info["source"]
        run(reader, *prefix, "refresh", target, source, updated, "--incremental",
            review["review"], fail=True)
        run(reader, *prefix, "refresh", target, source, checked, "--rehash",
            review["review"], fail=True)
        run(reader, *prefix, "refresh", target, source, updated, "--rehash", "0" * 64, fail=True)
        assert not checked.exists() and not updated.exists()
        (source / "alias").write_bytes(b"fresh")
        mode = "--incremental" if review["Binding"].startswith("Volume") else "--rehash"
        review = dict(run(reader, *prefix, "review-refresh", target, source, updated, mode))
        result = run(reader, *prefix, "refresh", target, source, updated, mode, review["review"])
        assert result[0][3] == "0" and (int(result[0][4]) > 0) == (mode == "--incremental"), result
        new = dict(run(reader, "info", updated))
        assert new["publication"] != info["publication"]
        for field in ("source", "label", "comment", "excluded", "files"):
            assert new[field] == info[field], field
        run(reader, "verify", updated)
        assert run(reader, "issues", updated) == [["page", "0", "0"]]
        assert run(reader, "show", updated, "alias")[0][4] == hashlib.sha512(b"fresh").hexdigest()
        assert run(reader, "show", updated, "busy")[0][4] == hashlib.sha512(b"busy").hexdigest()
        run(reader, "show", updated, "skip/ignored", fail=True)
        prefix = ["--publication", new["publication"]]
        review = dict(run(reader, *prefix, "review-refresh", updated, source, checked, "--rehash"))
        result = run(reader, *prefix, "refresh", updated, source, checked, "--rehash",
                     review["review"])
        assert result[0][3:] == ["0", "0"], result
        assert dict(run(reader, "info", checked))["source"] == info["source"]
        run(reader, "verify", checked)
        assert target.read_bytes() == data and len(list(Path(work).iterdir())) == 5
        attached = ["--catalog", target, info["publication"]]
        run(reader, "new-draft", source / "unsafe.ccp", "Invalid", *attached, fail=True)
        run(reader, "new-draft", Path(work) / "blocked.ccp", "Invalid", *attached,
            "--place", "busy", "blocked", fail=True)
        draft = Path(work) / "two-sources.ccp"
        run(reader, "new-draft", draft, "New", *attached, "--place", "alias", "a",
            "--catalog", second, dict(run(reader, "info", second))["publication"],
            "--place", "alias", "b")
        summary = dict(run(reader, "project-info", draft))
        assert summary["sources"] == "2" and summary["placements"] == "1", summary
        run(reader, "new-draft", Path(work) / "replaced.ccp", "Changed", "--from", draft,
            summary["publication"], "--catalog", updated, new["publication"], "--catalog",
            second, dict(run(reader, "info", second))["publication"], fail=True)
        assert not (Path(work) / "replaced.ccp").exists()
        approved = Path(work) / "approved.ccp"
        links = [*attached, "--catalog", second, dict(run(reader, "info", second))["publication"]]
        base = [draft, summary["publication"], approved]
        run(reader, "review-approval", *base, *attached, *attached, fail=True)
        run(reader, "review-approval", *base, "--catalog", updated, new["publication"],
            *links[3:], fail=True)
        review = run(reader, "review-approval", *base, *links)
        assert review[0][0:3] == ["validation", "1", "0"] and review[0][-1] == "1", review
        run(reader, "approve-draft", *base, review[-1][1], *links)
        assert dict(run(reader, "project-info", approved))["state"] == "approved"
        successor = Path(work) / "successor.ccp"
        step = [draft, summary["publication"], successor]
        updated_links = ["--catalog", updated, new["publication"], *links[3:]]
        change = dict(run(reader, "review-catalog-change", *step, *updated_links))
        assert change["different_bytes"] == "a"
        run(reader, "change-draft-catalog", *step, change["review"], *updated_links)
        changed = Path(work) / "changed.ccp"
        correction = [successor, dict(run(reader, "project-info", successor))["publication"], changed, "a"]
        detail = dict(run(reader, "review-replacement", *correction, *updated_links))
        run(reader, "replace-draft", *correction, detail["review"], *updated_links)
        assert dict(run(reader, "project-show", changed, "a"))["bytes"] == "5"
        print("Native scan, refresh, rehash, busy file retry and no-replace publication passed.")


def check_draft(reader, catalog, token, encoded):
    with tempfile.TemporaryDirectory() as work:
        draft = Path(work) / "Projekt Ś.ccp"
        attached = [draft, "Test", "--catalog", catalog, token]
        run(reader, "new-draft", draft, "Test", "--place", "Alias.bin", "a", fail=True)
        run(reader, "new-draft", draft, "Test", "--catalog", catalog, "obsolete", fail=True)
        run(reader, "new-draft", *attached, "--catalog", catalog, token, fail=True)
        run(reader, "new-draft", *attached, "--place", "Alias.bin", "../escape", fail=True)
        run(reader, "new-draft", *attached, "--place", "Alias.bin", ".ccurate/x", fail=True)
        run(reader, "new-draft", *attached, "--place", "Alias.bin", "a",
            "--place", "alias.bin", "a", fail=True)
        choices = [*attached, "--place", "Alias.bin", "Selected/first",
                   "--place", original, "Other", "--place", "empty", "Selected/zero",
                   "--place", encoded, encoded, "--place", "dir", "Images"]
        preview = run(reader, "preview-draft", *choices)
        assert not draft.exists() and not list(Path(work).iterdir())
        assert ["covered", "Other", "Selected/first"] in preview, preview
        run(reader, "new-draft", *choices)
        data = draft.read_bytes()
        run(reader, "new-draft", *choices, fail=True)
        assert data == draft.read_bytes()
        run(reader, "project-verify", draft)
        summary = dict(run(reader, "project-info", draft))
        assert summary["sources"] == "1" and summary["state"] == "draft"
        assert summary["placements"] == "304" and summary["empty"] == "1", summary
        run(reader, "project-show", draft, "Images/photo-299")
        run(reader, "project-show", draft, encoded)
        run(reader, "project-show", draft, "Other", fail=True)
        run(reader, "project-show", draft, "Selected/first")
        approved = Path(work) / "approved.ccp"
        base = [draft, summary["publication"], approved]
        links = attached[2:]
        donor_args = [draft, summary["publication"], "Selected/first"]
        run(reader, "draft-origins", *donor_args, "0", "1", fail=True)
        run(reader, "draft-origins", *donor_args, "0", "0", *links, fail=True)
        run(reader, "draft-origins", *donor_args[:2], "Selected/zero", "0", "1", *links,
            fail=True)
        candidates = run(reader, "draft-origins", *donor_args, "0", "100", *links)
        assert candidates[0] == ["page", "2", "0", "1"], candidates
        assert run(reader, "draft-origins", *donor_args, "1", "1", *links)[1:] == candidates[2:]
        preferred = next(r for r in candidates[1:] if r[0] == "eligible")
        assert unquote_to_bytes(preferred[3]).decode() == original
        successor = Path(work) / "preferred.ccp"
        swap = [successor, "Alternative", "--from", *donor_args[:2], "--prefer",
                donor_args[2], preferred[1]]
        run(reader, "new-draft", *swap, alternate, *links, fail=True)
        run(reader, "new-draft", *swap, "alias.bin", *links, fail=True)
        run(reader, "new-draft", *swap, preferred[3], *links, "--reject", "Family", "on", fail=True)
        assert not successor.exists()
        run(reader, "new-draft", *swap, preferred[3], *links)
        chosen = dict(run(reader, "project-show", successor, "Selected/first"))
        assert chosen["original"] == preferred[3]
        restore = Path(work) / "restore-origin.ccp"
        run(reader, "new-draft", restore, "Undone", "--from", successor,
            dict(run(reader, "project-info", successor))["publication"], "--undo", "1", *links)
        assert dict(run(reader, "project-show", restore, "Selected/first"))["original"] == alternate
        run(reader, "review-approval", *base, fail=True)
        run(reader, "review-approval", draft, "wrong", approved, *links, fail=True)
        run(reader, "review-approval", *base, "--catalog", catalog, "obsolete", fail=True)
        review = run(reader, "review-approval", *base, *links)
        assert review[0][:6] == ["validation", "304", "0", "1", "0", "1"], review
        assert review[-1][0] == "review" and len(review[-1][1]) == 64, review
        ticket = review[-1][1]
        run(reader, "approve-draft", *base, "bad", *links, fail=True)
        other = Path(work) / "other.ccp"
        run(reader, "approve-draft", *base[:2], other, ticket, *links, fail=True)
        moved = Path(work) / "relocated.cci"
        shutil.copyfile(catalog, moved)
        run(reader, "approve-draft", *base, ticket, "--catalog", moved, token, fail=True)
        assert not approved.exists() and not other.exists()
        run(reader, "approve-draft", *base, ticket, *links)
        saved = dict(run(reader, "project-info", approved))
        assert saved["state"] == "approved" and saved["revision"] != summary["revision"]
        assert len(run(reader, "project-origins", approved, "Selected/first")) == 3
        run(reader, "approve-draft", *base, ticket, *links, fail=True)
        run(reader, "review-approval", approved, saved["publication"], other, *links, fail=True)
        assert draft.read_bytes() == data and not other.exists()
        continued = Path(work) / "continued.ccp"
        base = [continued, "Continued", "--from", draft, summary["publication"]]
        run(reader, "new-draft", *base, fail=True)
        run(reader, "new-draft", *base[:-1], "replaced", *attached[2:], fail=True)
        run(reader, "new-draft", *base, "--move", "Selected/first", "Images/photo-299",
            *attached[2:], fail=True)
        assert not continued.exists()
        changes = [*base, "--move", "Images", "Photos", "--remove", "Selected/zero",
                   *attached[2:], "--place", "alias.bin", "other"]
        run(reader, "preview-draft", *changes)
        assert not continued.exists()
        run(reader, "new-draft", *changes)
        assert data == draft.read_bytes()
        next_summary = dict(run(reader, "project-info", continued))
        assert next_summary["placements"] == "304" and next_summary["empty"] == "0"
        assert next_summary["state"] == "draft" and next_summary["sources"] == "1"
        assert next_summary["revision"] != summary["revision"]
        run(reader, "project-show", continued, "Photos/photo-299")
        run(reader, "project-show", continued, "Images/photo-299", fail=True)
        run(reader, "project-show", continued, "Selected/zero", fail=True)
        run(reader, "project-show", continued, "other")
        saved = continued.read_bytes()
        restored = Path(work) / "restored.ccp"
        step = [restored, "Reversed", "--from", continued, next_summary["publication"]]
        run(reader, "new-draft", *step, "--undo", "5", *links, fail=True)
        run(reader, "new-draft", *step, "--undo", "2", fail=True)
        run(reader, "new-draft", *step, "--undo", "2", "--goal", "wrong", *links, fail=True)
        run(reader, "new-draft", *step, "--undo", "2", *links,
            "--tag", "empty", "content", "Invalid", "on", fail=True)
        assert not restored.exists()
        changes = [*step, "--undo", "2", "--goal", "subset", *links,
                   "--review", encoded, "on", "--reject", "dir", "on",
                   "--tag", alternate, "content", "Both paths", "on",
                   "--collection", alternate, "path", "One path", "on"]
        assert ["decisions", "4"] in run(reader, "preview-draft", *changes)
        run(reader, "new-draft", *changes)
        assert continued.read_bytes() == saved
        state = dict(run(reader, "project-info", restored))
        assert state["undo"] == "2" and state["redo"] == "2" and state["goal"] == "subset"
        run(reader, "project-show", restored, "Selected/zero")
        run(reader, "project-show", restored, "other", fail=True)
        rows = run(reader, "project-decisions", restored)[1:]
        assert {r[0] for r in rows} == {"review", "reject", "tag", "collection"}
        assert next(r for r in rows if r[0] == "review")[2] == encoded
        assert next(r for r in rows if r[0] == "tag")[1:3] == ["content", digest]
        blocked = run(reader, "review-approval", restored, state["publication"],
                      Path(work) / "blocked.ccp", *links, fail=True)
        assert len([r for r in blocked if r[0] == "invalid"]) == 100
        assert not any(r[0] == "review" for r in blocked)
        redone = Path(work) / "redone.ccp"
        repeat = [redone, "Reapplied", "--from", restored, state["publication"], "--redo", "2",
                  *links, "--review", encoded, "off", "--reject", "dir", "off",
                  "--tag", original, "content", "Both paths", "off",
                  "--collection", alternate, "path", "One path", "off"]
        run(reader, "new-draft", *repeat)
        state = dict(run(reader, "project-info", redone))
        assert state["undo"] == "4" and state["redo"] == "0" and state["decisions"] == "0"
        run(reader, "project-show", redone, "other")
        run(reader, "project-show", redone, "Selected/zero", fail=True)
        run(reader, "new-draft", Path(work) / "empty.ccp", "Empty")
        assert dict(run(reader, "project-info", Path(work) / "empty.ccp"))["sources"] == "0"
        folders = Path(work) / "folders.ccp"
        arrangement = [folders, "Folders", "--notes", "Line one\nLine two", "--folder", "One/Two"]
        assert ["result", "0", "1", "0", "0", "0"] in run(reader, "preview-draft", *arrangement)
        run(reader, "new-draft", *arrangement)
        extra = dict(run(reader, "project-info", folders))
        assert extra["explicit_directories"] == "1"
        assert unquote_to_bytes(extra["notes"]) == b"Line one\nLine two"
        assert dict(run(reader, "project-show", folders, "One/Two"))["creation"] == "Virtual folder"
    print("New checked drafts, explicit attachment, folder placement and duplicate review passed.")


def check_draft_facts(reader, cli, directory):
    """Continue a formerly approved draft, then undo both edits on the native engine."""
    with tempfile.TemporaryDirectory() as work:
        root = Path(work) / "source"
        root.mkdir()
        original_file = root / "file"
        original_file.write_bytes(b"approved bytes")
        original_file.chmod(0o640)
        catalog = Path(work) / "source.cci"
        project = Path(work) / "draft.ccp"
        run(cli, "init", project, "Draft")
        uid = run(cli, "scan", project, catalog, root, "Disk", "Comment")[0][0]
        run(cli, "set-notes", project, "notes")
        run(cli, "tag", project, uid, "file", "content", "label", "on")
        run(cli, "add", project, uid, "file", "Before")
        run(cli, "approve", project)
        run(cli, "move", project, "Before", "After")
        original_image = project.read_bytes()
        source = dict(run(reader, "info", catalog))
        header = dict(run(reader, "project-info", project))
        before = dict(run(reader, "project-show", project, "After"))
        assert header["state"] == "draft" and before["mode"] == "0640", before
        continued = Path(work) / "continued.ccp"
        run(reader, "new-draft", continued, "Version", "--from", project, header["publication"],
            "--move", "After", "Next", "--catalog", catalog, source["publication"])
        assert project.read_bytes() == original_image
        after = dict(run(reader, "project-show", continued, "Next"))
        assert after == dict(before, destination="Next"), after
        assert dict(run(reader, "project-info", continued))["notes"] == "notes"
        assert run(reader, "project-decisions", project) == run(reader, "project-decisions", continued)
        approved = Path(work) / "approved.ccp"
        base = [continued, dict(run(reader, "project-info", continued))["publication"], approved]
        links = ["--catalog", catalog, source["publication"]]
        review = run(reader, "review-approval", *base, *links)
        run(reader, "approve-draft", *base, review[-1][1], *links)
        assert dict(run(reader, "project-show", approved, "Next")) == after
        assert run(cli, "status", approved)[0][2] == "1"
        target = Path(work) / "target"
        target.mkdir()
        run(cli, "preflight", approved, target)
        assert not list(target.iterdir())
        reversed_copy = Path(work) / "reversed.ccp"
        run(reader, "new-draft", reversed_copy, "Review", "--from", *base[:2], "--undo", "1",
            "--goal", "decide", *links, "--review", "file", "on",
            "--collection", "file", "path", "Folder", "on")
        assert run(cli, "goal", reversed_copy) == [["goal", "decide"]]
        decisions = run(cli, "decisions", reversed_copy, uid, "file")
        assert ["state", "1", "0"] in decisions and ["collection", "path", "Folder"] in decisions
        run(cli, "redo", reversed_copy)
        assert dict(run(reader, "project-show", reversed_copy, "Next")) == after
        run(cli, "undo", continued)
        assert dict(run(reader, "project-show", continued, "After")) == before
        run(cli, "undo", continued)
        assert dict(run(reader, "project-show", continued, "Before")) == dict(before, destination="Before")
        original_file.write_bytes(b"replacement")
        run(cli, "incremental", project, uid)
        assert run(cli, "status", approved)[0][2] == "0"
        run(cli, "preflight", approved, target, fail=True)
        assert not list(target.iterdir())
        run(reader, "review-approval", continued, dict(run(reader, "project-info", continued))[
            "publication"], Path(work) / "stale.ccp", *links, fail=True)
        changed = Path(work) / "changed.ccp"
        saved = project.read_bytes()
        proposal = [project, dict(run(reader, "project-info", project))["publication"], changed, "After"]
        updated = ["--catalog", catalog, dict(run(reader, "info", catalog))["publication"]]
        continued_info = dict(run(reader, "project-info", continued))
        successor = Path(work) / "successor.ccp"
        update = [continued, continued_info["publication"], successor]
        run(reader, "review-catalog-change", *update, *links, fail=True)
        edit = dict(run(reader, "review-catalog-change", *update, *updated))
        assert edit["different_bytes"] == "Before" and edit["previous_publication"] == links[2]
        assert edit["new_publication"] == updated[2] and edit["binding_to_clear"] == str(root)
        assert edit["removed_decisions"] == "1"
        run(reader, "change-draft-catalog", *update, "wrong", *updated, fail=True)
        assert not successor.exists()
        run(reader, "change-draft-catalog", *update, edit["review"], *updated)
        assert dict(run(reader, "project-show", successor, "Before"))["bytes"] == "14"
        assert dict(run(reader, "project-info", successor))["state"] == "draft"
        assert run(cli, "status", successor)[1][3] == ""
        assert run(cli, "plan", successor)[0][2] == "14"
        run(cli, "approve", successor, fail=True)
        run(reader, "review-replacement", *proposal, *links, fail=True)
        detail = dict(run(reader, "review-replacement", *proposal, *updated))
        assert detail["old_bytes"] == "14" and detail["new_bytes"] == "11"
        assert detail["new_sha512"] == hashlib.sha512(b"replacement").hexdigest()
        run(reader, "replace-draft", *proposal, "wrong", *updated, fail=True)
        assert not changed.exists()
        run(reader, "replace-draft", *proposal, detail["review"], *updated)
        assert project.read_bytes() == saved
        assert dict(run(reader, "project-info", changed))["state"] == "draft"
        assert run(cli, "plan", changed)[0][2] == "11"
        run(cli, "undo", changed)
        assert run(cli, "plan", changed)[0][2] == "14"
        run(cli, "redo", changed)
        run(cli, "approve", changed)
        run(cli, "preflight", changed, target)
        assert not list(target.iterdir())
        subprocess.run([cli, "execute", changed, target, "--interactive"], input=b"COPY\n",
                       check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
        active = target / ".ccurate" / "archive.ccr"
        saved = changed.read_bytes(), active.read_bytes()
        run(reader, "archive-reconcile", active, project, fail=True)
        run(reader, "archive-reconcile", active, directory / "offline.ccp", fail=True)
        report, issues = reconcile(reader, "archive-reconcile", active, changed)
        assert not issues and report["recorded"] == ["1", "11"] and report["issues"] == ["0"]
        report, issues = reconcile(reader, "archive-reconcile", active, changed, "--live", target)
        assert not issues and report["matched"] == ["1", "11"] and report["issues"] == ["0"]
        assert saved == (changed.read_bytes(), active.read_bytes())
    print("Portable approval, changed donors, frozen metadata, labels and undo history passed.")


def check_comparison(reader, directory):
    project = directory / "offline.ccp"
    first, second = directory / "offline.cci", directory / "other.cci"
    pristine = [p.read_bytes() for p in (project, first, second)]
    plan = ["--plan", project, dict(run(reader, "project-info", project))["publication"]]
    a, b = [dict(run(reader, "info", path)) for path in (first, second)]
    link_a = ["--catalog", first, a["publication"]]
    link_b = ["--catalog", second, b["publication"]]
    links = link_a + link_b
    pair = a["source"] + "," + b["source"]
    common = str(len(payload))
    op = "compare-catalogs"
    args = [op, *plan]
    rows = run(reader, *args, "0", "10", *links)
    assert ["scope", "2", "2", "approved", "verified"] in rows, rows
    assert ["total", "303", a["distinct_bytes"]] in rows
    assert ["single-outside", "1", "20"] in rows, rows
    assert ["pair", a["source"], b["source"], "1", common, "1", common] in rows
    assert ["combination", "3", "1", common] in rows
    assert ["bucket", "2", "1", common] in rows and ["paths", "3", "1", common] in rows
    rows = run(reader, *args, "--panel", "0", "0", "4", "1", "1", *links)
    assert ["link", "0", "1", common, "0", "1"] in rows and ["combinations", "2"] in rows
    rows = run(reader, *args, "--groups", "contains", pair, "0", "20", *links)
    item = next(row for row in rows if row[0] == "group")
    assert item[3:] == [common, digest, "3", "2", "planned", "Pictures/100%25.jpg"], item
    assert rows[-1] == ["more", "0"]
    rows = run(reader, *args, "--locations", item[1], item[2], "2", "1", *links)
    assert ["page", "3", "2", "2"] in rows and rows[-1][:4] == [
        "location", b["source"], "Shared", "other"]
    rows = run(reader, *args, "--groups", "unplanned", "1", "0", "10", *links)
    assert [r[2] for r in rows if r[0] == "group"] == ["alias.bin"]
    rows = run(reader, op, "--groups", "min-sources", "1", "0", "2", *link_a)
    assert rows[1] == ["scope", "1", "0", "no_plan", "verified"]
    assert rows[-1] == ["more", "1"] and rows[2][-2:] == ["no_plan", ""]
    rows = run(reader, *args, "--groups", "only", b["source"], "0", "1", *link_b)
    assert rows[1] == ["scope", "1", "2", "approved", "verified"]
    assert rows[2][4:8] == [digest, "1", "1", "planned"]
    run(reader, op, "0", "100", *link_a, *link_a, fail=True)
    run(reader, op, "0", "100", "--catalog", second, a["publication"], fail=True)
    run(reader, op, "--plan", project, "changed", "0", "100", *links, fail=True)
    run(reader, *args, "--groups", "contains", pair, "0", "1", *link_a, fail=True)
    run(reader, *args, "--locations", b["source"], "other", "0", "1", *link_a, fail=True)
    run(reader, *args, "--locations", a["source"], "empty", "0", "1", *links, fail=True)
    op = "search-catalogs"
    rows = run(reader, op, *plan, "? paths:3 sources:2", "0", "100", *links)
    matches = [r for r in rows if r[0] == "match"]
    assert {unquote_to_bytes(r[2]).decode() for r in matches} == {original, alternate, "other"}
    assert all(r[4:9] == [digest, "3", "2", "planned", "Pictures/100%25.jpg"] for r in matches)
    assert rows[-2:] == [["results", "3", "0", "3", "0", "0"], ["more", "0"]]
    rows = run(reader, op, *plan, "? source:Shared distinct:yes plan:in", "0", "10", *links)
    assert rows[-3][1:3] == [b["source"], "other"]
    assert rows[-3][5:7] == ["3", "2"] and rows[-2][1] == "1"
    rows = run(reader, op, *plan, "? status:reviewed", "0", "10", *links)
    assert unquote_to_bytes(rows[-3][2]).decode() == original and rows[-2][1] == "1"
    rows = run(reader, op, *plan, "? format:png plan:out", "0", "10", *links)
    assert rows[-3][2] == "alias.bin" and rows[-3][12] == "png"
    assert "embedded" in rows[-3][15] and rows[-2][1] == "1"
    rows = run(reader, op, *plan, "? status:empty", "0", "10", *links)
    assert rows[-2] == ["results", "2", "0", "2", "0", "2"]
    assert [r[7] for r in rows if r[0] == "match"] == ["planned", "outside"]
    rows = run(reader, op, *plan, r"? name:\xFF", "0", "10", *links)
    assert unquote_to_bytes(rows[-3][2]) == raw_path
    rows = run(reader, op, "PHOTO-", "100", "100", *link_a)
    assert rows[2][2] == "dir/photo-100" and rows[-3][2] == "dir/photo-199"
    assert rows[-2:] == [["results", "300", "100", "100", "0", "0"], ["more", "1"]]
    rows = run(reader, op, "? distinct:yes", "0", "1", *links)
    assert rows[-2] == ["results", "303", "0", "1", "0", "0"]
    rows = run(reader, op, *plan, "? kind:file", "0", "10", *link_b)
    assert ["scope", "1", "2", "approved", "partial"] in rows
    matching = [r for r in rows if r[0] == "match"]
    assert {r[1] for r in matching} == {b["source"]}
    assert next(r for r in matching if r[2] == "other")[5:8] == ["1", "1", "planned"]
    assert len(matching) == 1
    rows = run(reader, op, *plan, "? source:Shared distinct:yes plan:in", "0", "10", *link_b)
    assert rows[-3][1:3] == [b["source"], "other"]
    assert rows[-3][5:7] == ["1", "1"] and rows[-2][1] == "1"
    rows = run(reader, op, *plan, "? status:reviewed", "0", "10", *link_b)
    assert rows[-2][1] == "0"
    run(reader, op, *plan, "? source:" + a["source"], "0", "10", *link_b, fail=True)
    run(reader, op, "? size:bad", "0", "1", *links, fail=True)
    run(reader, op, "photo-", "0", "0", *links, fail=True)
    run(reader, op, "photo-", "0", "1", "--catalog", first, b["publication"], fail=True)
    op = "disk-usage"
    rows = run(reader, op, *plan, "2", "bytes", "-", "-", ".", *links)
    balance = next(r for r in rows if r[0] == "balance")
    assert balance[1:11] == ["394816", "307", "132152", "262664", "0", "0", "2",
                             "132132", "303", "2"], balance
    roots = [r for r in rows if r[:3] == ["node", "1", "dir"]]
    assert [r[3] for r in roots] == [a["source"], b["source"]]
    rows = run(reader, op, *plan, "3", "name", "-", a["source"], "dir", *link_a)
    balance = next(r for r in rows if r[0] == "balance")
    assert balance[1:4] == ["790", "300", "790"] and balance[12].endswith("dir/photo-031")
    following = run(reader, op, *plan, "3", "name", balance[12], a["source"], "dir", *link_a)
    assert next(r for r in following if r[0] == "node")[4] == "dir/photo-032"
    rows = run(reader, op, *plan, "5", "reverse-name", "-", "plan", ".")
    assert next(r for r in rows if r[0] == "balance")[1:5] == ["132132", "303", "132132", "0"]
    assert any(r[0] == "node" and r[4] == "Pictures/100%25.jpg" for r in rows)
    run(reader, op, *plan, "3", "bytes", "-", "plan", ".", *link_a, fail=True)
    run(reader, op, "3", "bytes", "-", "plan", ".", fail=True)
    run(reader, op, *plan, "3", "bytes", "-", b["source"], ".", *link_a, fail=True)
    run(reader, op, "3", "bytes", "-", a["source"], "../dir", *link_a, fail=True)
    run(reader, op, "3", "bytes", "12::%00", a["source"], "dir", *link_a, fail=True)
    assert pristine == [p.read_bytes() for p in (project, first, second)]
    print("Offline source scopes, Disk Usage, matching files and checked locations passed.")


def check_media(reader, cli=None):
    """Use a fresh catalog so the transfer fixture retains its established totals."""
    import base64
    import struct
    import zlib

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    def solid(side):
        header = struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)
        rows = (b"\0" + b"\x44\x20\x80" * side) * side
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))

    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / "media"
        source.mkdir()
        image, other, note = source / "image.png", source / "small.txt", source / "note"
        image.write_bytes(solid(32))
        other.write_bytes(solid(8))
        note.write_text("text with a percent % and a tab\t", encoding="utf-8")
        catalog = Path(work) / "scan.cci"
        if os.name == "nt":
            run(reader, "scan", catalog, source, "Images", "", "--whole")
        else:
            project = Path(work) / "test.ccp"
            run(cli, "init", project, "Test")
            run(cli, "scan", project, catalog, source, "Images", "")
        raw = catalog.read_bytes()
        token = dict(run(reader, "info", catalog))["publication"]
        args = ["--publication", token]
        rows = run(reader, *args, "media-preview", catalog, "image.png", image)
        assert rows[0][:3] == ["pixels", "32", "32"] and rows[0][3] in ("3", "4")
        pixel = b"\x44\x20\x80" + (b"\xff" if rows[0][3] == "4" else b"")
        assert base64.b64decode(rows[0][4]) == pixel * (32 * 32)
        rows = run(reader, *args, "media-preview", catalog, "note", note)
        assert unquote_to_bytes(rows[0][1]) == note.read_bytes()
        run(reader, *args, "media-quality", catalog, "small.txt", "0", fail=True)
        rows = run(reader, *args, "media-quality", catalog, "small.txt", "4")
        assert any(k == "issue" and "png" in v for k, v in rows)
        rows = run(reader, *args, "media-quality", catalog, "small.txt", "1")
        assert all("extension" not in v for k, v in rows)
        pair = [*args, "media-similarity", catalog, "image.png", image, catalog]
        rows = run(reader, *pair, token, "small.txt", other)
        assert "100%" in unquote_to_bytes(rows[0][1]).decode()
        assert "distinct content" in rows[-1][1]
        run(reader, *pair, "changed", "small.txt", other, fail=True)
        run(reader, *args, "media-preview", catalog, "image.png", note, fail=True)
        image.write_bytes(b"X" * image.stat().st_size)
        run(reader, *args, "media-preview", catalog, "image.png", image, fail=True)
        assert catalog.read_bytes() == raw
    print("Explicit image and text preview, manual metadata checks and similarity passed.")


def check(reader, directory):
    if os.name == "nt":
        check_native_scan(reader)
        check_native_copy(reader)
        check_media(reader)
        check_native_retry(reader)
    elif reader.with_name("ccurate").is_file():
        check_draft_facts(reader, reader.with_name("ccurate"), directory)
    check_comparison(reader, directory)
    check_project(reader, directory)
    check_archive(reader, directory)
    check_payloads(reader, directory)
    with tempfile.TemporaryDirectory() as work:
        catalog = Path(work) / "Źródło Świnoujście 🗂.cci"
        local = Path(work) / "Kopia 🐸.dat"
        shutil.copyfile(directory / "offline.cci", catalog)
        pristine = catalog.read_bytes()
        local.write_bytes(payload)
        assert run(reader, "verify", catalog) == [["Catalog verified"]]
        info = dict(run(reader, "info", catalog))
        assert info["files"] == "306" and info["empty"] == "2", info
        assert info["metadata_partial"] == info["issues"] == "1", info
        problems = run(reader, "issues", catalog, "0", "1")
        assert problems[0] == ["page", "1", "0"] and problems[1][1] == "alias.bin", problems
        assert problems[1][3:5] == ["", ""] and "embedded" in problems[1][5], problems
        assert run(reader, "issues", catalog, "1", "100") == [["page", "1", "1"]]
        run(reader, "issues", catalog, "0", "0", fail=True)
        assert info["distinct_nonempty"] == "303" and info["unverified"] == "0", info
        assert info["excluded"] == "skip"
        assert unquote_to_bytes(info["label"]).decode() == "Łąka"
        assert unquote_to_bytes(info["comment"]) == b"100%\tchecked"
        rows = run(reader, "list", catalog)
        assert rows[0] == ["page", "7", "0"], rows
        encoded = next(r[1] for r in rows[1:] if unquote_to_bytes(r[1]) == raw_path)
        assert run(reader, "show", catalog, encoded)[0][1] == encoded
        check_draft(reader, catalog, info["publication"], encoded)
        assert run(reader, "show", catalog, original)[0][4] == digest
        assert dict(run(reader, "show", catalog, original)[1:])["format_hint"] == "unknown"
        assert run(reader, "show", catalog, alternate)[0][4] == digest
        assert run(reader, "show", catalog, "alias.bin")[0][4] != digest
        copies = run(reader, "repeats", catalog)
        assert copies[0][1] == "1" and copies[1][4] == digest and copies[1][-1] == "2"
        hits = run(reader, "find", catalog, "photo-", "125", "2")
        assert hits[0][1] == "300" and hits[1][1] == "dir/photo-125" and len(hits) == 3
        run(reader, "find", catalog, "", fail=True)
        run(reader, "repeats", catalog, "0", "10001", fail=True)
        rows = run(reader, "list", catalog, "dir", "125", "150")
        assert rows[0] == ["page", "300", "125"] and len(rows) == 151
        for i, row in enumerate(rows[1:], 125):
            assert row[1] == f"dir/photo-{i:03d}"
            assert row[4] == hashlib.sha512(str(i).encode("ascii")).hexdigest()
        assert run(reader, "list", catalog, ".", "7", "3") == [["page", "7", "7"]]
        rows = run(reader, "locations", catalog, original)
        assert rows[0] == ["page", "2", "0"]
        assert {unquote_to_bytes(r[1]).decode() for r in rows[1:]} == {original, alternate}
        assert run(reader, "locations", catalog, alternate, "1", "1")[1:] == rows[2:]
        assert run(reader, "locations", catalog, "empty")[0] == ["page", "1", "0"]
        assert run(reader, "check-file", catalog, original, local) == [["SHA-512 and length match"]]
        local.write_bytes(payload[:-1] + b"X")
        run(reader, "check-file", catalog, original, local, fail=True)
        local.write_bytes(b"")
        run(reader, "check-file", catalog, original, local, fail=True)
        run(reader, "check-file", catalog, "empty", local)
        run(reader, "check-file", catalog, "Family", local, fail=True)
        for malformed in ("skip", "%00", "..", "%2E%2E/file", "%FF%", "%3"):
            run(reader, "show", catalog, malformed, fail=True)
        for bad in ("-1", "1z", "18446744073709551616"):
            run(reader, "list", catalog, ".", bad, "1", fail=True)
        if os.name == "nt":
            run(reader, "check-file", catalog, "empty", f"{local}::$DATA", fail=True)
        else:
            link = local.with_suffix(".link")
            link.symlink_to(local)
            run(reader, "check-file", catalog, "empty", link, fail=True)
        assert catalog.read_bytes() == pristine
        damaged = Path(work) / "damaged.cci"
        for index in (0, 4096, len(pristine) // 2, len(pristine) - 1):
            changed = bytearray(pristine)
            changed[index] ^= 1
            damaged.write_bytes(changed)
            run(reader, "verify", damaged, fail=True)
        damaged.write_bytes(pristine[:-1])
        run(reader, "verify", damaged, fail=True)
    print("Offline listing, exact names, alias lookup, SHA-512 checks and corruption tests passed.")


if __name__ == "__main__":
    if len(sys.argv) != 4 or sys.argv[1] not in ("create", "check"):
        raise SystemExit("Pass create|check, an executable and a fixture directory")
    action = create if sys.argv[1] == "create" else check
    action(Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve())
