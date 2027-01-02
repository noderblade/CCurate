# Linux closeout and evidence index

**Frozen 1 January 2027** · [Starting revision](https://github.com/noderblade/CCurate/commit/97c96b58d1b77c8b77cd096b2da0424587b7deab) · [Starting checks](https://github.com/noderblade/CCurate/actions/runs/53158131504)

This register tracks ten deliverables. The last is the evidence index itself.
Each functional case has a baseline, an observable result and a repeatable
test. Reopen an item for a failing reproduction on the accepted revision.
Record a new request separately in the [backlog](Backlog.md). Hardware
qualification and platform exceptions have their own decisions below.

[Implementation revision](https://github.com/noderblade/CCurate/commit/91dbc1bb121d946b29a4d53e8efcff3f08d42267) · [Initial cross-platform run](https://github.com/noderblade/CCurate/actions/runs/53173729191)

The initial run passed Linux Clang and Windows. The GCC fault test missed
a fortified read and the macOS test tried to create an invalid UTF-8 name
on APFS. The follow-up covers both read entry points and uses a Unicode
fixture on macOS while retaining the raw-byte case on Linux. The
[GUI reports](Backlog.md) track subsequent workspace changes.

[Linux acceptance revision](https://github.com/noderblade/CCurate/commit/567c202129e5375f2dc0ed2ac15f4459f4470f72) · [GCC, Clang and platform checks](https://github.com/noderblade/CCurate/actions/runs/53175933101)

The Linux revision above contains L1–L7, R1, S1 and D1, plus the first six
GUI fixes. Both Linux jobs passed, including the fortified fault test,
sanitizers and the GTK workflow. Later contrast and window-resize checks
are recorded in the GUI report register.

## Acceptance cases

| Case | Contract | Starting observation | Expected result and observed Linux exercise | Regression |
|---|---|---|---|---|
| L1 | PLN-10, KEEP-16, GAP-14 | Missing parent hid a 256-byte leaf | A 255-byte name passes. Both ASCII and UTF-8 overflows fail with the byte offset and limit. No review or new parent. Renaming and reapproval preserve the original. Unknown limits block. Partial restore skips the exact path. | `tests/destination_names.py` |
| L2 | RUN-02, RUN-05, UX-11 | Locked and offline inputs had the same saved message | Jobs and the CLI retain the supplier, reason and next action across restart. A two-file job retains one verified and one pending. Lock release and a verified alternate permit completion. Denial, read error and changed bytes stay distinct. | `tests/interruption.py`, `tests/job_history.h` |
| L3 | PLN-09, PLN-11, UX-11 | Only 100 of 130 issues had location proposals | Scroll or filter to item 130, reveal its origin or plan, apply the exact escaped name and recheck 129 remaining issues. Stale and ambiguous corrections refuse. The saved TSV covers the list. | `tests/plan_edits.py`, `tests/issues_ui.h` |
| L4 | PRJ-08, CMP-11, CMP-12 | Compare selections lived on temporary widgets | Two offline tabs preserve independent UUID pairs, graph focus, threshold, matrix offsets and hidden counts. Rerender and reset respect tab boundaries. Missing subjects are disclosed. | `tests/wide_comparison.py`, `tests/wide_comparison.h` |
| L5 | GAP-01, GAP-09, GAP-10, GAP-22, NFR-09 | Contributor lists could not transfer their scope | Both contributor views carry the full filtered membership into Disk Usage. CSV, JSONL and HTML retain raw paths, UUIDs and bytes. A payload with 130 names counts once as distinct content. | `tests/statistics.py`, `tests/statistics_ui.h` |
| L6 | GAP-05, GAP-06, NFR-09 | Exposure always evaluated the project | Choose a population independently of lost sources. A+B loss counts an isolated group once, retains a copy on C outside the selection and ignores unrelated groups. Distinguish unknown, planned and verified protection. | `tests/exposure.py`, `tests/desktop_jobs.c` |
| L7 | CMP-09, GAP-17, GAP-18 | Explicit scopes exceeded the process argument budget | Both manual tools accept an explicit list and an all-except scope larger than 2 MiB via a private descriptor. Findings agree with compact scopes. Cancellation, scan preemption and stale checkpoints require explicit review or resume. | `tests/media.py`, `tests/manual_resume.h` |
| R1 | PLN-04, GAP-14 | Both names were restored after rejection of an alias | Retain accepted names including offline suppliers. Rejected aliases remain in provenance. All-originals review changes the file and byte counts and invalidates the other confirmation. No project or catalog is required. | `tests/restore_names.py`, `tests/archive_checks.h` |
| S1 | NFR-01 through NFR-05 | Earlier catalog and plan trials used different input sets | [One project](CatalogMeasurements.md#linux-closeout-workload) with 170M paths. Reach the final result and placement. Mark, edit, undo, approve, reopen, preflight and reconcile. Cancellation and an injected full scratch volume preserve the saved revision. | `tests/closeout_scale.py` |
| D1 | All retained IDs | No single closure ledger | Every in-scope ID has one disposition below and a named evidence source. A missing, extra or duplicate ID or a missing test fails the documentation check. | `tests/closeout.py` |

## Running the checks

Use a fresh build and disposable directories. Run the scan and manual suites
serially for a given user. See [the build record](Status.md) for the complete
platform commands. The scale test is opt-in and has separate resource needs.

~~~sh
make -j4 all reader out/desktop-jobs out/catalog-scale
make check-headers check check-fault check-media
xvfb-run -a make check-gui
xvfb-run -a -s '-screen 0 1600x900x24' make check-desktop-jobs
xvfb-run -a make check-contrast
python3 tests/closeout.py
~~~

## Evidence by requirement

The [product](Requirements.md), [continuity](Continuity.md), [scale](Scale.md)
and [action](Actions.md) sets overlap. Read each row alongside the detailed
[acceptance scenarios](architecture/Acceptance.md). **Regression** identifies
a repeatable test of the stated behavior. **Partial** identifies the specific
remaining verification in the same row. **Platform** points to a separate
native workflow. **Retired** preserves a deliberate product decision.
A row identifies evidence for its listed behavior. It cannot certify every
permutation of the broader acceptance scenario.

| IDs | Disposition | Covered behavior and outstanding evidence | Test sources |
|---|---|---|---|
| PRJ-01..04 | Regression | Home, sharing a portable catalog across projects, independent decisions and reopening offline | `tests/system.py`, `tests/next_gui_e2e.py` |
| PRJ-05..09 | Partial | Independent panes, saved tabs, pinning and comparison contexts. Physical window placement still needs display trials. | `tests/desktop_jobs.c`, `tests/wide_comparison.h` |
| SRC-01..04 | Partial | Separate catalogs and UUIDs, ambiguous binding and relocation. Real network volumes remain unqualified. | `tests/binding.py`, `tests/system.py` |
| SRC-05..07 | Regression | Offline approval, missing catalogs and mismatched or changed source roots | `tests/binding.py`, `tests/migration.py` |
| SCN-01..04 | Regression | Selection, exclusions, catalog replacement and affected references | `tests/system.py`, `tests/scan_attempts.h` |
| SCN-05..10 | Partial | Exact bytes, busy files, empty entries, links and metadata. Filesystem-specific ACL coverage varies. | `tests/system.py`, `tests/fault.py`, `tests/interruption.py` |
| SCN-11..12 | Regression | Changed observations and incremental subtree refresh without a retained timeline | `tests/refresh_folder.py`, `tests/interruption.py` |
| CMP-01..07 | Regression | Offline comparisons, exact membership, ordering and complete search | `tests/overlap.py`, `tests/search.py`, `tests/closeout_scale.py` |
| CMP-08..13 | Regression | Usage scopes, independent analysis tools, contributor totals and overlap graph | `tests/usage_tree.py`, `tests/statistics.py`, `tests/media.py`, `tests/wide_comparison.h` |
| PLN-01..06 | Regression | Batch addition, alternate names, rejection, virtual edits, conflict handling and undo | `tests/plan_edits.py`, `tests/mixed_folders.py`, `tests/restore_names.py` |
| PLN-07..11 | Regression | Approval, changes to frozen choices, matching outputs and destination refusal | `tests/replacements.py`, `tests/destination_names.py`, `tests/migration.py`, `tests/issues_ui.h` |
| RUN-01..05 | Partial | Interrupted publication, waits, restart and donor changes. Power loss and hot-unplug remain separate. | `tests/interruption.py`, `tests/job_history.h` |
| RUN-06..09 | Regression | Archive-only restore, reconciliation, controlled physical edits and source changes | `tests/archive_management.py`, `tests/restore_names.py`, `tests/migration.py` |
| SYS-01..03 | Platform | Native builds and portable fixtures. P1 has a Linux correction workflow. P2 and P3 require native qualification. | `tests/windows_reader.py`, `tests/macos_bundle.sh`, `tests/linux_bundle.sh` |
| SYS-04..05 | Regression | Native storage, role distinction and nextgen format checks | `tests/formats.py`, `tests/next_catalog_scale.c` |
| SYS-06 | Partial | Retained behavior is indexed below. Complete physical input and display qualification separately. | `tests/desktop_jobs.c`, `tests/next_gui_e2e.py` |
| SYS-07 | Regression | Corrupt and incompatible catalog, project and archive records | `tests/formats.py`, `tests/fault.py` |
| UX-01..05 | Regression | Launch, project continuity, layout and independent views | `tests/next_gui_e2e.py`, `tests/desktop_jobs.c` |
| UX-06..10 | Partial | Headless keyboard, scale, appearance and focus. See GUI-01 and physical accessibility trials. | `tests/shortcuts_ui.h`, `tests/appearance_ui.h`, `tests/next_gui_e2e.py` |
| UX-11..13 | Partial | Saved jobs, physical confirmation and CLI refusal paths. Full keyboard and CLI parity requires individual walkthroughs. | `tests/job_history.h`, `tests/archive_checks.h`, `tests/migration.py` |
| GAP-01..03 | Regression | Statistics, capacity and overlap accounting | `tests/statistics.py`, `tests/overlap.py` |
| GAP-04..06 | Regression | Goal, coverage and loss with independent protection evidence | `tests/decisions.py`, `tests/exposure.py` |
| GAP-07..09 | Regression | Folder changes, contribution and exact contributor membership | `tests/folders.py`, `tests/statistics.py` |
| GAP-10..12 | Regression | Usage drill-downs, aliases and scoped decisions | `tests/usage_groups.py`, `tests/search.py`, `tests/decisions.py` |
| GAP-13..14 | Regression | Copy order, original metadata and scoped restore with rejected aliases | `tests/source_order.py`, `tests/system.py`, `tests/restore_names.py` |
| GAP-16 | Regression | Preferred occurrence and replacement review | `tests/preferred.py` |
| GAP-17..18 | Regression | Independent manual tools, large scopes, cancellation and explicit resume | `tests/media.py`, `tests/manual_resume.h` |
| GAP-19..20 | Regression | Archive comparison, dependencies and pending work | `tests/compare_archive.py`, `tests/source_order.py` |
| GAP-21..22 | Regression | Due checks, audit findings, evidence and scoped reports | `tests/audit_schedule.py`, `tests/report.py`, `tests/statistics.py` |
| KEEP-01..04 | Partial | Commands, recent views, sorting, resizable panes and columns. The exhaustive mouse and keyboard walkthrough remains separate. | `tests/actions_ui.h`, `tests/shortcuts_ui.h`, `tests/directory.py`, `tests/next_gui_e2e.py` |
| KEEP-05..08 | Partial | Inspector ownership, previews and reviewed or rejected state. Default external handlers vary by environment. | `tests/desktop_jobs.c`, `tests/media.py`, `tests/decisions.py` |
| KEEP-09..12 | Regression | Special objects, current metadata, rescans, contested inputs and recovery | `tests/system.py`, `tests/interruption.py`, `tests/refresh_folder.py` |
| KEEP-13..15 | Regression | Occurrences, independent tab state and logical versus distinct bytes | `tests/statistics.py`, `tests/wide_comparison.h`, `tests/desktop_jobs.c` |
| KEEP-16..19 | Partial | Target checks, guarded removal and interrupted publication. Real power failure remains a hardware exercise. | `tests/destination_names.py`, `tests/archive_management.py`, `tests/interruption.py` |
| KEEP-20..22 | Regression | Activity and jobs, archive-only export, headless workflows | `tests/job_history.h`, `tests/archive_inspect.py`, `tests/system.py` |
| KEEP-23..27 | Regression | Portable identity, virtual placement, explicit origin choices, rejection and deduplication | `tests/binding.py`, `tests/plan_edits.py`, `tests/restore_names.py`, `tests/decisions.py` |
| NFR-01 | Regression | Ten detached publications and a bulk edit with an independent group oracle | `tests/closeout_scale.py` |
| NFR-02..03 | Partial | Final input and output, cancellation, stale view handling. Real-device latency remains unmeasured. | `tests/closeout_scale.py`, `tests/directory.py`, `tests/desktop_jobs.c` |
| NFR-04..05 | Partial | Names, counts, distinct payloads, portable sizes and child RSS. Scratch sampling has finite resolution. | `tests/system.py`, `tests/closeout_scale.py`, `tests/next_catalog_scale.c` |
| NFR-06 | Partial | Offline 25-tab fixture and separate comparison settings. A full-size physical display run is outstanding. | `tests/desktop_jobs.c`, `tests/wide_comparison.h` |
| NFR-07..08 | Regression | 45 independent intersections and repeated observation changes | `tests/closeout_scale.py`, `tests/refresh_folder.py`, `tests/overlap.py` |
| NFR-09 | Partial | Scopes, pins, selection, stale data and report reconciliation. Exhaustive size and timing combinations remain open. | `tests/statistics_ui.h`, `tests/statistics.py`, `tests/exposure.py` |
| NFR-10 | Regression | Separate analysis launches, saved scopes, explicit restarts and scan preemption | `tests/media.py`, `tests/manual_resume.h` |
| ACT-01..09 | Partial | Placement, destination edits, rejection and guarded removal. Desktop handlers require native integration checks. | `tests/actions_ui.h`, `tests/plan_edits.py`, `tests/archive_checks.h` |
| ACT-10..17 | Regression | Scan, audit, relocation, original tree, export and cancellation | `tests/scan_attempts.h`, `tests/archive_checks.h`, `tests/archive_management.py` |
| ACT-18..28 | Regression | Filtering, navigation, continuous scrolling, sorting and timestamps | `tests/directory.py`, `tests/next_gui_e2e.py` |
| ACT-29..40 | Partial | Activity, selection, sorting and reviewed flags. Full per-key routing needs a walkthrough. | `tests/selection_ui.h`, `tests/decisions.py`, `tests/job_history.h` |
| ACT-41..49 | Partial | Focus and inspection, page or frame and occurrence navigation. Native external viewers remain separate. | `tests/desktop_jobs.c`, `tests/media.py` |
| ACT-50..53 | Retired | Source version history and paging were explicitly removed. Archive originals remain available. | `docs/nextgen/Actions.md` |
| ACT-54..65 | Partial | Scale, panels, palette, font, columns and bindings. GUI-01 passed the resize check. Real displays await qualification. | `tests/appearance_ui.h`, `tests/typography_ui.h`, `tests/shortcuts_ui.h` |
| ACT-66..70 | Regression | Statistics, typed commands and workspace changes | `tests/actions_ui.h`, `tests/statistics_ui.h`, `tests/next_gui_e2e.py` |
| ACT-71..89 | Partial | Usage chart, depth, scope, sorting and recalculation. Per-action mouse and keyboard equivalence requires native walkthroughs. | `tests/usage_tree.py`, `tests/usage_groups.py`, `tests/desktop_jobs.c` |
| AUX-01..05 | Partial | Home, scan scope, comparison, lists and navigation. Native folder chooser behavior remains platform-specific. | `tests/next_gui_e2e.py`, `tests/scan_attempts.h`, `tests/wide_comparison.h` |
| AUX-06..10 | Partial | Selection, dividers, inspection and chart interactions. Physical pointing and touchpad behavior remain unverified. | `tests/selection_ui.h`, `tests/desktop_jobs.c`, `tests/statistics_ui.h` |
| AUX-11..14 | Partial | Appearance, menus, job and archive controls. The shortcut list follows window height. Native accessibility awaits qualification. | `tests/shortcuts_ui.h`, `tests/appearance_ui.h`, `tests/job_history.h`, `tests/archive_checks.h` |

## Separate decisions and verification

- **P1** adds [portable name review](Planning.md#portable-output-names) to the
  Linux desktop and POSIX CLI. It includes implicit parent collisions,
  normalization, reserved names, non-UTF-8 originals, a proposed path and
  checked manual correction. See `tests/destination_names.py` and
  `tests/issues_ui.h`. Qualify actual target volumes separately.
- **T1** covers typed inspector, diagnostic, pending-file, virtual output,
  contributor, statistics, file evidence, source order, exclusions, decisions,
  original choices, validation and migration results, the [Linux media
  sandbox](ManualReview.md#linux-media-isolation) and scratch-backed bulk
  decisions and edit history. A uniform protocol for all remaining views
  and OS isolation on other platforms remain separate engineering work.
- **P2** covers the [Windows application](../../engine/windows/README.md).
  Its native reader and GTK front end have a separate restore workflow for
  historical originals. Rejected aliases can reappear there. Use Linux for
  retained-tree restoration, full scoped manual analysis and the full project
  workspace. No reduced native behavior has been accepted here.
- **P3** covers native macOS usability, filesystem and metadata checks.
  A passing build alone cannot qualify those workflows.
- **Hardware** covers physical monitors, unplug and power loss, real shares,
  input devices, durability and a rehearsal on disposable media. Display
  emulation and injected failures exercise software paths only.
- **Excluded by design** are automatic backups or rescue copying, source
  history, migration of legacy databases, native Windows ACL replication
  and alternate streams. Arbitrary owner mapping and continuous auditing
  require separate scope decisions.
