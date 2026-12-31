# Implementation record · Linux development build

**31 December 2026** · Branch `nextgen` · Design baseline `3e433916`. This is the first integrated implementation. The [approved requirements](Requirements.md) and [implementation plan](Implementation.md) describe the full product. This record describes what can be exercised today. Use a disposable destination. A successful early test cannot establish safe migration of an irreplaceable collection.

## Working paths and limits

| Area | Available in this tree | Work still open |
| --- | --- | --- |
| Build and runtime | GNU Make builds a static C engine, CLI, GTK 4 application and separate media process. The Linux GUI submits jobs directly to the shared engine. It receives a private output stream per task and delivers results on the GTK thread. | Replace remaining command-shaped view adapters with typed view models. Expand dependency checks and native distribution packages. |
| Source catalogs | Stable UUID, label and comment, portable checked file per root, full SHA-512, raw names, directory structure, POSIX metadata, extended attributes and link text. Exclusions before a scan and offline purge. Offline catalog relinking and description edits. | Full embedded media and document metadata, field-specific unavailable reasons, folder-only refresh, background reconciliation and efficient change overlays. A refresh builds a complete replacement even when it reuses digests. |
| Identity and continuity | Source table with short local references. Attaching an existing catalog does not grant a live root. Binding is explicit. Reusing the same canonical root releases the previous live assignment in that project. Paths that disappear are unavailable. The scanner checks retained evidence before replacing a nonempty catalog. A mass disappearance triggers a confirmation guard. The checked GUI target stays pinned through execution. | A populated directory at a reused mount path can still look plausible. The binding is a read candidate. Confirm it before refresh. Multiple processes on one host coordinate through per-user locks. There is no distributed writer lock across computers. |
| Workspace | Home, project tree, movable tabs, three groups, adjustable panes, named layouts and saved per-project state. Dark and light appearance. Files, usage rings and treemap, comparisons, plan, jobs and previews. | Arbitrary nested or floating groups, group locking, layout undo, all older themes and shortcuts, accessibility and native Wayland qualification. Sorting is local to the visible page. Marks clear on project refresh. |
| Analysis | Full ordered merge, per-source contribution, pair matrix and weighted graph, source and path multiplicity buckets, distinct-content pages, global path search, coverage, loss simulation and offline capacity bounds with configurable reserve and allowances. The desktop shares a checked aggregate cache among views. | Persistent acceleration for repeat queries, exhaustive source combinations, folder-equivalence ranking, advanced search combinations, all chart groupings and selection-wide analytics. A scope or publication change can trigger another full merge. The aggregate cache is in memory only. |
| Planning | Offline plan, original metadata and all indexed aliases, batch impact, move, remove, one reversible edit, approval, capacity and source order. Chosen metadata is resolved using the selected source and a checked publication token. | Collections, tags, project goals, rejected-donor decisions, ranked metadata policies, explicit standalone new folders and all conflict-resolution choices. A changed publication invalidates approval conservatively. An unavailable or changed chosen occurrence may require editing the draft before reapproval. |
| Transfer | Read-only target inspection, explicit execution, independently verified staged content, alternate donors, pause on missing media, resumable ledger, archive identity and safe refusal of collisions. | Some interrupted or uncertain states require manual review. A changed donor causes a targeted reread and a full index rewrite. Missing paths alone cannot erase entries. Very large plans and target inventories are memory resident. No full-size transfer or physical power-loss qualification yet. |
| Independent archive | Checked ledger, full or scoped payload audit, whole-source or subtree restore to a separate directory, JSONL/CSV/HTML export. | Recurring verification schedule, full offline archive comparison, interchange import, guarded removal and relocation. The application does not provide project backups or automatic rescue copying. |
| Manual analysis | Each tool requires its own command or explicit scope review and launch. Similarity uses visual gradient distances for images, first video frames and PDF covers. Quality checks signatures, extensions and implausible dates. Neither tool participates in scanning, deduplication or copy authorization. | Persistent dismissal, advanced temporal or multi-page analysis and detailed tag conflict rules. Results are advisory. A scope can produce many comparisons. The helper prints up to 1,000 findings. It is process-isolated, not an OS sandbox. |
| Jobs and integrity | Per-worker cancellation, checked project payload, checked source pages, independent archive verification and payload audit. Advisory and scan jobs use incompatible admission locks. | One active mutation per desktop. Full job queue, detailed progress for concurrent scans, retries per field and persistent activity diagnostics remain open. No automatic analysis restart. |

### Operating rules

