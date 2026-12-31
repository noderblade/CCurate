# Implementation record · Linux development build

**31 December 2026** · Branch `nextgen` · Design baseline `3e433916`. This record includes the project revision 3 implementation. The [approved requirements](Requirements.md) and [implementation plan](Implementation.md) describe the full product. This record describes what can be exercised today. Use a disposable destination. A successful early test cannot establish safe migration of an irreplaceable collection.

## Working paths and limits

The workspace, approval and archive operations below are integrated on `nextgen`. This remains a development build. The next acceptance step is a repeatable, native usability and recovery exercise across the [action map](Actions.md), [continuity checklist](Continuity.md) and [scale requirements](Scale.md). Each row separates available functions from further work or missing evidence.

| Area | Available in this tree | Work still open |
| --- | --- | --- |
| Build and runtime | GNU Make builds a static C engine, CLI, GTK 4 application and separate media process. The Linux GUI submits jobs directly to the shared engine. Private output streams return results to the GTK thread. | Replace remaining command-shaped view adapters with typed view models. Expand dependency checks and native distribution packages. |
| Source catalogs | Stable UUID, label and comment, portable checked file per root, full SHA-512, raw names, directory structure, POSIX metadata, extended attributes and link text. Edit exclusions offline, review impact, retry unresolved paths and recheck unstable reads. [Folder inspection and refresh](Refresh.md) include a read-only watch on an open folder. | Rich embedded metadata at index time and field-specific unavailable reasons. A refresh still builds a complete replacement even when it reuses digests. A folder observation is local to the open view. |
| Identity and continuity | Optional volume UUID and root birth time per project binding. Conflicts disable live access. A copy pins the bound directory and rechecks every supplier. A corrected supplier publication can be checked again without accepting unrelated changes. | Exact clones may be indistinguishable. Some mounted shares provide no stable hints. Writer coordination is per user and per host. |
| Workspace | [Home, Explorer and tabs](Workspace.md) cover new and existing projects, offline catalogs, a standalone archive, notes, source details, nested edge splits, group locks, floating windows, pinning, layout undo, saved filters, sorts, scroll positions and live marks. Ten palettes, selectable monospace families, spacing and text zoom. Details, live hex, media navigation and original locations. | Qualify all shortcuts, accessibility and focus behavior on physical displays including 400% scaling and monitor removal. Compositors control window placement. A missing or replaced catalog invalidates its marks. |
| Analysis | Project inventory links, per-source shared and exclusive totals, matrix and graph drill-downs, exact sets, [folder differences](Folders.md), [filtered aliases and distinct results](Search.md), capacity bounds, [source loss with optional live archive evidence](Exposure.md), and reports on mixed marks. Disk Usage follows a folder, a plan, checked sources, selections or search results. | Enumerating all combinations is limited to 16 selected sources. Changed scopes can require a full merge. The aggregate cache is in memory only. Large inventories and orders need further profiling. |
| Planning | [Virtual tree and mixed batches](Planning.md), standalone folders, full-query addition, overlap, omission and conflict review, explicit duplicate choices, 32 undoable edits, tags, collections, rejection, coverage goals and [ordered original preferences](Preferred.md). Validation distinguishes changed inputs and permits a reviewed replacement of an unfulfilled placement. | Very large plans and origin lists are memory resident. A changed input can require a complete catalog rewrite. Bulk decisions and navigation need additional large-scale usability checks. |
| Transfer | Read-only preflight with rounded allocation and ledger growth, explicit approval and target confirmation, staged verification, alternate donors, pause and resume, [source rounds](SourceOrder.md), migration reconciliation and a local offline copy checkpoint. A changed binding or incompatible destination blocks execution. | A saved count can lag after a crash. It never authorizes reuse. Rerun source ordering when availability changes. Physical power loss, real device removal and full-size transfer remain unqualified. |
| Independent archive | Checked ledger, payload audits and explicit due checks. [Browse, restore, maintain and exchange](Archive.md) original names, inspect untracked files, review physical moves, reconcile externally moved files, create folders and guard a removal with a live original. Portable binary import requires an audit before activation. Readable [reports](Reports.md) remain available. | No background scheduler or automatic rescue copying. Interrupted operations with ambiguous ownership require review. Physical moves need verified nonempty content. A mapping update requires a second ledger image. |
| Manual analysis | [Scope review, evidence, dismissal and explicit resume](ManualReview.md). Similarity samples images, video frames and PDF pages. Quality checks date, signature and extension evidence. Results use a private paged stream. Scan priority interrupts the tool without restarting it. | Analysis is advisory. Pairwise comparison can be expensive. The first images, pages or frames cannot establish whole-document similarity. Checkpoints in the GUI last until the tab is closed. Process isolation provides no OS sandbox. |
| Jobs and integrity | Per-worker cancellation, Attention links, scan progress, persistent activity and independent project, catalog, ledger and payload verification. | One active mutation per desktop. Concurrent scans, field-level retry, interruption history and large-job recovery need more coverage. |