- Store projects, catalogs and reports outside the selected source and archive trees. Provide scratch space for catalog construction. Use a quiescent target that supports hard links, locking and synchronization. Rehearse a restore independently.
- A digest prefix, name prefix or index position only narrows a search. Equality requires the full verified SHA-512 and logical length. An empty file is its own placement. Repeated content is represented once in the virtual and physical output. Count original paths independently.
- Verified content is a lower bound when some files cannot be read. An offline catalog describes the last completed observation. A missing catalog is different from an unplugged source.
- A shared catalog change invalidates approval when its publication token changes. Reopen or refresh the project view before accepting the updated plan. A desktop operation checks the viewed project revision and current catalog tokens. A project does not retain historical source catalogs.
- The display refreshes from immutable publications. Do not edit the database files or run two computers as writers to a shared project. The integrity checks detect damage. They are not signatures or a guarantee of trust for arbitrary projects and media.
- See the [catalog layout](../../engine/catalog/FORMAT.md), [target requirements](Archive.md), [source-loss semantics](Exposure.md) and [scale measurements](CatalogMeasurements.md) before testing.

## Reproducible checks

The reference environment is x86-64 Linux, GCC 14, GTK 4.18 and a dedicated Xvfb display with the Cairo renderer. All fixtures are isolated. No user media was scanned or changed.

~~~sh
make -j4 all
make check
make check-fault
make check-media
xvfb-run -a make check-gui
xvfb-run -a -s '-screen 0 1600x900x24' make check-desktop
make bench SCALE=200000 SOURCES=3
~~~

Use the optional argument `--layouts` after the output directory in `tests/next_gui_e2e.py` to exercise creation, selection and removal of named layouts. The desktop exercise uses xdotool and the default font metrics in a dedicated 1600 × 900 session. It clicks real widgets, reviews a batch before F5 confirmation, checks the plan with the independent CLI and reads the saved tab state. The local environment required an authenticated loopback Xvfb display. The CLI and media checks also run without an X server. Python is used only for tests.

The integrated Linux checks covered path and content identity, punctuated and non-UTF-8 names, zero-byte files, hidden exclusions, catalog corruption and publication, source loss, deduplication, GUI selection, undo/redo, alternate donors, changed content, no overwrite, recovery and restore after removing all catalogs and the project. Fault checks distinguish database verification from a failed payload audit. A separate instrumented build ran with AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection was disabled in the restricted environment. The full [17M measurements](CatalogMeasurements.md) use synthetic rows and the ten-way merge uses ten handles to one file. No conclusion about ten physical disks follows from that run.

The ten-source oracle in `tests/overlap.py` groups raw file bytes independently of the catalog. It compares all 45 pairs and their drill-downs, source and path multiplicity, offline edits and replacements with unchanged name, length and restored mtime. The in-process session test checks cached answers against an independent full merge on both sides of scope, plan and publication changes. Capacity fixtures include a locked file, local and cross-source duplicates, a missing catalog and a previously unknown file that becomes a confirmed repeat.

A packaged Linux trial used ten sequential mounted-folder simulations on tmpfs with 50,000 eight-byte files in each of ten independent catalogs. All 45 pair totals agreed with the fixture. The offline result contained 350,000 distinct contents. Five fresh CLI runs had a median of 136.5 ms. All catalogs together used 46,825,472 bytes. Repeated source reconnections copied 21 placements with 50 recorded origins. This exercises real file enumeration and hashing, but does not measure storage-device throughput. A separate Linux trial killed a copying process just after linking a 96 MiB file and before ledger completion. Audit reported the unsettled operation. Restart, full audit and independent restoration of the bytes, a user attribute and mode 0640 succeeded. This is a process crash test, not a power-loss test.

## Native platform review

| Host | Current evidence | Remaining decision or verification |
| --- | --- | --- |
| Linux | GCC and Clang CI on the initial integration, local CLI, GTK/X11, media, native tests and synthetic index measurements. Read-only source access. | Run physical drives and network shares, Wayland multi-window tests, large plans and actual storage fault injection. |
| macOS | Darwin path, timestamp, extended attribute and synchronization branches. All three programs compiled on macOS 26.7.3. APFS-compatible fixtures passed the catalog, transfer, session, system, exposure and fault checks on f8a2840. The quality report failed the mislabeled PNG test. | Recheck signature handling and the full suite on the current revision. Check deployment, case and normalization conflicts, directory sync, metadata fidelity and signing on macOS. |
| Windows | The initial UCRT64 GTK compilation and smoke job passed. It is a desktop test build only. | Native traversal, file handles, alternate streams, UTF-16 names, locks, staging and durable no-replace publication need a Windows backend. Keep the Linux behavior. A reduced Windows copy mode has not been approved. |

For a concrete portability case, Linux may contain both `Report` and `report` or a name made of non-UTF-8 bytes. A case-insensitive target may collapse the pair. A lossless user-approved mapping or a different destination is needed. No automatic name folding is authorized. A Windows alternate data stream also requires independent inventory and verification before the file can be called complete. Until those paths are qualified, run the storage engine on Linux.