### Changes since the previous handoff

Starting at [23d9e64](https://github.com/noderblade/CCurate/commit/23d9e648d63451d5b2a3e859d370630a2c4ec46e), the main integration work connected the offline workspace to physical operations through explicit reviews. Use [Planning](Planning.md) for a draft, [Manual review](ManualReview.md) for optional analyses, and [Archive](Archive.md) for restore, recovery and destination changes. Neither an analysis result nor a saved desktop layout authorizes a write to an archive.

### Operating rules

- Store projects, catalogs and reports outside the selected source and archive trees. Provide scratch space for catalog construction. Use a quiescent target that supports hard links, locking and synchronization. Rehearse a restore independently.
- A digest prefix, name prefix or index position only narrows a search. Equality requires the full verified SHA-512 and logical length. An empty file is its own placement. Repeated content is represented once in the virtual and physical output. Count original paths independently.
- Verified content is a lower bound when some files cannot be read. An offline catalog describes the last completed observation. A missing catalog is different from an unplugged source.
- A changed publication prompts a fresh check of approved paths against the current catalogs. All original facts remain fixed unless the user changes the decision. The project retains no source version history. An explicit exclusion touching any approved path withdraws the affected decision. An unplanned new path cannot supply bytes. If some placements lose every approved donor the remaining independent placements may proceed. If none are viable, review the plan before starting.
- The display refreshes from immutable publications. Do not edit the database files or run two computers as writers to a shared project. The integrity checks detect damage. They are not signatures or a guarantee of trust for arbitrary projects and media.
- See the [catalog layout](../../engine/catalog/FORMAT.md), [target requirements](Archive.md), [source-loss semantics](Exposure.md) and [scale measurements](CatalogMeasurements.md) before testing.

## Reproducible checks

The reference environment is x86-64 Linux, GCC 14, GTK 4.18 and a dedicated Xvfb display with the Cairo renderer. All fixtures are isolated. No user media was scanned or changed.

~~~sh
make -j4 all
make check
make check-fault
CC_TEST_LARGE_ARCHIVE=1 out/transfer-test
make check-media
xvfb-run -a make check-gui
xvfb-run -a make check-contrast
xvfb-run -a -s '-screen 0 1280x720x24' python3 tests/next_gui_e2e.py out --home
xvfb-run -a -s '-screen 0 1280x800x24' python3 tests/next_gui_e2e.py out --scale
xvfb-run -a -s '-screen 0 1920x1200x24' python3 tests/next_gui_e2e.py out --scale
xvfb-run -a -s '-screen 0 1600x900x24' make check-desktop-jobs
CC_BENCH_PLAN=50000 out/session-test
bash tests/wayland.sh out/ccurate-gui
xvfb-run -a -s '-screen 0 1600x900x24' make check-desktop
make bench SCALE=200000 SOURCES=3
~~~

Use the optional argument `--layouts` after the output directory in `tests/next_gui_e2e.py` to exercise creation, selection and removal of named layouts. The desktop exercise uses xdotool and the default font metrics in a dedicated 1600 × 900 session. It clicks real widgets, reviews a batch before F5 confirmation, checks the plan with the independent CLI and restarts the application to check a saved filter, date choice and marked path. It also reverses the order using the keyboard and types into the action search panel. The local environment required an authenticated loopback Xvfb display. The CLI and media checks also run without an X server. Python is used only for tests.

The integrated Linux checks covered path and content identity, punctuated and non-UTF-8 names, zero-byte files, hidden exclusions, catalog corruption and publication, source loss, deduplication, GUI selection, undo/redo, alternate donors, changed content, no overwrite, recovery and restore after removing all catalogs and the project. Fault checks distinguish database verification from a failed payload audit. A separate instrumented build ran with AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection was disabled in the restricted environment. The full [17M measurements](CatalogMeasurements.md) use synthetic rows and the ten-way merge uses ten handles to one file. No conclusion about ten physical disks follows from that run.

A separate run of the packaged Linux binaries on 31 December 2026 used ten independent catalogs of 1,000 regular files each. After disconnecting the source folders, an independent set calculation confirmed 7,480 distinct files and all 45 pair counts and byte totals. A plan for 2,000 source names reduced to 850 verified output files with 54,400 bytes. The simulated sources returned one at a time in reverse order. A full migration check, audit and first scheduled check passed. Removing access to the project and source catalogs still allowed 400 original names and their bytes to be recovered from the archive. All operations used an isolated temporary directory on one host.

The seven-source ordering fixture covers all 127 nonempty supplier sets. The search tests cross the 4,096-probe threshold for switching to a full-key merge. The GTK exercise exports all 101 matches of a filtered search from a 100-row page, distinguishes the whole plan from remaining reads and checks a completed copy has zero outstanding source reads. The shared-project regression checks that fresh exclusions update both the primary approval rows and their destination lookup.

The ten-source oracle in `tests/overlap.py` groups raw file bytes independently of the catalog. It compares all 45 pairs and their drill-downs, source and path multiplicity, offline edits and replacements with unchanged name, length and restored mtime. The in-process session test checks cached answers against an independent full merge on both sides of scope, plan and publication changes. Capacity fixtures include a locked file, local and cross-source duplicates, a missing catalog and a previously unknown file that becomes a confirmed repeat.

A packaged Linux trial used ten sequential mounted-folder simulations on tmpfs with 50,000 eight-byte files in each of ten independent catalogs. All 45 pair totals agreed with the fixture. The offline result contained 350,000 distinct contents. Five fresh CLI runs had a median of 136.5 ms. All catalogs together used 46,825,472 bytes. Repeated source reconnections copied 21 placements with 50 recorded origins. This exercises real file enumeration and hashing, but does not measure storage-device throughput. A separate Linux trial killed a copying process just after linking a 96 MiB file and before ledger completion. Audit reported the unsettled operation. Restart, full audit and independent restoration of the bytes, a user attribute and mode 0640 succeeded. This is a process crash test, not a power-loss test.

## Desktop and archive checks added after 23d9e64

- The isolated 25-tab launch uses ten separate offline catalogs, ten Files views, ten usage scopes, two comparison selections, a Scan tab, a pinned output and a pinned preview. It checks deferred reads, activates a hidden folder and chart, moves and splits tabs, then compares the plan and all source totals independently. The fixture has two files per source. It exercises view lifetime and scope isolation. A local run reached the active folder and the visible groups in 489 ms. This result cannot predict a 170-million-path launch.
- The Files scale test opens an offline source at 100%, 150%, 200% and 400% on 1280 × 800 and 1920 × 1200 Xvfb displays. It checks the window bounds, saved scale, help shortcut, reset, exit and unchanged plan. At 400% the previous 1430-pixel minimum overflowed a 1280-pixel display. Command strips now scroll. A separate GTK test checks scaled column requests down to 50% and unchanged logical widths. These checks cover one view and do not establish reachability of every action on every monitor.
- A native GTK contrast check covers all ten palettes, two row densities and eight zoom settings from 50% to 400% in steps of 50 percentage points. The measured minima on GTK 4.18 under Cairo were 4.77 to 1 for sampled text and 3.11 to 1 for controls. Custom plot labels, hardware displays and complete assistive technology coverage still need inspection.
- The archive fixtures exercise an external folder move, a physical subtree and file rename, untracked children, stale tokens, missing or changed originals, interrupted staging, recovery collisions, recopy, independent restore and rejection of an inactive imported index. The checked-folder fixture exercises interrupted creation and a new confirmation. All paths are under disposable test roots.
- The manual tool tests compare interrupted and resumed output against uninterrupted runs, exercise 1,081 candidate pairs and reject changed scopes. The desktop never resumes either analysis automatically.

A shared Linux run of [the root-level benchmark](CatalogMeasurements.md) took 46.95 s to compute exact project usage from ten handles to a single 17-million-entry catalog. Ten explicitly marked paths took 2.48 ms. A deeper chart on this input can take minutes. Verify representative, independent catalogs and mounted storage before setting performance expectations.

## Native platform review

| Host | Current evidence | Remaining decision or verification |
| --- | --- | --- |
| Linux | GCC and Clang CI, a native Wayland frame under headless Weston, local CLI, GTK/X11, media, native tests and synthetic index measurements. Read-only source access. | Run physical drives and network shares, Wayland multi-window tests, large plans and actual storage fault injection. |
| macOS | Darwin path, timestamp, extended attribute and synchronization branches. CI builds the CLI, GTK desktop and media helper and runs engine, fault and media tests. | Check the current workflow result for the exact revision. Hardware testing, deployment, case and normalization conflicts, directory sync, metadata fidelity and signing still need qualification. |
| Windows | UCRT64 read-only source catalog CLI and GTK browser. The interoperability job passes a Linux-built binary catalog to a native Windows process, including names unavailable to Windows. A GTK test exercises the catalog view. | Native source traversal, project operations, locks, staging and durable no-replace publication need a Windows backend. Windows alternate data streams and native ACL replication are excluded. |

The destination must handle UTF-8 names with case distinctions and support required Linux-style metadata operations. Linux retains the extra ability to represent raw POSIX names. The storage engine never silently folds or transforms colliding names. The [project file](../../engine/project/FORMAT.md) uses revision 3. Older development builds cannot read the new preference and replacement history operations or archive mapping events. This branch changes the project and archive wire formats. Start a new project and a fresh destination. The source catalog keeps its existing field widths. Older development builds may reject records with detected format flags.
